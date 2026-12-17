// SPDX-FileCopyrightText: Copyright 2024 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cmath>
#include <cstring>

#include "hid_core/frontend/emulated_controller.h"
#include "hid_core/hid_result.h"
#include "hid_core/resources/npad/npad_types.h"
#include "hid_core/resources/npad/npad_vibration.h"
#include "hid_core/resources/vibration/vibration_device.h"

namespace Service::HID {

namespace {
constexpr f32 V1_LOW_FREQ_MIN = 40.875885f;
constexpr f32 V1_LOW_FREQ_MAX = 626.286133f;
constexpr f32 V1_HIGH_FREQ_MIN = 81.75177f;
constexpr f32 V1_HIGH_FREQ_MAX = 1252.572266f;
constexpr f32 V2_WIDEBAND_FREQ_MIN = 20.0f;
constexpr f32 V2_WIDEBAND_FREQ_MAX = 1600.0f;

f32 SanitizeAmplitude(f32 amp) {
    if (!std::isfinite(amp)) {
        return 0.0f;
    }
    return std::clamp(amp, 0.0f, 1.0f);
}

f32 SanitizeFrequency(f32 freq, f32 fallback, f32 min_hz, f32 max_hz) {
    if (!std::isfinite(freq) || freq <= 0.0f) {
        return fallback;
    }
    return std::clamp(freq, min_hz, max_hz);
}

// Decodes a 4-byte packed Joy-Con / Joy-Con 2 LRA frequency+amplitude frame
void DecodePackedLraFrame(const u8* frame, f32& out_low_amp, f32& out_low_freq, f32& out_high_amp,
                          f32& out_high_freq) {
    const u8 hf_byte = frame[0];
    const u8 hf_amp_byte = frame[1];
    const u8 lf_byte = frame[2];
    const u8 lf_amp_byte = frame[3];

    const u32 hf_idx = static_cast<u32>(hf_byte) + ((static_cast<u32>(hf_amp_byte) & 0x01U) << 8);
    const u32 hf_amp_idx = (static_cast<u32>(hf_amp_byte) >> 1) & 0x7FU;
    const u32 lf_idx = static_cast<u32>(lf_byte) & 0x7FU;
    const u32 lf_amp_idx =
        ((static_cast<u32>(lf_byte) >> 7) & 0x01U) | ((static_cast<u32>(lf_amp_byte) & 0x3FU) << 1);

    out_high_amp = std::clamp(static_cast<f32>(hf_amp_idx) / 127.0f, 0.0f, 1.0f);
    out_low_amp = std::clamp(static_cast<f32>(lf_amp_idx) / 127.0f, 0.0f, 1.0f);

    out_high_freq =
        (hf_idx > 0) ? std::clamp(32.0f * std::exp2(static_cast<f32>(hf_idx) / 64.0f),
                                  V1_HIGH_FREQ_MIN, V2_WIDEBAND_FREQ_MAX)
                     : 320.0f;
    out_low_freq =
        (lf_idx > 0) ? std::clamp(32.0f * std::exp2(static_cast<f32>(lf_idx) / 32.0f),
                                  V2_WIDEBAND_FREQ_MIN, V1_LOW_FREQ_MAX)
                     : 160.0f;
}

} // namespace

NpadVibrationDevice::NpadVibrationDevice() {}

Result NpadVibrationDevice::Activate() {
    if (ref_counter == 0 && is_mounted) {
        f32 volume = 1.0f;
        const auto result = vibration_handler->GetVibrationVolume(volume);
        if (result.IsSuccess()) {
            xcd_handle->SetVibration(device_index, Core::HID::DEFAULT_VIBRATION_VALUE);
            // TODO: SendNotificationPattern;
        }
    }

    ref_counter++;
    return ResultSuccess;
}

Result NpadVibrationDevice::Deactivate() {
    if (ref_counter == 1 && is_mounted) {
        f32 volume = 1.0f;
        const auto result = vibration_handler->GetVibrationVolume(volume);
        if (result.IsSuccess()) {
            xcd_handle->SetVibration(device_index, Core::HID::DEFAULT_VIBRATION_VALUE);
            // TODO: SendNotificationPattern;
        }
    }

    if (ref_counter > 0) {
        ref_counter--;
    }

    if (ref_counter == 0) {
        last_v2_value = Core::HID::DEFAULT_VIBRATION_VALUE_V2;
        hd_rumble_v2_active = false;
    }

    return ResultSuccess;
}

Result NpadVibrationDevice::Mount(IAbstractedPad& abstracted_pad, Core::HID::DeviceIndex index,
                                  NpadVibration* handler) {
    if (!abstracted_pad.internal_flags.is_connected) {
        return ResultSuccess;
    }
    xcd_handle = abstracted_pad.xcd_handle;
    device_index = index;
    vibration_handler = handler;
    is_mounted = true;

    if (ref_counter == 0) {
        return ResultSuccess;
    }

    f32 volume{1.0f};
    const auto result = vibration_handler->GetVibrationVolume(volume);
    if (result.IsSuccess()) {
        xcd_handle->SetVibration(false);
    }

    return ResultSuccess;
}

Result NpadVibrationDevice::Unmount() {
    last_v2_value = Core::HID::DEFAULT_VIBRATION_VALUE_V2;
    hd_rumble_v2_active = false;

    if (ref_counter == 0 || !is_mounted) {
        is_mounted = false;
        return ResultSuccess;
    }

    f32 volume{1.0f};
    const auto result = vibration_handler->GetVibrationVolume(volume);
    if (result.IsSuccess()) {
        xcd_handle->SetVibration(device_index, Core::HID::DEFAULT_VIBRATION_VALUE);
    }

    is_mounted = false;
    return ResultSuccess;
}

Result NpadVibrationDevice::SendVibrationValue(const Core::HID::VibrationValue& value) {
    if (ref_counter == 0) {
        return ResultVibrationNotInitialized;
    }
    if (!is_mounted) {
        return ResultSuccess;
    }

    f32 volume = 1.0f;
    const auto result = vibration_handler->GetVibrationVolume(volume);
    if (result.IsError()) {
        return result;
    }
    if (volume <= 0.0f) {
        xcd_handle->SetVibration(device_index, Core::HID::DEFAULT_VIBRATION_VALUE);
        last_v2_value = Core::HID::DEFAULT_VIBRATION_VALUE_V2;
        hd_rumble_v2_active = false;
        return ResultSuccess;
    }

    Core::HID::VibrationValue vibration_value = value;
    vibration_value.high_amplitude *= volume;
    vibration_value.low_amplitude *= volume;

    last_v2_value = Core::HID::DEFAULT_VIBRATION_VALUE_V2;
    last_v2_value.low_amplitude = vibration_value.low_amplitude;
    last_v2_value.low_frequency = vibration_value.low_frequency;
    last_v2_value.high_amplitude = vibration_value.high_amplitude;
    last_v2_value.high_frequency = vibration_value.high_frequency;
    hd_rumble_v2_active = false;

    xcd_handle->SetVibration(device_index, vibration_value);
    return ResultSuccess;
}

Result NpadVibrationDevice::SendVibrationNotificationPattern([[maybe_unused]] u32 pattern) {
    if (!is_mounted) {
        return ResultSuccess;
    }

    f32 volume = 1.0f;
    const auto result = vibration_handler->GetVibrationVolume(volume);
    if (result.IsError()) {
        return result;
    }
    if (volume <= 0.0) {
        pattern = 0;
    }

    // TODO: SendVibrationNotificationPattern;
    return ResultSuccess;
}

Result NpadVibrationDevice::GetActualVibrationValue(Core::HID::VibrationValue& out_value) const {
    if (ref_counter < 1) {
        return ResultVibrationNotInitialized;
    }

    out_value = Core::HID::DEFAULT_VIBRATION_VALUE;
    if (!is_mounted) {
        return ResultSuccess;
    }

    out_value = xcd_handle->GetActualVibrationValue(device_index);
    return ResultSuccess;
}

Core::HID::VibrationValue NpadVibrationDevice::DownmixV2ToV1(
    const Core::HID::VibrationValueV2& value) {
    const f32 low_amp = SanitizeAmplitude(value.low_amplitude);
    const f32 high_amp = SanitizeAmplitude(value.high_amplitude);
    const f32 mid_amp = SanitizeAmplitude(value.mid_amplitude);

    const f32 low_freq =
        SanitizeFrequency(value.low_frequency, 160.0f, V2_WIDEBAND_FREQ_MIN, V1_LOW_FREQ_MAX);
    const f32 high_freq =
        SanitizeFrequency(value.high_frequency, 320.0f, V1_HIGH_FREQ_MIN, V2_WIDEBAND_FREQ_MAX);
    const f32 mid_freq =
        SanitizeFrequency(value.mid_frequency, 240.0f, V2_WIDEBAND_FREQ_MIN, V2_WIDEBAND_FREQ_MAX);

    f32 gain = std::isfinite(value.envelope_gain) ? std::clamp(value.envelope_gain, 0.0f, 2.0f)
                                                  : 1.0f;
    if (gain == 0.0f && value.flags == 0 && (low_amp > 0.0f || high_amp > 0.0f || mid_amp > 0.0f)) {
        gain = 1.0f;
    }

    const auto flags = static_cast<Core::HID::VibrationV2Flags>(value.flags);
    const f32 transient_boost =
        True(flags & Core::HID::VibrationV2Flags::TransientBoost) ? 1.15f : 1.0f;
    const f32 dampen = True(flags & Core::HID::VibrationV2Flags::PhaseDampen) ? 0.85f : 1.0f;

    // Crossover split for the HD Rumble 2 harmonic/mid band into low and high LRA actuators
    const f32 high_weight = std::clamp((mid_freq - 160.0f) / (320.0f - 160.0f), 0.0f, 1.0f);
    const f32 low_weight = 1.0f - high_weight;

    const f32 mixed_low_amp = std::hypot(low_amp, mid_amp * low_weight) * gain * dampen;
    const f32 mixed_high_amp =
        std::hypot(high_amp, mid_amp * high_weight) * gain * transient_boost * dampen;

    const f32 low_energy = low_amp + mid_amp * low_weight;
    const f32 high_energy = high_amp + mid_amp * high_weight;

    const f32 blended_low_freq =
        (low_energy > 1e-4f) ? (low_freq * low_amp + mid_freq * mid_amp * low_weight) / low_energy
                             : low_freq;
    const f32 blended_high_freq =
        (high_energy > 1e-4f)
            ? (high_freq * high_amp + mid_freq * mid_amp * high_weight) / high_energy
            : high_freq;

    return Core::HID::VibrationValue{
        .low_amplitude = std::clamp(mixed_low_amp, 0.0f, 1.0f),
        .low_frequency = std::clamp(blended_low_freq, V1_LOW_FREQ_MIN, V1_LOW_FREQ_MAX),
        .high_amplitude = std::clamp(mixed_high_amp, 0.0f, 1.0f),
        .high_frequency = std::clamp(blended_high_freq, V1_HIGH_FREQ_MIN, V1_HIGH_FREQ_MAX),
    };
}

bool NpadVibrationDevice::DecodeVibrationPacketV2(std::span<const u8> packet, u32 mode,
                                                  Core::HID::VibrationValueV2& out_value) {
    out_value = Core::HID::DEFAULT_VIBRATION_VALUE_V2;
    if (packet.empty()) {
        return false;
    }

    if (packet.size() >= sizeof(Core::HID::VibrationValueV2)) {
        Core::HID::VibrationValueV2 raw{};
        std::memcpy(&raw, packet.data(), sizeof(raw));
        if (!std::isfinite(raw.low_amplitude) || !std::isfinite(raw.high_amplitude) ||
            !std::isfinite(raw.low_frequency) || !std::isfinite(raw.high_frequency)) {
            return false;
        }
        out_value = raw;
        if (mode == 2U) {
            out_value.flags |= static_cast<u32>(Core::HID::VibrationV2Flags::Wideband);
        }
        return true;
    }

    if (packet.size() >= sizeof(Core::HID::VibrationValue)) {
        Core::HID::VibrationValue v1{};
        std::memcpy(&v1, packet.data(), sizeof(v1));
        if (!std::isfinite(v1.low_amplitude) || !std::isfinite(v1.high_amplitude) ||
            !std::isfinite(v1.low_frequency) || !std::isfinite(v1.high_frequency)) {
            return false;
        }
        out_value.low_amplitude = v1.low_amplitude;
        out_value.low_frequency = v1.low_frequency;
        out_value.high_amplitude = v1.high_amplitude;
        out_value.high_frequency = v1.high_frequency;
        out_value.envelope_gain = 1.0f;
        if (mode == 2U) {
            out_value.flags = static_cast<u32>(Core::HID::VibrationV2Flags::Wideband |
                                               Core::HID::VibrationV2Flags::TransientBoost);
        } else if (mode != 0U) {
            out_value.flags = static_cast<u32>(Core::HID::VibrationV2Flags::Wideband);
        }
        return true;
    }

    if (packet.size() >= 8) {
        // Dual sub-frame packed HD Rumble 2 LRA packet (2 x 4 bytes)
        f32 l_amp0{}, l_freq0{}, h_amp0{}, h_freq0{};
        f32 l_amp1{}, l_freq1{}, h_amp1{}, h_freq1{};
        DecodePackedLraFrame(packet.data(), l_amp0, l_freq0, h_amp0, h_freq0);
        DecodePackedLraFrame(packet.data() + 4, l_amp1, l_freq1, h_amp1, h_freq1);

        out_value.low_amplitude = (std::max)(l_amp0, l_amp1);
        out_value.low_frequency = (l_amp0 >= l_amp1) ? l_freq0 : l_freq1;
        out_value.high_amplitude = (std::max)(h_amp0, h_amp1);
        out_value.high_frequency = (h_amp0 >= h_amp1) ? h_freq0 : h_freq1;
        out_value.mid_amplitude = 0.5f * std::hypot((std::min)(l_amp0, l_amp1),
                                                    (std::min)(h_amp0, h_amp1));
        out_value.mid_frequency = 0.5f * (l_freq1 + h_freq1);
        out_value.envelope_gain = 1.0f;
        out_value.flags = static_cast<u32>(Core::HID::VibrationV2Flags::Wideband |
                                           Core::HID::VibrationV2Flags::HighRateDualFrame);
        return true;
    }

    if (packet.size() >= 4) {
        DecodePackedLraFrame(packet.data(), out_value.low_amplitude, out_value.low_frequency,
                             out_value.high_amplitude, out_value.high_frequency);
        out_value.envelope_gain = 1.0f;
        out_value.flags = static_cast<u32>(Core::HID::VibrationV2Flags::Wideband);
        return true;
    }

    return false;
}

Result NpadVibrationDevice::SendVibrationValueV2(const Core::HID::VibrationValueV2& value) {
    if (ref_counter == 0) {
        return ResultVibrationNotInitialized;
    }
    if (!is_mounted) {
        return ResultSuccess;
    }

    f32 volume = 1.0f;
    const auto result = vibration_handler->GetVibrationVolume(volume);
    if (result.IsError()) {
        return result;
    }
    if (volume <= 0.0f) {
        xcd_handle->SetVibration(device_index, Core::HID::DEFAULT_VIBRATION_VALUE);
        last_v2_value = Core::HID::DEFAULT_VIBRATION_VALUE_V2;
        hd_rumble_v2_active = false;
        return ResultSuccess;
    }

    Core::HID::VibrationValueV2 scaled = value;
    scaled.low_amplitude = SanitizeAmplitude(scaled.low_amplitude) * volume;
    scaled.high_amplitude = SanitizeAmplitude(scaled.high_amplitude) * volume;
    scaled.mid_amplitude = SanitizeAmplitude(scaled.mid_amplitude) * volume;
    last_v2_value = scaled;
    hd_rumble_v2_active = true;

    const auto downmixed = DownmixV2ToV1(scaled);
    xcd_handle->SetVibration(device_index, downmixed);
    return ResultSuccess;
}

Result NpadVibrationDevice::SendVibrationPacketV2(std::span<const u8> packet, u32 mode) {
    Core::HID::VibrationValueV2 decoded{};
    if (!DecodeVibrationPacketV2(packet, mode, decoded)) {
        return ResultSuccess;
    }
    return SendVibrationValueV2(decoded);
}

Result NpadVibrationDevice::GetActualVibrationValueV2(
    Core::HID::VibrationValueV2& out_value) const {
    if (ref_counter < 1) {
        return ResultVibrationNotInitialized;
    }

    out_value = Core::HID::DEFAULT_VIBRATION_VALUE_V2;
    if (!is_mounted) {
        return ResultSuccess;
    }

    if (hd_rumble_v2_active) {
        out_value = last_v2_value;
        return ResultSuccess;
    }

    const auto actual_v1 = xcd_handle->GetActualVibrationValue(device_index);
    out_value.low_amplitude = actual_v1.low_amplitude;
    out_value.low_frequency = actual_v1.low_frequency;
    out_value.high_amplitude = actual_v1.high_amplitude;
    out_value.high_frequency = actual_v1.high_frequency;
    return ResultSuccess;
}

bool NpadVibrationDevice::IsHdRumble2Active() const noexcept {
    return hd_rumble_v2_active;
}

} // namespace Service::HID
