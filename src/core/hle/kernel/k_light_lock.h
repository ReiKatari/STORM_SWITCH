// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <atomic>

#include "core/hle/kernel/k_scoped_lock.h"

namespace Kernel {

class KernelCore;

class KLightLock {
public:
    explicit KLightLock(KernelCore& kernel) : m_kernel{kernel} {}

    void Lock();

    /// Attempts to acquire the lock, returning false instead of silently continuing unlocked
    /// if the kernel is shutting down and a host dummy thread cannot acquire ownership.
    [[nodiscard]] bool TryLockInterruptible();

    void Unlock();

    bool LockSlowPath(uintptr_t owner, uintptr_t cur_thread);

    void UnlockSlowPath(uintptr_t cur_thread);

    bool IsLocked() const {
        return m_tag.load() != 0;
    }

    bool IsLockedByCurrentThread() const;

private:
    std::atomic<uintptr_t> m_tag{};
    KernelCore& m_kernel;
};

using KScopedLightLock = KScopedLock<KLightLock>;

/// Scoped lock wrapper for shutdown-reachable host dummy thread paths (G-05).
/// Callers must check IsAcquired() and return an error / abort instead of mutating
/// protected state when cancellation occurs during shutdown.
class KScopedCancelableLightLock {
public:
    explicit KScopedCancelableLightLock(KLightLock& lock)
        : m_lock{lock}, m_acquired{m_lock.TryLockInterruptible()} {}

    ~KScopedCancelableLightLock() {
        if (m_acquired) {
            m_lock.Unlock();
        }
    }

    [[nodiscard]] bool IsAcquired() const noexcept {
        return m_acquired;
    }

    explicit operator bool() const noexcept {
        return m_acquired;
    }

    KScopedCancelableLightLock(const KScopedCancelableLightLock&) = delete;
    KScopedCancelableLightLock& operator=(const KScopedCancelableLightLock&) = delete;
    KScopedCancelableLightLock(KScopedCancelableLightLock&&) = delete;
    KScopedCancelableLightLock& operator=(KScopedCancelableLightLock&&) = delete;

private:
    KLightLock& m_lock;
    bool m_acquired{false};
};

} // namespace Kernel
