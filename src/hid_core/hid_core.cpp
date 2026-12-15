// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <chrono>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "common/assert.h"
#include "common/input.h"
#include "common/param_package.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/core_timing.h"
#include "core/hle/kernel/kernel.h"
#include "hid_core/frontend/emulated_console.h"
#include "hid_core/frontend/emulated_controller.h"
#include "hid_core/frontend/emulated_devices.h"
#include "hid_core/hid_core.h"
#include "hid_core/hid_util.h"

namespace Core::HID {

namespace {

constexpr auto tas_update_ns = std::chrono::nanoseconds{16'666'667}; // 60Hz TAS frame tick

struct TasBridgeState {
    std::shared_ptr<Core::Timing::EventType> tick_event;
    std::shared_ptr<Common::Input::OutputDevice> tas_output;
    bool scheduled{false};
};

std::mutex g_tas_bridge_mutex;
std::unordered_map<const HIDCore*, TasBridgeState> g_tas_bridges;

void TickTasFromHid(HIDCore& hid_core, Kernel::KernelCore& kernel) {
    if (!Settings::values.tas_enable.GetValue() || kernel.IsShuttingDown() ||
        !kernel.System().IsPoweredOn()) {
        return;
    }

    std::shared_ptr<Common::Input::OutputDevice> tas_out;
    {
        std::scoped_lock lk{g_tas_bridge_mutex};
        auto it = g_tas_bridges.find(&hid_core);
        if (it == g_tas_bridges.end()) {
            return;
        }
        if (!it->second.tas_output) {
            it->second.tas_output = Common::Input::CreateOutputDevice(
                Common::ParamPackage{{"engine", "tas"}});
        }
        tas_out = it->second.tas_output;
    }
    if (!tas_out) {
        return;
    }

    const auto* controller = hid_core.GetEmulatedController(hid_core.GetLastActiveController());
    if (!controller || !controller->IsConnected()) {
        controller = hid_core.GetEmulatedController(hid_core.GetFirstNpadId());
    }
    if (controller && controller->IsConnected() && !controller->IsConfiguring()) {
        const auto buttons_values = controller->GetButtonsValues();
        const auto stick_values = controller->GetSticks();
        u64 buttons = 0;
        for (std::size_t idx = 0; idx < buttons_values.size() && idx < 64; ++idx) {
            if (buttons_values[idx].value) {
                buttons |= (1ULL << idx);
            }
        }
        struct TasInputSnapshot {
            u64 buttons;
            f32 lx;
            f32 ly;
            f32 rx;
            f32 ry;
        } snap{
            .buttons = buttons,
            .lx = static_cast<f32>(stick_values.left.x) / 32767.0f,
            .ly = static_cast<f32>(stick_values.left.y) / 32767.0f,
            .rx = static_cast<f32>(stick_values.right.x) / 32767.0f,
            .ry = static_cast<f32>(stick_values.right.y) / 32767.0f,
        };
        std::vector<u8> payload(sizeof(snap));
        std::memcpy(payload.data(), &snap, sizeof(snap));
        tas_out->WriteNfcData(payload);
    }
    tas_out->SetPollingMode(Common::Input::PollingMode::Active);
}

void UnscheduleTasTick(HIDCore& hid_core, Kernel::KernelCore& kernel, bool erase_entry) {
    std::shared_ptr<Core::Timing::EventType> event_to_unschedule;
    {
        std::scoped_lock lk{g_tas_bridge_mutex};
        auto it = g_tas_bridges.find(&hid_core);
        if (it != g_tas_bridges.end()) {
            if (it->second.scheduled) {
                event_to_unschedule = it->second.tick_event;
                it->second.scheduled = false;
            }
            it->second.tas_output.reset();
            if (erase_entry) {
                g_tas_bridges.erase(it);
            }
        }
    }
    if (event_to_unschedule) {
        kernel.System().CoreTiming().UnscheduleEvent(
            event_to_unschedule, Core::Timing::UnscheduleEventType::NoWait);
    }
}

} // namespace

HIDCore::HIDCore(Kernel::KernelCore& kernel_)
    : player_1{std::make_unique<EmulatedController>(NpadIdType::Player1)}
    , player_2{std::make_unique<EmulatedController>(NpadIdType::Player2)}
    , player_3{std::make_unique<EmulatedController>(NpadIdType::Player3)}
    , player_4{std::make_unique<EmulatedController>(NpadIdType::Player4)}
    , player_5{std::make_unique<EmulatedController>(NpadIdType::Player5)}
    , player_6{std::make_unique<EmulatedController>(NpadIdType::Player6)}
    , player_7{std::make_unique<EmulatedController>(NpadIdType::Player7)}
    , player_8{std::make_unique<EmulatedController>(NpadIdType::Player8)}
    , other{std::make_unique<EmulatedController>(NpadIdType::Other)}
    , handheld{std::make_unique<EmulatedController>(NpadIdType::Handheld)}
    , console{std::make_unique<EmulatedConsole>()}
    , devices{std::make_unique<EmulatedDevices>()}
    , kernel{kernel_}
{}

HIDCore::~HIDCore() {
    UnscheduleTasTick(*this, kernel, true);
}

EmulatedController* HIDCore::GetEmulatedController(NpadIdType npad_id_type) {
    switch (npad_id_type) {
    case NpadIdType::Player1:
        return player_1.get();
    case NpadIdType::Player2:
        return player_2.get();
    case NpadIdType::Player3:
        return player_3.get();
    case NpadIdType::Player4:
        return player_4.get();
    case NpadIdType::Player5:
        return player_5.get();
    case NpadIdType::Player6:
        return player_6.get();
    case NpadIdType::Player7:
        return player_7.get();
    case NpadIdType::Player8:
        return player_8.get();
    case NpadIdType::Other:
        return other.get();
    case NpadIdType::Handheld:
        return handheld.get();
    case NpadIdType::Invalid:
    default:
        ASSERT_MSG(false, "Invalid NpadIdType={}", npad_id_type);
        return nullptr;
    }
}

const EmulatedController* HIDCore::GetEmulatedController(NpadIdType npad_id_type) const {
    switch (npad_id_type) {
    case NpadIdType::Player1:
        return player_1.get();
    case NpadIdType::Player2:
        return player_2.get();
    case NpadIdType::Player3:
        return player_3.get();
    case NpadIdType::Player4:
        return player_4.get();
    case NpadIdType::Player5:
        return player_5.get();
    case NpadIdType::Player6:
        return player_6.get();
    case NpadIdType::Player7:
        return player_7.get();
    case NpadIdType::Player8:
        return player_8.get();
    case NpadIdType::Other:
        return other.get();
    case NpadIdType::Handheld:
        return handheld.get();
    case NpadIdType::Invalid:
    default:
        ASSERT_MSG(false, "Invalid NpadIdType={}", npad_id_type);
        return nullptr;
    }
}
EmulatedConsole* HIDCore::GetEmulatedConsole() {
    return console.get();
}

const EmulatedConsole* HIDCore::GetEmulatedConsole() const {
    return console.get();
}

EmulatedDevices* HIDCore::GetEmulatedDevices() {
    return devices.get();
}

const EmulatedDevices* HIDCore::GetEmulatedDevices() const {
    return devices.get();
}

EmulatedController* HIDCore::GetEmulatedControllerByIndex(std::size_t index) {
    return GetEmulatedController(Service::HID::IndexToNpadIdType(index));
}

const EmulatedController* HIDCore::GetEmulatedControllerByIndex(std::size_t index) const {
    return GetEmulatedController(Service::HID::IndexToNpadIdType(index));
}

void HIDCore::SetSupportedStyleTag(NpadStyleTag style_tag) {
    supported_style_tag.raw = style_tag.raw;
    player_1->SetSupportedNpadStyleTag(supported_style_tag);
    player_2->SetSupportedNpadStyleTag(supported_style_tag);
    player_3->SetSupportedNpadStyleTag(supported_style_tag);
    player_4->SetSupportedNpadStyleTag(supported_style_tag);
    player_5->SetSupportedNpadStyleTag(supported_style_tag);
    player_6->SetSupportedNpadStyleTag(supported_style_tag);
    player_7->SetSupportedNpadStyleTag(supported_style_tag);
    player_8->SetSupportedNpadStyleTag(supported_style_tag);
    other->SetSupportedNpadStyleTag(supported_style_tag);
    handheld->SetSupportedNpadStyleTag(supported_style_tag);
}

NpadStyleTag HIDCore::GetSupportedStyleTag() const {
    return supported_style_tag;
}

s8 HIDCore::GetPlayerCount() const {
    s8 active_players = 0;
    for (std::size_t player_index = 0; player_index < available_controllers - 2; ++player_index) {
        const auto* const controller = GetEmulatedControllerByIndex(player_index);
        if (controller->IsConnected()) {
            active_players++;
        }
    }
    return active_players;
}

NpadIdType HIDCore::GetFirstNpadId() const {
    for (std::size_t player_index = 0; player_index < available_controllers; ++player_index) {
        const auto* const controller = GetEmulatedControllerByIndex(player_index);
        if (controller->IsConnected()) {
            return controller->GetNpadIdType();
        }
    }
    return NpadIdType::Player1;
}

NpadIdType HIDCore::GetFirstDisconnectedNpadId() const {
    for (std::size_t player_index = 0; player_index < available_controllers; ++player_index) {
        const auto* const controller = GetEmulatedControllerByIndex(player_index);
        if (!controller->IsConnected()) {
            return controller->GetNpadIdType();
        }
    }
    return NpadIdType::Player1;
}

void HIDCore::SetLastActiveController(NpadIdType npad_id) {
    last_active_controller = npad_id;
}

NpadIdType HIDCore::GetLastActiveController() const {
    return last_active_controller;
}

void HIDCore::EnableAllControllerConfiguration() {
    player_1->EnableConfiguration();
    player_2->EnableConfiguration();
    player_3->EnableConfiguration();
    player_4->EnableConfiguration();
    player_5->EnableConfiguration();
    player_6->EnableConfiguration();
    player_7->EnableConfiguration();
    player_8->EnableConfiguration();
    other->EnableConfiguration();
    handheld->EnableConfiguration();
}

void HIDCore::DisableAllControllerConfiguration() {
    player_1->DisableConfiguration();
    player_2->DisableConfiguration();
    player_3->DisableConfiguration();
    player_4->DisableConfiguration();
    player_5->DisableConfiguration();
    player_6->DisableConfiguration();
    player_7->DisableConfiguration();
    player_8->DisableConfiguration();
    other->DisableConfiguration();
    handheld->DisableConfiguration();
}

void HIDCore::ReloadInputDevices() {
    player_1->ReloadFromSettings();
    player_2->ReloadFromSettings();
    player_3->ReloadFromSettings();
    player_4->ReloadFromSettings();
    player_5->ReloadFromSettings();
    player_6->ReloadFromSettings();
    player_7->ReloadFromSettings();
    player_8->ReloadFromSettings();
    other->ReloadFromSettings();
    handheld->ReloadFromSettings();
    console->ReloadFromSettings();
    devices->ReloadFromSettings();

    if (kernel.System().IsPoweredOn() && !kernel.IsShuttingDown()) {
        std::shared_ptr<Core::Timing::EventType> event_to_schedule;
        {
            std::scoped_lock lk{g_tas_bridge_mutex};
            auto& bridge = g_tas_bridges[this];
            if (!bridge.tick_event) {
                bridge.tick_event = Core::Timing::CreateEvent(
                    "HIDCore::TasTickCallback",
                    [this](s64, std::chrono::nanoseconds) -> std::optional<std::chrono::nanoseconds> {
                        TickTasFromHid(*this, kernel);
                        return std::nullopt;
                    });
            }
            if (!bridge.scheduled) {
                bridge.scheduled = true;
                event_to_schedule = bridge.tick_event;
            }
        }
        if (event_to_schedule) {
            kernel.System().CoreTiming().ScheduleLoopingEvent(
                tas_update_ns, tas_update_ns, event_to_schedule);
        }
    }
}

void HIDCore::UnloadInputDevices() {
    UnscheduleTasTick(*this, kernel, false);
    player_1->UnloadInput();
    player_2->UnloadInput();
    player_3->UnloadInput();
    player_4->UnloadInput();
    player_5->UnloadInput();
    player_6->UnloadInput();
    player_7->UnloadInput();
    player_8->UnloadInput();
    other->UnloadInput();
    handheld->UnloadInput();
    console->UnloadInput();
    devices->UnloadInput();
}

} // namespace Core::HID
