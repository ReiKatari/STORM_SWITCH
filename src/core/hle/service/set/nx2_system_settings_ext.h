// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common/common_types.h"
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/settings.h"
#include "core/hle/api_version.h"
#include "core/hle/service/set/settings_types.h"

namespace Service::Set::Nx2Ext {

inline constexpr u32 OunceProductModel = 7;

template <typename T>
inline std::vector<u8> ToBytes(const T& value) {
    static_assert(std::is_trivially_copyable_v<T>);
    const auto* begin = reinterpret_cast<const u8*>(&value);
    return std::vector<u8>(begin, begin + sizeof(T));
}

template <typename SettingsMap>
inline void PopulateSwitch2Settings(SettingsMap& ret) {
    const bool is_sw2 = ::Settings::IsCurrentProgramSwitch2();
    const bool hdr_on = ::Settings::values.enable_hdr10.GetValue();

    ret["tv_output"]["allow_4k"] = ToBytes(bool{is_sw2});
    ret["tv_output"]["allow_120hz"] = ToBytes(bool{is_sw2});
    ret["tv_output"]["allow_vrr"] = ToBytes(bool{is_sw2});
    ret["tv_output"]["hdr_enabled"] = ToBytes(bool{hdr_on});
    ret["tv_output"]["hdr_paper_white_nits"] = ToBytes(u32{200});
    ret["tv_output"]["hdr_max_luminance_nits"] = ToBytes(u32{1000});

    ret["hdr"]["is_enabled"] = ToBytes(bool{hdr_on});
    ret["hdr"]["paper_white_nits"] = ToBytes(u32{200});

    ret["hid"]["mouse_sensitivity"] =
        ToBytes(u32{::Settings::values.mouse_panning_sensitivity.GetValue()});
    ret["hid"]["has_c_button"] = ToBytes(bool{is_sw2});
    ret["hid"]["has_gl_gr_buttons"] = ToBytes(bool{is_sw2});

    ret["game_chat"]["enabled"] = ToBytes(bool{is_sw2});
    ret["game_chat"]["mic_enabled"] = ToBytes(bool{is_sw2});
    ret["game_chat"]["camera_enabled"] = ToBytes(bool{false});

    ret["system_mode"]["ounce_enabled"] = ToBytes(bool{is_sw2});
}

inline void PatchFirmwareForSwitch2(FirmwareVersionFormat& out_firmware) {
    if (!::Settings::IsCurrentProgramSwitch2()) {
        return;
    }
    std::memcpy(out_firmware.platform.data(), HLE::ApiVersion::OUNCE_PLATFORM_STRING,
                sizeof(HLE::ApiVersion::OUNCE_PLATFORM_STRING));
    std::memcpy(out_firmware.display_title.data(), HLE::ApiVersion::OUNCE_DISPLAY_TITLE,
                sizeof(HLE::ApiVersion::OUNCE_DISPLAY_TITLE));
}

inline u32 GetProductModelId() {
    return ::Settings::IsCurrentProgramSwitch2() ? OunceProductModel : 1U;
}

inline u32 ConvertProductModelNameToId(std::string_view name) {
    if (name == "Ounce" || name == "BEE") return OunceProductModel;
    if (name == "Aula" || name == "HEG") return 6U;
    if (name == "Calcio") return 5U;
    if (name == "Hoag" || name == "HDH") return 2U;
    if (name == "Iowa" || name == "HAD") return 3U;
    if (name == "Icosa" || name == "NX" || name == "HAC") return 1U;
    return 0U;
}

inline std::array<char, 0x20> ConvertProductModelIdToName(u32 model_id) {
    std::array<char, 0x20> out{};
    std::string_view name;
    switch (model_id) {
    case 1: name = "NX"; break;
    case 2: name = "Copper"; break;
    case 3: name = "Iowa"; break;
    case 4: name = "Hoag"; break;
    case 5: name = "Calcio"; break;
    case 6: name = "Aula"; break;
    case OunceProductModel: name = "Ounce"; break;
    default: return out;
    }
    std::memcpy(out.data(), name.data(), (std::min)(name.size(), out.size() - 1));
    return out;
}

inline std::filesystem::path GetAccountUserSettingsPath() {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) /
           "system/save/8000000000000050/account_user_settings.dat";
}

inline AccountUserSettings LoadAccountUserSettings() {
    AccountUserSettings settings{};
    const auto path = GetAccountUserSettingsPath();
    if (std::filesystem::exists(path)) {
        std::ifstream file(path, std::ios::binary);
        if (file) {
            file.read(reinterpret_cast<char*>(settings.data.data()), settings.data.size());
        }
    }
    return settings;
}

inline void StoreAccountUserSettings(const AccountUserSettings& settings) {
    const auto path = GetAccountUserSettingsPath();
    (void)Common::FS::CreateDirs(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (file) {
        file.write(reinterpret_cast<const char*>(settings.data.data()), settings.data.size());
    }
}


using SettingsMap =
    std::map<std::string, std::map<std::string, std::vector<u8>, std::less<>>, std::less<>>;

inline SettingsMap BuildAllSettings() {
    SettingsMap ret;
    ret["hbloader"]["applet_heap_size"] = ToBytes(u64{0x0});
    ret["hbloader"]["applet_heap_reservation_size"] = ToBytes(u64{0x8600000});
    ret["time"]["notify_time_to_fs_interval_seconds"] = ToBytes(s32{600});
    ret["time"]["standard_network_clock_sufficient_accuracy_minutes"] = ToBytes(s32{43200});
    ret["time"]["standard_steady_clock_rtc_update_interval_minutes"] = ToBytes(s32{5});
    ret["time"]["standard_steady_clock_test_offset_minutes"] = ToBytes(s32{0});
    ret["time"]["standard_user_clock_initial_year"] = ToBytes(s32{2023});
    ret["hid"]["has_rail_interface"] = ToBytes(bool{true});
    ret["hid"]["has_sio_mcu"] = ToBytes(bool{true});
    ret["hid_debug"]["enables_debugpad"] = ToBytes(bool{true});
    ret["hid_debug"]["manages_devices"] = ToBytes(bool{true});
    ret["hid_debug"]["manages_touch_ic_i2c"] = ToBytes(bool{true});
    ret["hid_debug"]["emulate_future_device"] = ToBytes(bool{false});
    ret["hid_debug"]["emulate_mcu_hardware_error"] = ToBytes(bool{false});
    ret["hid_debug"]["enables_rail"] = ToBytes(bool{true});
    ret["hid_debug"]["emulate_firmware_update_failure"] = ToBytes(bool{false});
    ret["hid_debug"]["failure_firmware_update"] = ToBytes(s32{0});
    ret["hid_debug"]["ble_disabled"] = ToBytes(bool{false});
    ret["hid_debug"]["dscale_disabled"] = ToBytes(bool{false});
    ret["hid_debug"]["force_handheld"] = ToBytes(bool{true});
    ret["hid_debug"]["disabled_features_per_id"] = std::vector<u8>(0xa8);
    ret["hid_debug"]["touch_firmware_auto_update_disabled"] = ToBytes(bool{false});
    ret["mii"]["is_db_test_mode_enabled"] = ToBytes(bool{false});
    ret["settings_debug"]["is_debug_mode_enabled"] = ToBytes(bool{false});
    ret["err"]["applet_auto_close"] = ToBytes(bool{false});
    PopulateSwitch2Settings(ret);
    return ret;
}

} // namespace Service::Set::Nx2Ext
