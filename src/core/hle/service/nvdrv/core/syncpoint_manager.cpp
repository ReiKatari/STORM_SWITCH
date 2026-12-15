// SPDX-FileCopyrightText: 2022 yuzu Emulator Project
// SPDX-FileCopyrightText: 2022 Skyline Team and Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <chrono>
#include "common/assert.h"
#include "common/logging.h"
#include "core/hle/service/nvdrv/core/syncpoint_manager.h"
#include "video_core/host1x/host1x.h"

namespace Service::Nvidia::NvCore {

SyncpointManager::SyncpointManager(Tegra::Host1x::Host1x& host1x_) : host1x{host1x_} {
    constexpr u32 VBlank0SyncpointId{26};
    constexpr u32 VBlank1SyncpointId{27};

    // Reserve both vblank syncpoints as client managed as they use Continuous Mode
    // Refer to section 14.3.5.3 of the TRM for more information on Continuous Mode
    // https://github.com/Jetson-TX1-AndroidTV/android_kernel_jetson_tx1_hdmi_primary/blob/8f74a72394efb871cb3f886a3de2998cd7ff2990/drivers/gpu/host1x/drm/dc.c#L660
    ReserveSyncpoint(VBlank0SyncpointId, true);
    ReserveSyncpoint(VBlank1SyncpointId, true);

    for (u32 syncpoint_id : channel_syncpoints) {
        if (syncpoint_id) {
            ReserveSyncpoint(syncpoint_id, false);
        }
    }
}

SyncpointManager::~SyncpointManager() = default;

u32 SyncpointManager::ReserveSyncpoint(u32 id, bool client_managed) {
    auto& syncpoint = syncpoints.at(id);

    if (syncpoint.reserved) {
        ASSERT_MSG(false, "Requested syncpoint is in use");
        return 0;
    }

    syncpoint.reserved = true;
    syncpoint.interface_managed = client_managed;

    return id;
}

u32 SyncpointManager::FindFreeSyncpoint() {
    for (u32 i{1}; i < syncpoints.size(); i++) {
        if (!syncpoints[i].reserved) {
            return i;
        }
    }
    ASSERT_MSG(false, "Failed to find a free syncpoint!");
    return 0;
}

u32 SyncpointManager::AllocateSyncpoint(bool client_managed) {
    std::lock_guard lock(reservation_lock);
    return ReserveSyncpoint(FindFreeSyncpoint(), client_managed);
}

void SyncpointManager::FreeSyncpoint(u32 id) {
    std::lock_guard lock(reservation_lock);
    auto& syncpoint = syncpoints.at(id);
    ASSERT(syncpoint.reserved);
    syncpoint.reserved = false;
}

std::optional<u32> SyncpointManager::ReadAllocatedSyncpoint(u32 id) {
    std::lock_guard lock(reservation_lock);
    if (id >= SyncpointCount || !syncpoints[id].reserved) {
        return std::nullopt;
    }
    return UpdateMin(id);
}

bool SyncpointManager::IsSyncpointAllocated(u32 id) const {
    return (id < SyncpointCount) && syncpoints[id].reserved;
}

bool SyncpointManager::HasSyncpointExpired(u32 id, u32 threshold) const {
    const SyncpointInfo& syncpoint{syncpoints.at(id)};

    if (!syncpoint.reserved) {
        LOG_WARNING(Service_NVDRV, "Syncpoint {} is not reserved", id);
        return false;
    }

    // If the interface manages counters then we don't keep track of the maximum value as it handles
    // sanity checking the values then
    if (syncpoint.interface_managed) {
        return static_cast<s32>(syncpoint.counter_min - threshold) >= 0;
    } else {
        return (syncpoint.counter_max - threshold) >= (syncpoint.counter_min - threshold);
    }
}

u32 SyncpointManager::IncrementSyncpointMaxExt(u32 id, u32 amount) {
    auto& syncpoint = syncpoints.at(id);

    if (!syncpoint.reserved) {
        LOG_WARNING(Service_NVDRV, "Syncpoint {} is not reserved", id);
        return 0;
    }

    return syncpoint.counter_max += amount;
}

u32 SyncpointManager::ReadSyncpointMinValue(u32 id) {
    auto& syncpoint = syncpoints.at(id);

    if (!syncpoint.reserved) {
        LOG_WARNING(Service_NVDRV, "Syncpoint {} is not reserved", id);
        return 0;
    }

    return syncpoint.counter_min;
}

u32 SyncpointManager::UpdateMin(u32 id) {
    auto& syncpoint = syncpoints.at(id);

    if (!syncpoint.reserved) {
        LOG_WARNING(Service_NVDRV, "Syncpoint {} is not reserved", id);
        return 0;
    }

    syncpoint.counter_min = host1x.GetSyncpointManager().GetHostSyncpointValue(id);
    return syncpoint.counter_min;
}

NvFence SyncpointManager::GetSyncpointFence(u32 id) {
    auto& syncpoint = syncpoints.at(id);

    if (!syncpoint.reserved) {
        LOG_WARNING(Service_NVDRV, "Syncpoint {} is not reserved", id);
        return NvFence{};
    }

    return {
        .id = static_cast<s32>(id),
        .value = syncpoint.counter_max,
    };
}

void SyncpointManager::FastForwardSyncpoint(u32 id, u32 target_value) {
    if (id >= SyncpointCount || target_value == 0) {
        return;
    }
    auto& syncpoint = syncpoints.at(id);
    if (!syncpoint.reserved) {
        return;
    }
    u32 cur_min = syncpoint.counter_min.load(std::memory_order_relaxed);
    while (cur_min < target_value &&
           !syncpoint.counter_min.compare_exchange_weak(cur_min, target_value)) {
    }
    u32 cur_max = syncpoint.counter_max.load(std::memory_order_relaxed);
    while (cur_max < target_value &&
           !syncpoint.counter_max.compare_exchange_weak(cur_max, target_value)) {
    }
}

void SyncpointManager::FlushSyncpoint(u32 id) {
    if (id >= SyncpointCount) {
        return;
    }
    auto& syncpoint = syncpoints.at(id);
    if (!syncpoint.reserved) {
        return;
    }
    auto& host1x_sp = host1x.GetSyncpointManager();
    const u32 max_val = syncpoint.counter_max.load(std::memory_order_acquire);

    // G-07: Wait on Host1x host/guest condition variables with a bounded timeout instead of
    // spinning 64 times with 50us sleeps and breaking without reaching max_val.
    constexpr auto FLUSH_WAIT_TIMEOUT = std::chrono::milliseconds{25};
    const bool host_reached = host1x_sp.WaitHostFor(id, max_val, FLUSH_WAIT_TIMEOUT);
    const bool guest_reached = host1x_sp.WaitGuestFor(id, max_val, FLUSH_WAIT_TIMEOUT);

    if (!host_reached || !guest_reached) {
        const u32 host_before = host1x_sp.GetHostSyncpointValue(id);
        const u32 guest_before = host1x_sp.GetGuestSyncpointValue(id);
        LOG_WARNING(Service_NVDRV,
                    "FlushSyncpoint({}): timed out waiting for max_val={} (host={}, guest={}); "
                    "advancing syncpoint to unblock fence waiters",
                    id, max_val, host_before, guest_before);
        host1x_sp.AdvanceTo(id, max_val);
    }

    const u32 final_host = host1x_sp.GetHostSyncpointValue(id);
    const u32 final_guest = host1x_sp.GetGuestSyncpointValue(id);
    if (static_cast<s32>(max_val - final_host) > 0 ||
        static_cast<s32>(max_val - final_guest) > 0) {
        LOG_ERROR(Service_NVDRV,
                  "FlushSyncpoint({}): failed to reach max_val={} (host={}, guest={})", id,
                  max_val, final_host, final_guest);
    }
    syncpoint.counter_min.store(final_host, std::memory_order_release);
}

} // namespace Service::Nvidia::NvCore
