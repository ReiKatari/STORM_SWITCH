// SPDX-FileCopyrightText: 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <list>
#include <mutex>
#include <optional>

#include "common/common_types.h"

namespace Tegra {

namespace Host1x {

class SyncpointManager {
public:
    u32 GetGuestSyncpointValue(u32 id) const {
        if (id >= NUM_MAX_SYNCPOINTS) {
            return 0;
        }
        return syncpoints_guest[id].load(std::memory_order_acquire);
    }

    u32 GetHostSyncpointValue(u32 id) const {
        if (id >= NUM_MAX_SYNCPOINTS) {
            return 0;
        }
        return syncpoints_host[id].load(std::memory_order_acquire);
    }

    struct RegisteredAction {
        explicit RegisteredAction(u32 expected_value_, u64 id_, std::function<void()>&& action_)
            : expected_value{expected_value_}, id{id_}, action{std::move(action_)} {}
        u32 expected_value;
        u64 id;
        std::function<void()> action;
    };
    using ActionHandle = u64;

    template <typename Func>
    ActionHandle RegisterGuestAction(u32 syncpoint_id, u32 expected_value, Func&& action) {
        return RegisterAction(syncpoints_guest[syncpoint_id], guest_action_storage[syncpoint_id],
                              expected_value, std::move(action));
    }

    template <typename Func>
    ActionHandle RegisterHostAction(u32 syncpoint_id, u32 expected_value, Func&& action) {
        return RegisterAction(syncpoints_host[syncpoint_id], host_action_storage[syncpoint_id],
                              expected_value, std::move(action));
    }

    void DeregisterGuestAction(u32 syncpoint_id, const ActionHandle& handle);

    void DeregisterHostAction(u32 syncpoint_id, const ActionHandle& handle);

    void IncrementGuest(u32 syncpoint_id);

    /// Called with a syncpoint's new guest value on every guest increment, before the value is
    /// published and the actions it meets run (empty to stop). Switch 2 clients read syncpoint
    /// values from a page the gsv service fills, and an action may wake a client that reads it
    /// right away.
    using GuestMirror = std::function<void(u32 syncpoint_id, u32 value)>;
    void SetGuestMirror(GuestMirror mirror);

    /// Bits of the guest syncpoints 64 * word .. 64 * word + 63 incremented since the last call.
    u64 TakeMovedGuest(u32 word) {
        return guest_moved[word].exchange(0, std::memory_order_acq_rel);
    }

    /// Runs func with guest increments held off, so a copy of the guest values it makes can't
    /// overwrite a newer value the mirror wrote.
    template <typename Func>
    void WithGuestValuesStable(Func&& func) {
        std::scoped_lock lk(guard);
        func();
    }

    void IncrementHost(u32 syncpoint_id);

    void WaitGuest(u32 syncpoint_id, u32 expected_value);

    void WaitHost(u32 syncpoint_id, u32 expected_value);

    [[nodiscard]] bool WaitGuestFor(u32 syncpoint_id, u32 expected_value,
                                    std::chrono::milliseconds timeout);

    [[nodiscard]] bool WaitHostFor(u32 syncpoint_id, u32 expected_value,
                                   std::chrono::milliseconds timeout);

    bool IsReadyGuest(u32 syncpoint_id, u32 expected_value) const {
        if (syncpoint_id >= NUM_MAX_SYNCPOINTS) {
            return true;
        }
        return syncpoints_guest[syncpoint_id].load(std::memory_order_acquire) >= expected_value;
    }

    bool IsReadyHost(u32 syncpoint_id, u32 expected_value) const {
        if (syncpoint_id >= NUM_MAX_SYNCPOINTS) {
            return true;
        }
        return syncpoints_host[syncpoint_id].load(std::memory_order_acquire) >= expected_value;
    }

    static constexpr size_t GetSyncpointCount() noexcept {
        return NUM_MAX_SYNCPOINTS;
    }

    void FastForwardSyncpoint(u32 syncpoint_id, u32 target_value);

    /// Wrap-safe catch-up advancing both host and guest syncpoints to at least target_value,
    /// mirroring guest updates, firing registered actions, and notifying all cv waiters.
    void AdvanceTo(u32 syncpoint_id, u32 target_value);

    /// Wakes all waiting guest/host syncpoint waiters and registered actions during shutdown.
    void NotifyShutdown();

private:
    void Increment(std::atomic<u32>& syncpoint, std::condition_variable& wait_cv,
                   std::list<RegisteredAction>& action_storage,
                   std::optional<u32> mirrored_id = std::nullopt);

    ActionHandle RegisterAction(std::atomic<u32>& syncpoint,
                                std::list<RegisteredAction>& action_storage, u32 expected_value,
                                std::function<void()>&& action);

    void DeregisterAction(std::list<RegisteredAction>& action_storage, const ActionHandle& handle);

    void Wait(std::atomic<u32>& syncpoint, std::condition_variable& wait_cv, u32 expected_value);

    [[nodiscard]] bool WaitFor(std::atomic<u32>& syncpoint, std::condition_variable& wait_cv,
                               u32 expected_value, std::chrono::milliseconds timeout);

    static constexpr size_t NUM_MAX_SYNCPOINTS = 1024;

    std::array<std::atomic<u32>, NUM_MAX_SYNCPOINTS> syncpoints_guest{};
    std::array<std::atomic<u32>, NUM_MAX_SYNCPOINTS> syncpoints_host{};

    std::array<std::list<RegisteredAction>, NUM_MAX_SYNCPOINTS> guest_action_storage;
    std::array<std::list<RegisteredAction>, NUM_MAX_SYNCPOINTS> host_action_storage;

    std::mutex guard;
    std::atomic_bool shutting_down{false};
    u64 last_action_id{};
    GuestMirror guest_mirror; ///< Guarded by `guard`.
    std::array<std::atomic<u64>, (NUM_MAX_SYNCPOINTS + 63) / 64> guest_moved{};
    std::condition_variable wait_guest_cv;
    std::condition_variable wait_host_cv;
};

} // namespace Host1x

} // namespace Tegra
