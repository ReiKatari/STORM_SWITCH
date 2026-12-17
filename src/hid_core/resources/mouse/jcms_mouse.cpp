// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cmath>
#include <string>

#include "common/logging.h"
#include "common/settings.h"
#include "core/core_timing.h"
#include "core/frontend/framebuffer_layout.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/kernel/k_transfer_memory.h"
#include "core/hle/kernel/kernel.h"
#include "core/hle/kernel/svc_results.h"
#include "core/memory.h"
#include "hid_core/frontend/emulated_controller.h"
#include "hid_core/frontend/emulated_devices.h"
#include "hid_core/hid_core.h"
#include "hid_core/resources/mouse/jcms_mouse.h"

namespace Service::HID {

namespace {
constexpr s32 MAX_WARP_DELTA = 300;
constexpr f32 LIFTOFF_TILT_RAD = 1.05f;
constexpr f32 FULL_LIFTOFF_RAD = 1.35f;
constexpr f32 GYRO_COMPLEMENTARY_ALPHA = 0.96f;

void ResolveJcmsDisplayResolution(u32& out_width, u32& out_height) {
    if (!Settings::IsCurrentProgramSwitch2()) {
        out_width =
            Settings::IsDockedMode() ? Layout::ScreenDocked::Width : Layout::ScreenUndocked::Width;
        out_height = Settings::IsDockedMode() ? Layout::ScreenDocked::Height
                                              : Layout::ScreenUndocked::Height;
        return;
    }

    if (!Settings::IsDockedMode()) {
        // Switch 2 built-in handheld panel is native 1080p
        out_width = 1920;
        out_height = 1080;
        return;
    }

    std::string mode_str;
    if (const char* forced = Settings::GetDebugOverride("EDEN_VI2_MAX_RESOLUTION_MODE")) {
        mode_str = forced;
    } else {
        mode_str = Settings::values.nx2_vi2_max_resolution_mode.GetValue();
    }

    if (mode_str == "1" || mode_str == "720p") {
        out_width = 1280;
        out_height = 720;
    } else if (mode_str == "2" || mode_str == "1080p") {
        out_width = 1920;
        out_height = 1080;
    } else if (mode_str == "4" || mode_str == "1440p") {
        out_width = 2560;
        out_height = 1440;
    } else {
        out_width = 3840;
        out_height = 2160;
    }
}

f32 DecodeParameterScale(u32 raw_param) {
    if (raw_param == 0) {
        return 1.0f;
    }
    if (raw_param >= 0x1000U) {
        return std::clamp(static_cast<f32>(raw_param) / 65536.0f, 0.25f, 4.0f);
    }
    return std::clamp(static_cast<f32>(raw_param) / 100.0f, 0.25f, 4.0f);
}

u64 ApplyButtonConfiguration(u64 raw_buttons, u64 config, size_t side) {
    if (config == 0) {
        return raw_buttons;
    }

    // If configuration specifies only low mouse button bits (0..4), apply as enable filter
    constexpr u64 MOUSE_BUTTON_MASK = 0x1FULL;
    if ((config & ~MOUSE_BUTTON_MASK) == 0) {
        return raw_buttons & config;
    }

    // Otherwise preserve primary mouse clicks and project mapped Joy-Con 2 NpadButton bits
    u64 mapped = raw_buttons & MOUSE_BUTTON_MASK;
    const bool is_left = (side == 0);
    const u64 primary_pad = is_left
                                ? static_cast<u64>(Core::HID::NpadButton::L | Core::HID::NpadButton::LeftSL)
                                : static_cast<u64>(Core::HID::NpadButton::R | Core::HID::NpadButton::RightSL);
    const u64 secondary_pad = is_left
                                  ? static_cast<u64>(Core::HID::NpadButton::ZL | Core::HID::NpadButton::LeftSR)
                                  : static_cast<u64>(Core::HID::NpadButton::ZR | Core::HID::NpadButton::RightSR);
    const u64 middle_pad = is_left ? static_cast<u64>(Core::HID::NpadButton::StickL)
                                   : static_cast<u64>(Core::HID::NpadButton::StickR);
    const u64 aux_forward = is_left ? static_cast<u64>(Core::HID::NpadButton::LeftSL | Core::HID::NpadButton::GL)
                                    : static_cast<u64>(Core::HID::NpadButton::RightSL | Core::HID::NpadButton::GR);
    const u64 aux_back = is_left ? static_cast<u64>(Core::HID::NpadButton::LeftSR)
                                 : static_cast<u64>(Core::HID::NpadButton::RightSR);

    if ((raw_buttons & (1ULL << 0)) != 0) {
        mapped |= (primary_pad & config);
    }
    if ((raw_buttons & (1ULL << 1)) != 0) {
        mapped |= (secondary_pad & config);
    }
    if ((raw_buttons & (1ULL << 2)) != 0) {
        mapped |= (middle_pad & config);
    }
    if ((raw_buttons & (1ULL << 3)) != 0) {
        mapped |= (aux_forward & config);
    }
    if ((raw_buttons & (1ULL << 4)) != 0) {
        mapped |= (aux_back & config);
    }
    return mapped;
}

bool IsSideEnabled(u32 source_types, size_t side) {
    if (source_types == 0) {
        return true;
    }
    const u32 side_bit =
        (side == 0) ? JcmsMouseController::SOURCE_LEFT_JOYCON2 : JcmsMouseController::SOURCE_RIGHT_JOYCON2;
    return (source_types & side_bit) != 0;
}

} // namespace

JcmsMouseController& JcmsMouseController::Instance() {
    static JcmsMouseController instance;
    return instance;
}

void JcmsMouseController::BindHidCore(Core::HID::HIDCore* hid_core_) noexcept {
    std::scoped_lock lock{mutex};
    hid_core = hid_core_;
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
    R_UNLESS((source_types & ~SOURCE_BOTH_JOYCON2) == 0, Kernel::ResultInvalidCombination);
    std::scoped_lock lock{mutex};
    bool updated = false;
    for (auto& reg : registrations) {
        if (reg.aruid == aruid && reg.parameters[0] <= 1U) {
            reg.merged_source_types = source_types;
            updated = true;
        }
    }
    R_UNLESS(updated, Kernel::ResultNotFound);
    R_SUCCEED();
}

Result JcmsMouseController::SetButtonConfiguration(u64 aruid, u64 configuration, size_t side) {
    R_UNLESS(side < 2, Kernel::ResultInvalidCombination);
    std::scoped_lock lock{mutex};
    bool updated = false;
    for (auto& reg : registrations) {
        if (reg.aruid == aruid && reg.parameters[0] <= 1U) {
            reg.button_configurations[side] = configuration;
            updated = true;
        }
    }
    R_UNLESS(updated, Kernel::ResultNotFound);
    R_SUCCEED();
}

Result JcmsMouseController::SetLibraryVersion(u64 aruid) {
    std::scoped_lock lock{mutex};
    for (auto& reg : registrations) {
        if (reg.aruid == aruid && reg.parameters[0] <= 1U) {
            reg.library_version_set = true;
        }
    }
    R_SUCCEED();
}

void JcmsMouseController::UpdateImuSample(size_t side, const ImuSample& sample, s64 timestamp_ns) {
    if (side >= 2) {
        return;
    }
    std::scoped_lock lock{mutex};
    IntegrateImuLocked(side, sample, timestamp_ns);
}

void JcmsMouseController::ReleaseAll(Kernel::KernelCore& kernel) {
    std::scoped_lock lock{mutex};
    for (const auto& reg : registrations) {
        if (reg.memory != nullptr) {
            reg.memory->Close(kernel);
        }
    }
    registrations.clear();
    imu_fusion = {};
    hid_core = nullptr;
}

bool JcmsMouseController::HasRegisteredMemories() const {
    std::scoped_lock lock{mutex};
    return !registrations.empty();
}

void JcmsMouseController::IntegrateImuLocked(size_t side, const ImuSample& sample,
                                             s64 timestamp_ns) {
    auto& state = imu_fusion[side];
    if (!sample.valid) {
        state.active = false;
        return;
    }

    const f32 accel_mag =
        std::sqrt(sample.accel.x * sample.accel.x + sample.accel.y * sample.accel.y +
                  sample.accel.z * sample.accel.z);
    const f32 gyro_mag =
        std::sqrt(sample.gyro.x * sample.gyro.x + sample.gyro.y * sample.gyro.y +
                  sample.gyro.z * sample.gyro.z);
    const f32 orient_xy =
        std::hypot(sample.orientation[0].x, sample.orientation[0].y);

    if (accel_mag < 0.05f && gyro_mag < 1e-4f && orient_xy < 0.5f) {
        state.active = false;
        state.yaw_rad = 0.0f;
        state.pitch_rad = 0.0f;
        state.roll_rad = 0.0f;
        return;
    }

    f32 dt = 0.0f;
    if (state.last_timestamp_ns > 0 && timestamp_ns > state.last_timestamp_ns) {
        dt = std::clamp(static_cast<f32>(timestamp_ns - state.last_timestamp_ns) * 1e-9f, 0.0f,
                        0.1f);
    }
    state.last_timestamp_ns = timestamp_ns;

    if (accel_mag > 0.2f) {
        const f32 measured_pitch =
            std::atan2(-sample.accel.x, std::hypot(sample.accel.y, sample.accel.z));
        const f32 measured_roll = std::atan2(sample.accel.y, sample.accel.z);
        state.pitch_rad =
            GYRO_COMPLEMENTARY_ALPHA * (state.pitch_rad + sample.gyro.x * dt) +
            (1.0f - GYRO_COMPLEMENTARY_ALPHA) * measured_pitch;
        state.roll_rad =
            GYRO_COMPLEMENTARY_ALPHA * (state.roll_rad + sample.gyro.y * dt) +
            (1.0f - GYRO_COMPLEMENTARY_ALPHA) * measured_roll;
    }

    if (orient_xy >= 0.5f) {
        const f32 measured_yaw = std::atan2(sample.orientation[0].y, sample.orientation[0].x);
        state.yaw_rad =
            GYRO_COMPLEMENTARY_ALPHA * (state.yaw_rad + sample.gyro.z * dt) +
            (1.0f - GYRO_COMPLEMENTARY_ALPHA) * measured_yaw;
    } else if (dt > 0.0f) {
        state.yaw_rad = (state.yaw_rad + sample.gyro.z * dt) * 0.995f;
    }
    state.active = true;
}

void JcmsMouseController::PollControllerImuLocked(s64 timestamp_ns) {
    if (hid_core == nullptr) {
        return;
    }
    auto* controller = hid_core->GetEmulatedController(hid_core->GetLastActiveController());
    if (controller == nullptr || !controller->IsConnected()) {
        controller = hid_core->GetEmulatedController(Core::HID::NpadIdType::Player1);
    }
    if (controller == nullptr || !controller->IsConnected()) {
        return;
    }
    const auto motions = controller->GetMotions();
    for (size_t side = 0; side < 2; ++side) {
        ImuSample sample{};
        sample.accel = motions[side].accel;
        sample.gyro = motions[side].gyro;
        sample.orientation = motions[side].orientation;
        sample.valid = !motions[side].is_at_rest;
        IntegrateImuLocked(side, sample, timestamp_ns);
    }
}

void JcmsMouseController::WriteRegistrationMemoryLocked(Registration& reg) const {
    if (reg.memory == nullptr || reg.memory->GetOwner() == nullptr) {
        return;
    }
    auto& owner_mem = reg.memory->GetOwner()->GetMemory();
    const auto dst_addr = reg.memory->GetSourceAddress();
    const u32 mode = reg.parameters[0];

    if (mode == 0) {
        if (reg.size >= sizeof(JcmsDualMouseSharedMemoryFormat) && reg.parameters[1] != 1U) {
            owner_mem.WriteBlock(dst_addr, &reg.dual_shared_memory,
                                 sizeof(JcmsDualMouseSharedMemoryFormat));
        } else {
            const auto& side_lifo = (reg.parameters[1] == 1U) ? reg.dual_shared_memory.right_lifo
                                                              : reg.dual_shared_memory.left_lifo;
            const std::size_t write_size =
                (std::min)(static_cast<std::size_t>(reg.size), sizeof(side_lifo));
            if (write_size > 0) {
                owner_mem.WriteBlock(dst_addr, &side_lifo, write_size);
            }
        }
        return;
    }

    const std::size_t write_size =
        (std::min)(static_cast<std::size_t>(reg.size), sizeof(reg.shared_memory));
    if (write_size > 0) {
        owner_mem.WriteBlock(dst_addr, &reg.shared_memory, write_size);
    }
}

void JcmsMouseController::UpdateSidesLocked(u32 side_mask,
                                            const Core::Timing::CoreTiming& core_timing,
                                            const Core::HID::MousePosition& position,
                                            Core::HID::MouseButton button_state, s32 delta_x,
                                            s32 delta_y, s32 scroll_x, s32 scroll_y) {
    if (registrations.empty()) {
        return;
    }

    const auto mouse_mode = Settings::values.mouse_mode.GetValue();
    const bool jcms_connected =
        mouse_mode == Settings::MouseMode::JoyCon2Mouse ||
        (mouse_mode == Settings::MouseMode::Off && Settings::values.mouse_enabled.GetValue() &&
         Settings::IsCurrentProgramSwitch2());

    u32 screen_width = Layout::ScreenUndocked::Width;
    u32 screen_height = Layout::ScreenUndocked::Height;
    ResolveJcmsDisplayResolution(screen_width, screen_height);

    const s64 timestamp = core_timing.GetGlobalTimeNs().count();
    PollControllerImuLocked(timestamp);

    const f32 res_scale_x =
        Settings::IsCurrentProgramSwitch2() ? static_cast<f32>(screen_width) / 1920.0f : 1.0f;
    const f32 res_scale_y =
        Settings::IsCurrentProgramSwitch2() ? static_cast<f32>(screen_height) / 1080.0f : 1.0f;
    const f32 jcms_sens =
        std::clamp(static_cast<f32>(Settings::values.joycon2_mouse_sensitivity.GetValue()) / 100.0f,
                   0.10f, 4.0f);
    const f32 user_sens =
        std::clamp(static_cast<f32>(Settings::values.mouse_panning_sensitivity.GetValue()) / 50.0f,
                   0.25f, 3.0f) *
        jcms_sens;
    const auto jcms_hand = Settings::values.joycon2_mouse_hand.GetValue();

    const auto compute_side_state = [&](Registration& reg, size_t target_side,
                                        const JcmsMouseState& last_entry) {
        JcmsMouseState next_state{};
        next_state.sampling_number = last_entry.sampling_number + 1;
        next_state.timestamp = timestamp;
        const u32 side_flag =
            (target_side == 0) ? SOURCE_LEFT_JOYCON2 : SOURCE_RIGHT_JOYCON2;
        next_state.source_types =
            (reg.merged_source_types != 0) ? (reg.merged_source_types & side_flag) : side_flag;

        const bool hand_allowed =
            jcms_hand == Settings::JoyCon2MouseHand::Both ||
            (jcms_hand == Settings::JoyCon2MouseHand::Left && target_side == 0) ||
            (jcms_hand == Settings::JoyCon2MouseHand::Right && target_side == 1);

        if (!jcms_connected || !hand_allowed || !IsSideEnabled(reg.merged_source_types, target_side)) {
            return next_state;
        }

        const bool disable_dpi_boost = (reg.parameters[3] & 0x4U) != 0;
        const f32 param_sx = DecodeParameterScale(reg.parameters[1]);
        const f32 param_sy =
            (reg.parameters[2] != 0) ? DecodeParameterScale(reg.parameters[2]) : param_sx;
        const f32 scale_x = (disable_dpi_boost ? 1.0f : res_scale_x) * param_sx * user_sens;
        const f32 scale_y = (disable_dpi_boost ? 1.0f : res_scale_y) * param_sy * user_sens;

        const s32 max_warp = reg.library_version_set
                                 ? static_cast<s32>(MAX_WARP_DELTA * (std::max)(1.0f, res_scale_x))
                                 : MAX_WARP_DELTA;

        next_state.is_connected = 1;
        next_state.x = static_cast<s32>(position.x * static_cast<f32>(screen_width));
        next_state.y = static_cast<s32>(position.y * static_cast<f32>(screen_height));

        f32 raw_dx = 0.0f;
        f32 raw_dy = 0.0f;
        if (last_entry.is_connected == 0) {
            raw_dx = 0.0f;
            raw_dy = 0.0f;
        } else if (delta_x != 0 || delta_y != 0) {
            raw_dx = static_cast<f32>(delta_x) * scale_x;
            raw_dy = static_cast<f32>(delta_y) * scale_y;
        } else {
            const s32 dx = next_state.x - last_entry.x;
            const s32 dy = next_state.y - last_entry.y;
            raw_dx = (std::abs(dx) > max_warp) ? 0.0f : static_cast<f32>(dx) * param_sx * user_sens;
            raw_dy = (std::abs(dy) > max_warp) ? 0.0f : static_cast<f32>(dy) * param_sy * user_sens;
        }

        // Fuse Joy-Con 2 IMU yaw rotation and surface-contact tilt gate
        const auto& imu = imu_fusion[target_side];
        if (imu.active && (raw_dx != 0.0f || raw_dy != 0.0f)) {
            const f32 cos_y = std::cos(imu.yaw_rad);
            const f32 sin_y = std::sin(imu.yaw_rad);
            const f32 rot_dx = raw_dx * cos_y - raw_dy * sin_y;
            const f32 rot_dy = raw_dx * sin_y + raw_dy * cos_y;
            const f32 max_tilt = (std::max)(std::abs(imu.pitch_rad), std::abs(imu.roll_rad));
            f32 contact_gain = 1.0f;
            if (max_tilt > LIFTOFF_TILT_RAD) {
                contact_gain = std::clamp(
                    1.0f - (max_tilt - LIFTOFF_TILT_RAD) / (FULL_LIFTOFF_RAD - LIFTOFF_TILT_RAD),
                    0.0f, 1.0f);
            }
            raw_dx = rot_dx * contact_gain;
            raw_dy = rot_dy * contact_gain;
        }

        if ((reg.parameters[3] & 0x1U) != 0) {
            raw_dx = -raw_dx;
        }
        if ((reg.parameters[3] & 0x2U) != 0) {
            raw_dy = -raw_dy;
        }

        next_state.delta_x = static_cast<s32>(std::lround(raw_dx));
        next_state.delta_y = static_cast<s32>(std::lround(raw_dy));
        next_state.scroll_x = scroll_x;
        next_state.scroll_y = scroll_y;
        next_state.buttons = ApplyButtonConfiguration(static_cast<u64>(button_state.raw),
                                                      reg.button_configurations[target_side],
                                                      target_side);
        return next_state;
    };

    for (auto& reg : registrations) {
        if ((side_mask & 1U) != 0) {
            auto& left_lifo = reg.dual_shared_memory.left_lifo;
            left_lifo.WriteNextEntry(
                compute_side_state(reg, 0, left_lifo.ReadCurrentEntry().state));
            left_lifo.timestamp = timestamp;
        }
        if ((side_mask & 2U) != 0) {
            auto& right_lifo = reg.dual_shared_memory.right_lifo;
            right_lifo.WriteNextEntry(
                compute_side_state(reg, 1, right_lifo.ReadCurrentEntry().state));
            right_lifo.timestamp = timestamp;
        }

        if (reg.parameters[0] == 1U) {
            const auto& left_cur = reg.dual_shared_memory.left_lifo.ReadCurrentEntry().state;
            const auto& right_cur = reg.dual_shared_memory.right_lifo.ReadCurrentEntry().state;
            const auto& last_merged = reg.shared_memory.lifo.ReadCurrentEntry().state;
            const bool use_left = IsSideEnabled(reg.merged_source_types, 0);
            const bool use_right = IsSideEnabled(reg.merged_source_types, 1);

            JcmsMouseState merged{};
            if (use_left && !use_right) {
                merged = left_cur;
            } else if (use_right && !use_left) {
                merged = right_cur;
            } else {
                merged = (right_cur.is_connected != 0) ? right_cur : left_cur;
                merged.buttons = left_cur.buttons | right_cur.buttons;
                merged.is_connected = (left_cur.is_connected | right_cur.is_connected);
            }
            merged.sampling_number = last_merged.sampling_number + 1;
            merged.timestamp = timestamp;
            merged.source_types =
                (reg.merged_source_types != 0) ? reg.merged_source_types : SOURCE_BOTH_JOYCON2;
            reg.shared_memory.lifo.WriteNextEntry(merged);
            reg.shared_memory.lifo.timestamp = timestamp;
        }

        WriteRegistrationMemoryLocked(reg);
    }
}

void JcmsMouseController::UpdateSide(size_t side, const Core::Timing::CoreTiming& core_timing,
                                     const Core::HID::MousePosition& position,
                                     Core::HID::MouseButton button_state, s32 delta_x, s32 delta_y,
                                     s32 scroll_x, s32 scroll_y) {
    if (side >= 2) {
        return;
    }
    std::scoped_lock lock{mutex};
    UpdateSidesLocked(1U << side, core_timing, position, button_state, delta_x, delta_y, scroll_x,
                      scroll_y);
}

void JcmsMouseController::Update(const Core::Timing::CoreTiming& core_timing,
                                 const Core::HID::MousePosition& position,
                                 Core::HID::MouseButton button_state, s32 delta_x, s32 delta_y,
                                 s32 scroll_x, s32 scroll_y) {
    std::scoped_lock lock{mutex};
    UpdateSidesLocked(0x3U, core_timing, position, button_state, delta_x, delta_y, scroll_x,
                      scroll_y);
}

} // namespace Service::HID
