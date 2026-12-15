// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cmath>

#include "common/logging.h"
#include "common/settings.h"
#include "core/core_timing.h"
#include "core/frontend/framebuffer_layout.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/kernel/k_transfer_memory.h"
#include "core/hle/kernel/kernel.h"
#include "core/hle/kernel/svc_results.h"
#include "core/memory.h"
#include "hid_core/frontend/emulated_devices.h"
#include "hid_core/resources/mouse/jcms_mouse.h"

namespace Service::HID {

namespace {
constexpr s32 MAX_WARP_DELTA = 300;
} // namespace

JcmsMouseController& JcmsMouseController::Instance() {
    static JcmsMouseController instance;
    return instance;
}

JcmsMouseController::Registration* JcmsMouseController::FindRegistration(u64 aruid) {
    for (auto& reg : registrations) {
        if (reg.aruid == aruid && reg.parameters[0] <= 1U) {
            return &reg;
        }
    }
    return nullptr;
}

Result JcmsMouseController::RegisterMemory(Kernel::KernelCore& kernel, u8 mode, u32 parameter0,
                                           u32 parameter1, u32 parameter2, u64 aruid, u64 size,
                                           Kernel::KTransferMemory* memory) {
    R_UNLESS(memory != nullptr && memory->GetOwner() != nullptr &&
                 memory->GetOwner()->UsesPAuthReturns() &&
                 memory->GetOwner()->GetProcessId() == aruid,
             Kernel::ResultInvalidHandle);
    R_UNLESS(mode <= 1 && size != 0 && size == memory->GetSize() && size <= 0x1000000,
             Kernel::ResultInvalidSize);

    std::scoped_lock lock{mutex};
    R_UNLESS(registrations.size() < 64, Kernel::ResultOutOfResource);
    const auto existing = std::ranges::find(registrations, memory, &Registration::memory);
    R_UNLESS(existing == registrations.end(), Kernel::ResultInvalidState);

    memory->Open(kernel);
    Registration reg{};
    reg.memory = memory;
    reg.aruid = aruid;
    reg.size = size;
    reg.parameters = {mode, parameter0, parameter1, parameter2};
    registrations.push_back(std::move(reg));
    R_SUCCEED();
}

Result JcmsMouseController::SetMergedSourceTypes(u64 aruid, u32 source_types) {
    R_UNLESS((source_types & ~6U) == 0, Kernel::ResultInvalidCombination);
    std::scoped_lock lock{mutex};
    auto* reg = FindRegistration(aruid);
    R_UNLESS(reg != nullptr, Kernel::ResultNotFound);
    reg->merged_source_types = source_types;
    R_SUCCEED();
}

Result JcmsMouseController::SetButtonConfiguration(u64 aruid, u64 configuration, size_t side) {
    R_UNLESS(side < 2, Kernel::ResultInvalidCombination);
    std::scoped_lock lock{mutex};
    auto* reg = FindRegistration(aruid);
    R_UNLESS(reg != nullptr, Kernel::ResultNotFound);
    reg->button_configurations[side] = configuration;
    R_SUCCEED();
}

Result JcmsMouseController::SetLibraryVersion(u64 aruid) {
    std::scoped_lock lock{mutex};
    if (auto* reg = FindRegistration(aruid); reg != nullptr) {
        reg->library_version_set = true;
    }
    R_SUCCEED();
}

void JcmsMouseController::ReleaseAll(Kernel::KernelCore& kernel) {
    std::scoped_lock lock{mutex};
    for (const auto& reg : registrations) {
        if (reg.memory != nullptr) {
            reg.memory->Close(kernel);
        }
    }
    registrations.clear();
}

bool JcmsMouseController::HasRegisteredMemories() const {
    std::scoped_lock lock{mutex};
    return !registrations.empty();
}

void JcmsMouseController::Update(const Core::Timing::CoreTiming& core_timing,
                                 const Core::HID::MousePosition& position,
                                 Core::HID::MouseButton button_state, s32 delta_x, s32 delta_y,
                                 s32 scroll_x, s32 scroll_y) {
    std::scoped_lock lock{mutex};
    if (registrations.empty()) {
        return;
    }

    const auto mouse_mode = Settings::values.mouse_mode.GetValue();
    const bool jcms_connected =
        mouse_mode == Settings::MouseMode::JoyCon2Mouse ||
        (mouse_mode == Settings::MouseMode::Off && Settings::values.mouse_enabled.GetValue() &&
         Settings::IsCurrentProgramSwitch2());

    const u32 screen_width =
        Settings::IsDockedMode() ? Layout::ScreenDocked::Width : Layout::ScreenUndocked::Width;
    const u32 screen_height =
        Settings::IsDockedMode() ? Layout::ScreenDocked::Height : Layout::ScreenUndocked::Height;
    const s64 timestamp = core_timing.GetGlobalTimeNs().count();

    for (auto& reg : registrations) {
        const auto& last_entry = reg.shared_memory.lifo.ReadCurrentEntry().state;
        JcmsMouseState next_state{};
        next_state.sampling_number = last_entry.sampling_number + 1;
        next_state.timestamp = timestamp;
        next_state.source_types = reg.merged_source_types;

        if (jcms_connected) {
            next_state.is_connected = 1;
            next_state.x = static_cast<s32>(position.x * static_cast<f32>(screen_width));
            next_state.y = static_cast<s32>(position.y * static_cast<f32>(screen_height));

            if (last_entry.is_connected == 0) {
                next_state.delta_x = 0;
                next_state.delta_y = 0;
            } else if (delta_x != 0 || delta_y != 0) {
                next_state.delta_x = delta_x;
                next_state.delta_y = delta_y;
            } else {
                const s32 dx = next_state.x - last_entry.x;
                const s32 dy = next_state.y - last_entry.y;
                next_state.delta_x = (std::abs(dx) > MAX_WARP_DELTA) ? 0 : dx;
                next_state.delta_y = (std::abs(dy) > MAX_WARP_DELTA) ? 0 : dy;
            }

            next_state.scroll_x = scroll_x;
            next_state.scroll_y = scroll_y;
            next_state.buttons = static_cast<u64>(button_state.raw);
        }

        reg.shared_memory.lifo.WriteNextEntry(next_state);
        reg.shared_memory.lifo.timestamp = timestamp;

        if (reg.memory != nullptr && reg.memory->GetOwner() != nullptr) {
            const std::size_t write_size = (std::min)(static_cast<std::size_t>(reg.size),
                                                      sizeof(reg.shared_memory));
            if (write_size > 0) {
                reg.memory->GetOwner()->GetMemory().WriteBlock(reg.memory->GetSourceAddress(),
                                                               &reg.shared_memory, write_size);
            }
        }
    }
}

} // namespace Service::HID
