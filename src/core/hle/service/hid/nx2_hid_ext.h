// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <cstring>
#include <mutex>
#include <span>
#include <unordered_map>
#include <vector>

#include "common/common_types.h"
#include "common/logging.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/hle/service/ipc_helpers.h"
#include "hid_core/frontend/emulated_controller.h"
#include "hid_core/hid_core.h"
#include "hid_core/hid_result.h"
#include "hid_core/hid_types.h"
#include "hid_core/hid_util.h"
#include "hid_core/resource_manager.h"
#include "hid_core/resources/vibration/vibration_device.h"

namespace Service::HID {

// Per-IHidServer Horizon 20.x-23.x / Switch 2 extension state (no process-lifetime statics)
class Nx2HidExtState final {
public:
    enum class ButtonConfigCategory : size_t {
        Embedded = 0,
        Full = 1,
        Left = 2,
        Right = 3,
        Count = 4,
    };

    static constexpr size_t MAX_STORAGE_SLOTS = 5;
    static constexpr size_t MAX_CONFIG_BYTES = 4096;
    static constexpr size_t NPAD_COUNT = 10;

    // Switch 2 Pro Controller 2 / Charging Grip GL & GR rear button remap config
    struct GripButtonConfig {
        Core::HID::NpadButton gl_mapping{Core::HID::NpadButton::None};
        Core::HID::NpadButton gr_mapping{Core::HID::NpadButton::None};
        u8 enabled{};
        std::array<u8, 7> reserved{};
    };
    static_assert(sizeof(GripButtonConfig) == 0x18, "GripButtonConfig has invalid size");

    // Switch 2 Pro Controller 2 3.5mm headphone jack state
    struct HeadphoneJackState {
        u8 is_connected{};
        u8 has_microphone{};
        u8 volume_percent{100};
        u8 reserved{};
    };
    static_assert(sizeof(HeadphoneJackState) == 0x4, "HeadphoneJackState has invalid size");

    // AppletResourceProperty capability flags for Horizon 19.0.0-23.x / Switch 2
    static constexpr u64 PROP_NX2_OPTICAL_MOUSE = 1ULL << 0;
    static constexpr u64 PROP_NX2_GRIP_BUTTONS = 1ULL << 1;
    static constexpr u64 PROP_NX2_HEADPHONE_JACK = 1ULL << 2;
    static constexpr u64 PROP_NX2_HD_RUMBLE_2 = 1ULL << 3;

    // --- Horizon 21.0.0+ Npad IMU control (cmds 320-321) ---
    void HandleSetNpadImuEnabled(HLERequestContext& ctx, bool enabled) {
        IPC::RequestParser rp{ctx};
        const u64 raw_aruid = rp.Pop<u64>();
        const u64 aruid = (raw_aruid != 0) ? raw_aruid : ctx.GetPID();
        {
            std::scoped_lock lock{mutex};
            npad_imu_enabled[aruid] = enabled;
        }
        LOG_DEBUG(Service_HID, "NpadImu enabled={}, aruid={}", enabled, aruid);
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    // --- Controller USB / Battery / Interface / Headphone Jack queries (cmds 401-410) ---
    void HandleEnableUsbFullKeyController(ResourceManager& rm, HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const bool is_enabled = rp.Pop<bool>();
        rm.SetUsbFullKeyControllerEnabled(is_enabled);
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void HandleIsUsbFullKeyControllerConnected(ResourceManager& rm, HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push(rm.IsUsbFullKeyControllerEnabled());
    }

    void HandleHasBattery(Core::System& system, HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto npad_id = rp.PopEnum<Core::HID::NpadIdType>();
        bool has_battery = false;
        if (IsNpadIdValid(npad_id)) {
            if (const auto* ctrl = system.HIDCore().GetEmulatedController(npad_id);
                ctrl != nullptr && ctrl->IsConnected()) {
                has_battery = ctrl->GetBattery().dual.battery_level !=
                              Core::HID::NpadBatteryLevel::Empty;
            }
        }
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push(has_battery);
    }

    void HandleHasLeftRightBattery(Core::System& system, HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto npad_id = rp.PopEnum<Core::HID::NpadIdType>();
        struct LeftRightBattery {
            bool left{};
            bool right{};
        } out{};
        if (IsNpadIdValid(npad_id)) {
            if (const auto* ctrl = system.HIDCore().GetEmulatedController(npad_id);
                ctrl != nullptr && ctrl->IsConnected()) {
                const auto bat = ctrl->GetBattery();
                out.left = bat.left.battery_level != Core::HID::NpadBatteryLevel::Empty;
                out.right = bat.right.battery_level != Core::HID::NpadBatteryLevel::Empty;
            }
        }
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.PushRaw(out);
    }

    void HandleGetNpadInterfaceType(Core::System& system, HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto npad_id = rp.PopEnum<Core::HID::NpadIdType>();
        auto iface = Core::HID::NpadInterfaceType::None;
        if (IsNpadIdValid(npad_id)) {
            if (const auto* ctrl = system.HIDCore().GetEmulatedController(npad_id);
                ctrl != nullptr && ctrl->IsConnected()) {
                const auto base = Core::HID::ToBaseNpadStyleIndex(ctrl->GetNpadStyleIndex());
                iface = (base == Core::HID::NpadStyleIndex::Handheld)
                            ? Core::HID::NpadInterfaceType::Rail
                            : Core::HID::NpadInterfaceType::Bluetooth;
            }
        }
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.PushEnum(iface);
    }

    void HandleGetNpadLeftRightInterfaceType(Core::System& system, HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto npad_id = rp.PopEnum<Core::HID::NpadIdType>();
        auto left = Core::HID::NpadInterfaceType::None;
        auto right = Core::HID::NpadInterfaceType::None;
        if (IsNpadIdValid(npad_id)) {
            if (const auto* ctrl = system.HIDCore().GetEmulatedController(npad_id);
                ctrl != nullptr && ctrl->IsConnected()) {
                const auto base = Core::HID::ToBaseNpadStyleIndex(ctrl->GetNpadStyleIndex());
                const auto t = (base == Core::HID::NpadStyleIndex::Handheld)
                                   ? Core::HID::NpadInterfaceType::Rail
                                   : Core::HID::NpadInterfaceType::Bluetooth;
                left = t;
                right = t;
            }
        }
        IPC::ResponseBuilder rb{ctx, 4};
        rb.Push(ResultSuccess);
        rb.PushEnum(left);
        rb.PushEnum(right);
    }

    void HandleGetNpadOfHighestBatteryLevel(Core::System& system, HLERequestContext& ctx,
                                            bool joy_right_only) {
        IPC::RequestParser rp{ctx};
        const auto ids_buf = ctx.CanReadBuffer(0) ? ctx.ReadBuffer(0) : std::vector<u8>{};
        Core::HID::NpadIdType best_id = Core::HID::NpadIdType::Player1;
        u32 best_level = 0;
        const size_t count = ids_buf.size() / sizeof(Core::HID::NpadIdType);
        for (size_t i = 0; i < count; ++i) {
            Core::HID::NpadIdType id{};
            std::memcpy(&id, ids_buf.data() + i * sizeof(id), sizeof(id));
            if (!IsNpadIdValid(id)) {
                continue;
            }
            const auto* ctrl = system.HIDCore().GetEmulatedController(id);
            if (ctrl == nullptr || !ctrl->IsConnected()) {
                continue;
            }
            const auto bat = ctrl->GetBattery();
            const u32 level = static_cast<u32>(
                joy_right_only ? bat.right.battery_level : bat.dual.battery_level);
            if (level >= best_level) {
                best_level = level;
                best_id = id;
            }
        }
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.PushEnum(best_id);
    }

    void HandleIsControllerHeadphoneJackConnected(Core::System& system, HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto npad_id = rp.PopEnum<Core::HID::NpadIdType>();
        bool connected = false;
        if (IsNpadIdValid(npad_id)) {
            std::scoped_lock lock{mutex};
            const auto& st = headphone_jacks[NpadIdTypeToIndex(npad_id)];
            const auto* ctrl = system.HIDCore().GetEmulatedController(npad_id);
            connected = (ctrl != nullptr && ctrl->IsConnected() && st.is_connected != 0);
        }
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push(connected);
    }

    void HandleGetControllerHeadphoneJackState(Core::System& system, HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto npad_id = rp.PopEnum<Core::HID::NpadIdType>();
        HeadphoneJackState out{};
        if (IsNpadIdValid(npad_id)) {
            std::scoped_lock lock{mutex};
            out = headphone_jacks[NpadIdTypeToIndex(npad_id)];
            const auto* ctrl = system.HIDCore().GetEmulatedController(npad_id);
            if (ctrl == nullptr || !ctrl->IsConnected()) {
                out.is_connected = 0;
                out.has_microphone = 0;
            }
        }
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.PushRaw(out);
    }

    // --- Horizon 20.x-23.x Button Config & Storage (cmds 1270-1291, 1308-1311) ---
    void HandleDeleteButtonConfigStorage(HLERequestContext& ctx, ButtonConfigCategory cat) {
        IPC::RequestParser rp{ctx};
        const s32 index = rp.Pop<s32>();
        if (index >= 0 && static_cast<size_t>(index) < MAX_STORAGE_SLOTS) {
            std::scoped_lock lock{mutex};
            storage_slots[static_cast<size_t>(cat)][static_cast<size_t>(index)].clear();
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void HandleIsUsingCustomButtonConfig(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u64 pad_id = rp.Pop<u64>();
        bool using_custom = false;
        {
            std::scoped_lock lock{mutex};
            if (all_custom_enabled) {
                for (const auto& table : active_configs) {
                    if (const auto it = table.find(pad_id); it != table.end() && !it->second.empty()) {
                        using_custom = true;
                        break;
                    }
                }
            }
            if (!using_custom) {
                for (const auto& grip : grip_configs) {
                    if (grip.enabled != 0 &&
                        (grip.gl_mapping != Core::HID::NpadButton::None ||
                         grip.gr_mapping != Core::HID::NpadButton::None)) {
                        using_custom = true;
                        break;
                    }
                }
            }
        }
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push(using_custom);
    }

    void HandleIsAnyCustomButtonConfigEnabled(HLERequestContext& ctx) {
        bool any_enabled = false;
        {
            std::scoped_lock lock{mutex};
            any_enabled = all_custom_enabled;
            if (!any_enabled) {
                for (const auto& grip : grip_configs) {
                    if (grip.enabled != 0) {
                        any_enabled = true;
                        break;
                    }
                }
            }
        }
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push(any_enabled);
    }

    void HandleSetAllCustomButtonConfigEnabled(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const bool enabled = rp.Pop<bool>();
        {
            std::scoped_lock lock{mutex};
            all_custom_enabled = enabled;
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void HandleSetDefaultButtonConfig(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u64 pad_id = rp.Pop<u64>();
        {
            std::scoped_lock lock{mutex};
            for (auto& table : active_configs) {
                table.erase(pad_id);
            }
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void HandleSetAllDefaultButtonConfig(HLERequestContext& ctx) {
        {
            std::scoped_lock lock{mutex};
            for (auto& table : active_configs) {
                table.clear();
            }
            grip_configs = {};
            all_custom_enabled = false;
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void HandleSetHidButtonConfig(HLERequestContext& ctx, ButtonConfigCategory cat) {
        IPC::RequestParser rp{ctx};
        const u64 pad_id = rp.Pop<u64>();
        const auto in_buf = ctx.CanReadBuffer(0) ? ctx.ReadBuffer(0) : std::vector<u8>{};
        const size_t clamped = (std::min)(in_buf.size(), MAX_CONFIG_BYTES);
        {
            std::scoped_lock lock{mutex};
            auto& dst = active_configs[static_cast<size_t>(cat)][pad_id];
            dst.assign(in_buf.begin(), in_buf.begin() + static_cast<std::ptrdiff_t>(clamped));
            if (clamped > 0) {
                all_custom_enabled = true;
            }
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void HandleGetHidButtonConfig(HLERequestContext& ctx, ButtonConfigCategory cat) {
        IPC::RequestParser rp{ctx};
        const u64 pad_id = rp.Pop<u64>();
        const size_t out_size = ctx.CanWriteBuffer(0) ? ctx.GetWriteBufferSize(0) : 0;
        if (out_size > 0) {
            std::vector<u8> out(out_size, 0);
            {
                std::scoped_lock lock{mutex};
                const auto& table = active_configs[static_cast<size_t>(cat)];
                auto it = table.find(pad_id);
                if (it == table.end()) {
                    it = table.find(0);
                }
                if (it != table.end() && !it->second.empty()) {
                    const size_t copy_n = (std::min)(out.size(), it->second.size());
                    std::memcpy(out.data(), it->second.data(), copy_n);
                }
            }
            ctx.WriteBuffer(out, 0);
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void HandleGetButtonConfigStorage(HLERequestContext& ctx, ButtonConfigCategory cat) {
        IPC::RequestParser rp{ctx};
        const s32 index = rp.Pop<s32>();
        const size_t out_size = ctx.CanWriteBuffer(0) ? ctx.GetWriteBufferSize(0) : 0;
        if (out_size > 0) {
            std::vector<u8> out(out_size, 0);
            if (index >= 0 && static_cast<size_t>(index) < MAX_STORAGE_SLOTS) {
                std::scoped_lock lock{mutex};
                const auto& slot =
                    storage_slots[static_cast<size_t>(cat)][static_cast<size_t>(index)];
                if (!slot.empty()) {
                    const size_t copy_n = (std::min)(out.size(), slot.size());
                    std::memcpy(out.data(), slot.data(), copy_n);
                }
            }
            ctx.WriteBuffer(out, 0);
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void HandleSetButtonConfigStorage(HLERequestContext& ctx, ButtonConfigCategory cat) {
        IPC::RequestParser rp{ctx};
        const s32 index = rp.Pop<s32>();
        const auto in_buf = ctx.CanReadBuffer(0) ? ctx.ReadBuffer(0) : std::vector<u8>{};
        if (index >= 0 && static_cast<size_t>(index) < MAX_STORAGE_SLOTS) {
            const size_t clamped = (std::min)(in_buf.size(), MAX_CONFIG_BYTES);
            std::scoped_lock lock{mutex};
            auto& slot = storage_slots[static_cast<size_t>(cat)][static_cast<size_t>(index)];
            slot.assign(in_buf.begin(), in_buf.begin() + static_cast<std::ptrdiff_t>(clamped));
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void HandleSetButtonConfigVisible(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const bool visible = rp.Pop<bool>();
        {
            std::scoped_lock lock{mutex};
            button_config_visible = visible;
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void HandleIsButtonConfigVisible(HLERequestContext& ctx) {
        bool visible = true;
        {
            std::scoped_lock lock{mutex};
            visible = button_config_visible;
        }
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push(visible);
    }

    void HandleGetNpadGripButtonConfig(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto npad_id = rp.PopEnum<Core::HID::NpadIdType>();
        GripButtonConfig out{};
        if (IsNpadIdValid(npad_id)) {
            std::scoped_lock lock{mutex};
            out = grip_configs[NpadIdTypeToIndex(npad_id)];
        }
        IPC::ResponseBuilder rb{ctx, 2 + sizeof(GripButtonConfig) / sizeof(u32)};
        rb.Push(ResultSuccess);
        rb.PushRaw(out);
    }

    void HandleSetNpadGripButtonConfig(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto npad_id = rp.PopEnum<Core::HID::NpadIdType>();
        const auto cfg = rp.PopRaw<GripButtonConfig>();
        if (IsNpadIdValid(npad_id)) {
            std::scoped_lock lock{mutex};
            grip_configs[NpadIdTypeToIndex(npad_id)] = cfg;
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void HandleGetAppletResourceProperty(HLERequestContext& ctx) {
        const u64 props = Settings::IsCurrentProgramSwitch2()
                              ? (PROP_NX2_OPTICAL_MOUSE | PROP_NX2_GRIP_BUTTONS |
                                 PROP_NX2_HEADPHONE_JACK | PROP_NX2_HD_RUMBLE_2)
                              : 0ULL;
        IPC::ResponseBuilder rb{ctx, 4};
        rb.Push(ResultSuccess);
        rb.Push<u64>(props);
    }

    // --- Horizon 10.0.0-21.0.0+ Pad / Keyboard Map Commands (cmds 3000-3015) ---
    enum class InputMapSlot : size_t {
        DebugPadGeneric = 0,
        DebugPadKeyboard = 1,
        FullKeyGeneric = 2,
        FullKeyKeyboard = 3,
        DebugPadGenericV21 = 4,
        DebugPadKeyboardV21 = 5,
        Count = 6,
    };

    void HandleGetInputMap(HLERequestContext& ctx, InputMapSlot slot) {
        const size_t out_size = ctx.CanWriteBuffer(0) ? ctx.GetWriteBufferSize(0) : 0;
        if (out_size > 0) {
            std::vector<u8> out(out_size, 0);
            {
                std::scoped_lock lock{mutex};
                const auto& data = input_maps[static_cast<size_t>(slot)];
                if (!data.empty()) {
                    const size_t copy_n = (std::min)(out.size(), data.size());
                    std::memcpy(out.data(), data.data(), copy_n);
                }
            }
            ctx.WriteBuffer(out, 0);
            IPC::ResponseBuilder rb{ctx, 2};
            rb.Push(ResultSuccess);
            return;
        }
        IPC::ResponseBuilder rb{ctx, 4};
        rb.Push(ResultSuccess);
        rb.Push<u64>(0);
    }

    void HandleSetInputMap(HLERequestContext& ctx, InputMapSlot slot) {
        const auto in_buf = ctx.CanReadBuffer(0) ? ctx.ReadBuffer(0) : std::vector<u8>{};
        const size_t clamped = (std::min)(in_buf.size(), MAX_CONFIG_BYTES);
        {
            std::scoped_lock lock{mutex};
            auto& data = input_maps[static_cast<size_t>(slot)];
            data.assign(in_buf.begin(), in_buf.begin() + static_cast<std::ptrdiff_t>(clamped));
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void HandleResetInputMap(HLERequestContext& ctx, InputMapSlot slot) {
        {
            std::scoped_lock lock{mutex};
            input_maps[static_cast<size_t>(slot)].clear();
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    // --- Switch 2 HD Rumble 2 Dispatch (cmds 213 & 214) ---
    Result SendVibrationV2Raw(ResourceManager& rm, u64 aruid,
                              Core::HID::VibrationDeviceHandle handle,
                              std::span<const u8> packet, u32 mode) const {
        handle.npad_type = Core::HID::ToBaseNpadStyleIndex(handle.npad_type);
        bool has_active_aruid{};
        R_TRY(rm.IsVibrationAruidActive(aruid, has_active_aruid));
        if (!has_active_aruid) {
            R_SUCCEED();
        }
        R_TRY(IsVibrationHandleValid(handle));
        if (auto* device = rm.GetNSVibrationDevice(handle); device != nullptr && device->IsActive()) {
            R_RETURN(device->SendVibrationPacketV2(packet, mode));
        }
        R_SUCCEED();
    }

    void HandleVibration214Switch2(ResourceManager& rm, HLERequestContext& ctx) const {
        IPC::RequestParser rp{ctx};
        const u64 raw_aruid = rp.Pop<u64>();
        const u64 aruid = (raw_aruid != 0) ? raw_aruid : ctx.GetPID();
        const auto handles_buf = ctx.CanReadBuffer(0) ? ctx.ReadBuffer(0) : std::vector<u8>{};
        const auto values_buf = ctx.CanReadBuffer(1) ? ctx.ReadBuffer(1) : std::vector<u8>{};

        const size_t handle_count = handles_buf.size() / sizeof(Core::HID::VibrationDeviceHandle);
        if (handle_count == 0 || values_buf.empty()) {
            IPC::ResponseBuilder rb{ctx, 2};
            rb.Push(ResultSuccess);
            return;
        }

        const size_t stride = values_buf.size() / handle_count;
        Result res = ResultSuccess;
        if (stride == sizeof(Core::HID::VibrationValueV2) ||
            stride == sizeof(Core::HID::VibrationValue) || stride == 8 || stride == 4) {
            for (size_t i = 0; i < handle_count; ++i) {
                Core::HID::VibrationDeviceHandle handle{};
                std::memcpy(&handle, handles_buf.data() + i * sizeof(handle), sizeof(handle));
                const std::span<const u8> elem{values_buf.data() + i * stride, stride};
                const Result r = SendVibrationV2Raw(rm, aruid, handle, elem, 2U);
                if (r.IsError()) {
                    res = r;
                    break;
                }
            }
        } else {
            res = ResultVibrationArraySizeMismatch;
        }

        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(res);
    }

private:
    mutable std::mutex mutex;
    bool all_custom_enabled{false};
    bool button_config_visible{true};
    std::unordered_map<u64, bool> npad_imu_enabled;
    std::array<std::unordered_map<u64, std::vector<u8>>,
               static_cast<size_t>(ButtonConfigCategory::Count)>
        active_configs;
    std::array<std::array<std::vector<u8>, MAX_STORAGE_SLOTS>,
               static_cast<size_t>(ButtonConfigCategory::Count)>
        storage_slots;
    std::array<GripButtonConfig, NPAD_COUNT> grip_configs{};
    std::array<HeadphoneJackState, NPAD_COUNT> headphone_jacks{};
    std::array<std::vector<u8>, static_cast<size_t>(InputMapSlot::Count)> input_maps;
};

} // namespace Service::HID
