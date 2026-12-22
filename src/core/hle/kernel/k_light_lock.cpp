// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <atomic>
#include <chrono>
#include <thread>

#include "common/logging.h"
#include "core/hle/kernel/k_light_lock.h"
#include "core/hle/kernel/k_scheduler.h"
#include "core/hle/kernel/k_thread.h"
#include "core/hle/kernel/k_thread_queue.h"
#include "core/hle/kernel/kernel.h"

namespace Kernel {

namespace {

std::atomic<u32> g_shutdown_lock_timeouts{0};
std::atomic<s64> g_last_shutdown_timeout_ns{0};

std::chrono::milliseconds ShutdownLockDeadline(std::chrono::milliseconds normal_budget) {
    const s64 now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                           std::chrono::steady_clock::now().time_since_epoch())
                           .count();
    const s64 last_ns = g_last_shutdown_timeout_ns.load(std::memory_order_relaxed);
    if (last_ns != 0 && (now_ns - last_ns) > 5'000'000'000LL) {
        g_shutdown_lock_timeouts.store(0, std::memory_order_relaxed);
    }
    return g_shutdown_lock_timeouts.load(std::memory_order_relaxed) >= 5U
               ? std::chrono::milliseconds{1}
               : normal_budget;
}

void RecordShutdownLockTimeout() {
    const s64 now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                           std::chrono::steady_clock::now().time_since_epoch())
                           .count();
    g_last_shutdown_timeout_ns.store(now_ns, std::memory_order_relaxed);
    g_shutdown_lock_timeouts.fetch_add(1, std::memory_order_relaxed);
}

class ThreadQueueImplForKLightLock final : public KThreadQueue {
public:
    explicit ThreadQueueImplForKLightLock(KernelCore& kernel) : KThreadQueue(kernel) {}

    void CancelWait(KernelCore& kernel, KThread* waiting_thread, Result wait_result, bool cancel_timer_task) override {
        // Remove the thread as a waiter from its owner.
        if (KThread* owner = waiting_thread->GetLockOwner(kernel); owner != nullptr) {
            owner->RemoveWaiter(kernel, waiting_thread);
        }

        // Invoke the base cancel wait handler.
        KThreadQueue::CancelWait(kernel, waiting_thread, wait_result, cancel_timer_task);
    }
};

} // namespace

void KLightLock::Lock() {
    const uintptr_t cur_thread = uintptr_t(GetCurrentThreadPointer(m_kernel));
    KThread* cur_thread_ptr = reinterpret_cast<KThread*>(cur_thread);
    std::chrono::steady_clock::time_point shutdown_deadline{};
    bool shutdown_timer_started = false;
    int shutdown_yields = 0;

    while (true) {
        uintptr_t old_tag = m_tag.load(std::memory_order_relaxed);
        if (m_kernel.IsShuttingDown() && cur_thread_ptr != nullptr &&
            cur_thread_ptr->IsDummyThread()) {
            if (old_tag == 0) {
                if (m_tag.compare_exchange_strong(old_tag, cur_thread,
                                                  std::memory_order_acquire)) {
                    break;
                }
                continue;
            }
            const auto now = std::chrono::steady_clock::now();
            if (!shutdown_timer_started) {
                shutdown_deadline = now + ShutdownLockDeadline(std::chrono::milliseconds{10});
                shutdown_timer_started = true;
            }
            if (now >= shutdown_deadline) {
                RecordShutdownLockTimeout();
                LOG_WARNING(Kernel,
                            "KLightLock::Lock: timed out during shutdown while lock is still "
                            "owned by another thread; skipping without corrupting wait state");
                break;
            }
            {
                KScopedSchedulerLock sl{m_kernel};
                const uintptr_t locked_tag = m_tag.load(std::memory_order_relaxed);
                if (locked_tag == 0) {
                    continue;
                }
                if (KThread* owner_thread = reinterpret_cast<KThread*>(locked_tag & ~1ULL);
                    owner_thread != nullptr && owner_thread != cur_thread_ptr &&
                    owner_thread->IsSuspended()) {
                    owner_thread->ContinueIfHasKernelWaiters(m_kernel);
                }
            }
            if (shutdown_yields < 4) {
                ++shutdown_yields;
                std::this_thread::yield();
            } else {
                std::this_thread::sleep_for(std::chrono::microseconds(500));
            }
            continue;
        }

        while (!m_tag.compare_exchange_weak(
            old_tag, (old_tag == 0) ? cur_thread : (old_tag | 1), std::memory_order_acquire))
            ;
        if (old_tag == 0 || this->LockSlowPath(old_tag | 1, cur_thread)) {
            break;
        }
    }
}

bool KLightLock::TryLockInterruptible() {
    const uintptr_t cur_thread = uintptr_t(GetCurrentThreadPointer(m_kernel));
    KThread* cur_thread_ptr = reinterpret_cast<KThread*>(cur_thread);
    std::chrono::steady_clock::time_point shutdown_deadline{};
    bool shutdown_timer_started = false;
    int shutdown_yields = 0;

    while (true) {
        uintptr_t old_tag = m_tag.load(std::memory_order_relaxed);
        if (m_kernel.IsShuttingDown() && cur_thread_ptr != nullptr &&
            cur_thread_ptr->IsDummyThread()) {
            if (old_tag == 0) {
                if (m_tag.compare_exchange_strong(old_tag, cur_thread,
                                                  std::memory_order_acquire)) {
                    return true;
                }
                continue;
            }
            const auto now = std::chrono::steady_clock::now();
            if (!shutdown_timer_started) {
                shutdown_deadline = now + ShutdownLockDeadline(std::chrono::milliseconds{5});
                shutdown_timer_started = true;
            }
            if (now >= shutdown_deadline) {
                RecordShutdownLockTimeout();
                LOG_WARNING(Kernel,
                            "KLightLock::TryLockInterruptible: cancelled during shutdown while "
                            "lock is still owned by another thread");
                return false;
            }
            {
                KScopedSchedulerLock sl{m_kernel};
                const uintptr_t locked_tag = m_tag.load(std::memory_order_relaxed);
                if (locked_tag == 0) {
                    continue;
                }
                if (KThread* owner_thread = reinterpret_cast<KThread*>(locked_tag & ~1ULL);
                    owner_thread != nullptr && owner_thread != cur_thread_ptr &&
                    owner_thread->IsSuspended()) {
                    owner_thread->ContinueIfHasKernelWaiters(m_kernel);
                }
            }
            if (shutdown_yields < 4) {
                ++shutdown_yields;
                std::this_thread::yield();
            } else {
                std::this_thread::sleep_for(std::chrono::microseconds(500));
            }
            continue;
        }

        while (!m_tag.compare_exchange_weak(
            old_tag, (old_tag == 0) ? cur_thread : (old_tag | 1), std::memory_order_acquire))
            ;
        if (old_tag == 0 || this->LockSlowPath(old_tag | 1, cur_thread)) {
            return true;
        }
    }
}

void KLightLock::Unlock() {
    const uintptr_t cur_thread = reinterpret_cast<uintptr_t>(GetCurrentThreadPointer(m_kernel));

    uintptr_t expected = cur_thread;
    if (!m_tag.compare_exchange_strong(expected, 0, std::memory_order_release)) {
        this->UnlockSlowPath(cur_thread);
    }
}

bool KLightLock::LockSlowPath(uintptr_t _owner, uintptr_t _cur_thread) {
    KThread* cur_thread = reinterpret_cast<KThread*>(_cur_thread);
    ThreadQueueImplForKLightLock wait_queue(m_kernel);

    // Pend the current thread waiting on the owner thread.
    {
        KScopedSchedulerLock sl{m_kernel};

        // Ensure we actually have locking to do.
        if (m_tag.load(std::memory_order_relaxed) != _owner) {
            return false;
        }
        if (m_kernel.IsShuttingDown() && cur_thread != nullptr && cur_thread->IsDummyThread()) {
            KThread* owner_thread = reinterpret_cast<KThread*>(_owner & ~1ULL);
            if (owner_thread != nullptr && owner_thread != cur_thread &&
                owner_thread->IsSuspended()) {
                owner_thread->ContinueIfHasKernelWaiters(m_kernel);
            }
            return false;
        }

        // Add the current thread as a waiter on the owner.
        KThread* owner_thread = reinterpret_cast<KThread*>(_owner & ~1ULL);
        cur_thread->SetKernelAddressKey(reinterpret_cast<uintptr_t>(std::addressof(m_tag)));
        owner_thread->AddWaiter(m_kernel, cur_thread);

        // Begin waiting to hold the lock.
        cur_thread->BeginWait(m_kernel, std::addressof(wait_queue));

        if (owner_thread->IsSuspended()) {
            owner_thread->ContinueIfHasKernelWaiters(m_kernel);
        }
    }

    return true;
}

void KLightLock::UnlockSlowPath(uintptr_t _cur_thread) {
    KThread* owner_thread = reinterpret_cast<KThread*>(_cur_thread);

    // Unlock.
    {
        KScopedSchedulerLock sl(m_kernel);
        if (m_kernel.IsShuttingDown() &&
            (m_tag.load(std::memory_order_relaxed) & ~1ULL) != _cur_thread) {
            return;
        }

        // Get the next owner.
        bool has_waiters;
        KThread* next_owner = owner_thread->RemoveKernelWaiterByKey(m_kernel,
            std::addressof(has_waiters), uintptr_t(std::addressof(m_tag)));

        // Pass the lock to the next owner.
        uintptr_t next_tag = 0;
        if (next_owner != nullptr) {
            next_tag = uintptr_t(next_owner) | uintptr_t(has_waiters);

            next_owner->EndWait(m_kernel, ResultSuccess);

            if (next_owner->IsSuspended()) {
                next_owner->ContinueIfHasKernelWaiters(m_kernel);
            }
        }

        // We may have unsuspended in the process of acquiring the lock, so we'll re-suspend now if
        // so.
        if (owner_thread->IsSuspended()) {
            owner_thread->TrySuspend(m_kernel);
        }

        // Write the new tag value.
        m_tag.store(next_tag, std::memory_order_release);
    }
}

bool KLightLock::IsLockedByCurrentThread() const {
    return (m_tag.load() | 1ULL) == (uintptr_t(GetCurrentThreadPointer(m_kernel)) | 1ULL);
}

} // namespace Kernel
