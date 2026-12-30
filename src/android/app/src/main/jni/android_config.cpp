// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <regex>
#include <common/fs/path_util.h>
#include <common/logging.h>
#include <common/settings.h>
#include <input_common/main.h>
#include "android_config.h"
#include "android_settings.h"
#include "common/settings_setting.h"

namespace {
bool IsLegacyAppPrivatePath(const std::string& path) {
    if (path.empty()) {
        return false;
    }
    static const std::regex kLegacyPackageFilesRegex{
        R"((?:dev\.storm_switch(?:\.[A-Za-z0-9_]+)?|com\.miHoYo\.Yuanshen(?:\.[A-Za-z0-9_]+)?)/files)",
        std::regex::ECMAScript | std::regex::icase};
    return std::regex_search(path, kLegacyPackageFilesRegex);
}
} // namespace

AndroidConfig::AndroidConfig(const std::string& config_name, ConfigType config_type)
    : Config(config_type) {
    // B-02: Load existing config without forcing redundant SaveValues()/SaveAndroidValues() disk
    // writes on every cold start. Only persist defaults when initializing a fresh empty file.
    Initialize(config_name, false);
    if (config_type != ConfigType::InputProfile) {
        CSimpleIniA::TNamesDepend sections;
        if (config) {
            config->GetAllSections(sections);
        }
        const bool is_fresh_config = sections.empty();
        ReadValues();
        ReadAndroidValues();
        if (global && is_fresh_config) {
            SaveAllValues();
        }
    }
}

void AndroidConfig::ReloadAllValues() {
    // Ensure the INI file is current before reloading values.
    SetUpIni();

    Reload();
    ReadAndroidValues();
}

void AndroidConfig::SaveAllValues() {
    SaveValues();
    SaveAndroidValues();
}

void AndroidConfig::ReadAndroidValues() {
    ReadAndroidUIValues();
    if (AndroidSettings::values.pipeline_worker_count.GetValue() > 0 &&
        AndroidSettings::values.pipeline_worker_count.GetValue() !=
            AndroidSettings::values.pipeline_worker_count.GetDefault() &&
        Settings::values.pipeline_worker_threads.GetValue() == 0) {
        Settings::values.pipeline_worker_threads.SetValue(
            static_cast<u32>(AndroidSettings::values.pipeline_worker_count.GetValue()));
    } else if (Settings::values.pipeline_worker_threads.GetValue() > 0) {
        AndroidSettings::values.pipeline_worker_count.SetValue(
            static_cast<s32>(Settings::values.pipeline_worker_threads.GetValue()));
    }
    // Enforce Vulkan graphics backend on Android
    Settings::values.renderer_backend.SetValue(Settings::RendererBackend::Vulkan);
    if (global) {
        ReadUIValues();
        BeginGroup(Settings::TranslateCategory(Settings::Category::DataStorage));
        Settings::values.ext_content_from_game_dirs = ReadBooleanSetting(
            std::string("ext_content_from_game_dirs"),
            std::make_optional(
                Settings::values.ext_content_from_game_dirs.GetDefault()));
        EndGroup();
        ReadOverlayValues();
    }
    ReadDriverValues();
    ReadAndroidControlValues();
}

void AndroidConfig::ReadAndroidUIValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Android));

    ReadCategory(Settings::Category::Android);

    EndGroup();
}

void AndroidConfig::ReadUIValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Ui));

    ReadPathValues();

    EndGroup();
}

void AndroidConfig::ReadPathValues() {
    if (!global) {
        return;
    }
    BeginGroup(Settings::TranslateCategory(Settings::Category::Paths));

    AndroidSettings::values.game_dirs.clear();
    const int gamedirs_size = BeginArray(std::string("gamedirs"));
    if (gamedirs_size > 0) {
        for (int i = 0; i < gamedirs_size; ++i) {
            SetArrayIndex(i);
            AndroidSettings::GameDir game_dir;
            game_dir.path = ReadStringSetting(std::string("path"));
            game_dir.deep_scan =
                ReadBooleanSetting(std::string("deep_scan"), std::make_optional(false));
            if (game_dir.path.empty()) {
                continue;
            }
            const bool exists = std::any_of(
                AndroidSettings::values.game_dirs.begin(), AndroidSettings::values.game_dirs.end(),
                [&](const AndroidSettings::GameDir& d) { return d.path == game_dir.path; });
            if (!exists) {
                AndroidSettings::values.game_dirs.push_back(game_dir);
            }
        }
    }
    EndArray();

    // Read external content directories
    const int external_dirs_size = BeginArray(std::string("external_content_dirs"));
    if (external_dirs_size > 0) {
        Settings::values.external_content_dirs.clear();
        for (int i = 0; i < external_dirs_size; ++i) {
            SetArrayIndex(i);
            std::string dir_path = ReadStringSetting(std::string("path"));
            if (!dir_path.empty()) {
                const bool exists = std::any_of(
                    Settings::values.external_content_dirs.begin(), Settings::values.external_content_dirs.end(),
                    [&](const std::string& d) { return d == dir_path; });
                if (!exists) {
                    Settings::values.external_content_dirs.push_back(dir_path);
                }
            }
        }
    }
    EndArray();

    const auto nand_dir_setting = ReadStringSetting(std::string("nand_directory"));
    if (!nand_dir_setting.empty() && !IsLegacyAppPrivatePath(nand_dir_setting)) {
        Common::FS::SetEdenPath(Common::FS::EdenPath::NANDDir, nand_dir_setting);
    } else {
        Common::FS::SetEdenPath(Common::FS::EdenPath::NANDDir, "/storage/emulated/0/STORM SWITCH/nand");
    }

    const auto sdmc_dir_setting = ReadStringSetting(std::string("sdmc_directory"));
    if (!sdmc_dir_setting.empty() && !IsLegacyAppPrivatePath(sdmc_dir_setting)) {
        Common::FS::SetEdenPath(Common::FS::EdenPath::SDMCDir, sdmc_dir_setting);
    } else {
        Common::FS::SetEdenPath(Common::FS::EdenPath::SDMCDir, "/storage/emulated/0/STORM SWITCH/sdmc");
    }

    const auto save_dir_setting = ReadStringSetting(std::string("save_directory"));
    if (save_dir_setting.empty() || IsLegacyAppPrivatePath(save_dir_setting)) {
        const auto default_save = std::filesystem::path(Common::FS::GetEdenPathString(Common::FS::EdenPath::NANDDir));
        Common::FS::SetEdenPath(Common::FS::EdenPath::SaveDir, default_save.string());
    } else {
        Common::FS::SetEdenPath(Common::FS::EdenPath::SaveDir, save_dir_setting);
    }

    Common::FS::SetEdenPath(Common::FS::EdenPath::KeysDir, "/storage/emulated/0/STORM SWITCH/keys");
    Common::FS::SetEdenPath(Common::FS::EdenPath::LoadDir, "/storage/emulated/0/STORM SWITCH/load");
    Common::FS::SetEdenPath(Common::FS::EdenPath::AmiiboDir, "/storage/emulated/0/STORM SWITCH/amiibo");
    Common::FS::SetEdenPath(Common::FS::EdenPath::ScreenshotsDir, "/storage/emulated/0/STORM SWITCH/screenshots");

    EndGroup();
}

void AndroidConfig::ReadDriverValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::GpuDriver));

    ReadCategory(Settings::Category::GpuDriver);

    EndGroup();
}

void AndroidConfig::ReadOverlayValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Overlay));

    ReadCategory(Settings::Category::Overlay);

    AndroidSettings::values.overlay_control_data.clear();
    const int control_data_size = BeginArray("control_data");
    for (int i = 0; i < control_data_size; ++i) {
        SetArrayIndex(i);
        AndroidSettings::OverlayControlData control_data;
        control_data.id = ReadStringSetting(std::string("id"));
        control_data.enabled = ReadBooleanSetting(std::string("enabled"));
        control_data.landscape_position.first =
            ReadDoubleSetting(std::string("landscape\\x_position"));
        control_data.landscape_position.second =
            ReadDoubleSetting(std::string("landscape\\y_position"));
        control_data.portrait_position.first =
            ReadDoubleSetting(std::string("portrait\\x_position"));
        control_data.portrait_position.second =
            ReadDoubleSetting(std::string("portrait\\y_position"));
        control_data.foldable_position.first =
            ReadDoubleSetting(std::string("foldable\\x_position"));
        control_data.foldable_position.second =
            ReadDoubleSetting(std::string("foldable\\y_position"));
        control_data.individual_scale = static_cast<float>(ReadDoubleSetting(std::string("individual_scale")));
        control_data.individual_opacity = static_cast<float>(ReadDoubleSetting(std::string("individual_opacity"), 1.0));
        AndroidSettings::values.overlay_control_data.push_back(control_data);
    }
    EndArray();

    EndGroup();
}

void AndroidConfig::ReadAndroidPlayerValues(std::size_t player_index) {
    std::string player_prefix;
    if (type != ConfigType::InputProfile) {
        player_prefix.append("player_").append(ToString(player_index)).append("_");
    }

    auto& player = Settings::values.players.GetValue()[player_index];
    if (IsCustomConfig()) {
        const auto profile_name =
            ReadStringSetting(std::string(player_prefix).append("profile_name"));
        if (profile_name.empty()) {
            // Use the global input config
            player = Settings::values.players.GetValue(true)[player_index];
            player.profile_name = "";
            return;
        }
    }

    // Android doesn't have default options for controllers. We have the input overlay for that.
    for (int i = 0; i < Settings::NativeButton::NumButtons; ++i) {
        const std::string default_param;
        auto& player_buttons = player.buttons[i];

        player_buttons = ReadStringSetting(
            std::string(player_prefix).append(Settings::NativeButton::mapping[i]), default_param);
        if (player_buttons.empty()) {
            player_buttons = default_param;
        }
    }
    for (int i = 0; i < Settings::NativeAnalog::NumAnalogs; ++i) {
        const std::string default_param;
        auto& player_analogs = player.analogs[i];

        player_analogs = ReadStringSetting(
            std::string(player_prefix).append(Settings::NativeAnalog::mapping[i]), default_param);
        if (player_analogs.empty()) {
            player_analogs = default_param;
        }
    }
    for (int i = 0; i < Settings::NativeMotion::NumMotions; ++i) {
        const std::string default_param;
        auto& player_motions = player.motions[i];

        player_motions = ReadStringSetting(
            std::string(player_prefix).append(Settings::NativeMotion::mapping[i]), default_param);
        if (player_motions.empty()) {
            player_motions = default_param;
        }
    }
    player.use_system_vibrator = ReadBooleanSetting(
        std::string(player_prefix).append("use_system_vibrator"), player_index == 0);
}

void AndroidConfig::ReadAndroidControlValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Controls));

    Settings::values.players.SetGlobal(!IsCustomConfig());
    for (std::size_t p = 0; p < Settings::values.players.GetValue().size(); ++p) {
        ReadAndroidPlayerValues(p);
    }
    if (IsCustomConfig()) {
        EndGroup();
        return;
    }
    // ReadDebugControlValues();
    // ReadHidbusValues();

    EndGroup();
}

void AndroidConfig::SaveAndroidValues() {
    AndroidSettings::values.pipeline_worker_count.SetValue(
        static_cast<s32>(Settings::values.pipeline_worker_threads.GetValue()));
    SaveAndroidUIValues();
    if (global) {
        SaveUIValues();
        SaveOverlayValues();
    }
    SaveDriverValues();
    SaveAndroidControlValues();

    WriteToIni();
}

void AndroidConfig::SaveAndroidUIValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Android));

    WriteCategory(Settings::Category::Android);

    EndGroup();
}

void AndroidConfig::SaveUIValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Ui));

    SavePathValues();

    EndGroup();
}

void AndroidConfig::SavePathValues() {
    if (!global) {
        return;
    }
    BeginGroup(Settings::TranslateCategory(Settings::Category::Paths));

    BeginArray(std::string("gamedirs"));
    for (size_t i = 0; i < AndroidSettings::values.game_dirs.size(); ++i) {
        SetArrayIndex(i);
        const auto& game_dir = AndroidSettings::values.game_dirs[i];
        WriteStringSetting(std::string("path"), game_dir.path);
        WriteBooleanSetting(std::string("deep_scan"), game_dir.deep_scan,
                            std::make_optional(false));
    }
    EndArray();

    // Save external content directories
    BeginArray(std::string("external_content_dirs"));
    for (size_t i = 0; i < Settings::values.external_content_dirs.size(); ++i) {
        SetArrayIndex(i);
        WriteStringSetting(std::string("path"), Settings::values.external_content_dirs[i]);
    }
    EndArray();

    // Save custom NAND directory
    auto nand_path = Common::FS::GetEdenPathString(Common::FS::EdenPath::NANDDir);
    if (nand_path.empty() || IsLegacyAppPrivatePath(nand_path)) {
        nand_path = "/storage/emulated/0/STORM SWITCH/nand";
        Common::FS::SetEdenPath(Common::FS::EdenPath::NANDDir, nand_path);
    }
    WriteStringSetting(std::string("nand_directory"), nand_path,
                       std::make_optional(std::string("")));

    // Save custom SDMC directory
    auto sdmc_path = Common::FS::GetEdenPathString(Common::FS::EdenPath::SDMCDir);
    if (sdmc_path.empty() || IsLegacyAppPrivatePath(sdmc_path)) {
        sdmc_path = "/storage/emulated/0/STORM SWITCH/sdmc";
        Common::FS::SetEdenPath(Common::FS::EdenPath::SDMCDir, sdmc_path);
    }
    WriteStringSetting(std::string("sdmc_directory"), sdmc_path,
                       std::make_optional(std::string("")));

    // Save custom save directory
    auto save_path = Common::FS::GetEdenPathString(Common::FS::EdenPath::SaveDir);
    if (IsLegacyAppPrivatePath(save_path)) {
        save_path = "/storage/emulated/0/STORM SWITCH/nand";
        Common::FS::SetEdenPath(Common::FS::EdenPath::SaveDir, save_path);
    }
    const auto default_save = (std::filesystem::path(nand_path) / "user" / "save").string();
    if (save_path.empty() || save_path == default_save || save_path == nand_path) {
        WriteStringSetting(std::string("save_directory"), std::string(""),
                           std::make_optional(std::string("")));
    } else {
        WriteStringSetting(std::string("save_directory"), save_path,
                           std::make_optional(std::string("")));
    }

    EndGroup();
}

void AndroidConfig::SaveDriverValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::GpuDriver));

    WriteCategory(Settings::Category::GpuDriver);

    EndGroup();
}

void AndroidConfig::SaveOverlayValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Overlay));

    WriteCategory(Settings::Category::Overlay);

    BeginArray("control_data");
    for (size_t i = 0; i < AndroidSettings::values.overlay_control_data.size(); ++i) {
        SetArrayIndex(i);
        const auto& control_data = AndroidSettings::values.overlay_control_data[i];
        WriteStringSetting(std::string("id"), control_data.id);
        WriteBooleanSetting(std::string("enabled"), control_data.enabled);
        WriteDoubleSetting(std::string("landscape\\x_position"),
                           control_data.landscape_position.first);
        WriteDoubleSetting(std::string("landscape\\y_position"),
                           control_data.landscape_position.second);
        WriteDoubleSetting(std::string("portrait\\x_position"),
                           control_data.portrait_position.first);
        WriteDoubleSetting(std::string("portrait\\y_position"),
                           control_data.portrait_position.second);
        WriteDoubleSetting(std::string("foldable\\x_position"),
                           control_data.foldable_position.first);
        WriteDoubleSetting(std::string("foldable\\y_position"),
                           control_data.foldable_position.second);
        WriteDoubleSetting(std::string("individual_scale"), static_cast<double>(control_data.individual_scale));
        WriteDoubleSetting(std::string("individual_opacity"), static_cast<double>(control_data.individual_opacity));
    }
    EndArray();

    EndGroup();
}

void AndroidConfig::SaveAndroidPlayerValues(std::size_t player_index) {
    std::string player_prefix;
    if (type != ConfigType::InputProfile) {
        player_prefix = std::string("player_").append(ToString(player_index)).append("_");
    }

    const auto& player = Settings::values.players.GetValue()[player_index];
    if (IsCustomConfig() && player.profile_name.empty()) {
        // No custom profile selected
        return;
    }

    const std::string default_param;
    for (int i = 0; i < Settings::NativeButton::NumButtons; ++i) {
        WriteStringSetting(std::string(player_prefix).append(Settings::NativeButton::mapping[i]),
                           player.buttons[i], std::make_optional(default_param));
    }
    for (int i = 0; i < Settings::NativeAnalog::NumAnalogs; ++i) {
        WriteStringSetting(std::string(player_prefix).append(Settings::NativeAnalog::mapping[i]),
                           player.analogs[i], std::make_optional(default_param));
    }
    for (int i = 0; i < Settings::NativeMotion::NumMotions; ++i) {
        WriteStringSetting(std::string(player_prefix).append(Settings::NativeMotion::mapping[i]),
                           player.motions[i], std::make_optional(default_param));
    }
    WriteBooleanSetting(std::string(player_prefix).append("use_system_vibrator"),
                        player.use_system_vibrator, std::make_optional(player_index == 0));
}

void AndroidConfig::SaveAndroidControlValues() {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Controls));

    Settings::values.players.SetGlobal(!IsCustomConfig());
    for (std::size_t p = 0; p < Settings::values.players.GetValue().size(); ++p) {
        SaveAndroidPlayerValues(p);
    }
    if (IsCustomConfig()) {
        EndGroup();
        return;
    }
    // SaveDebugControlValues();
    // SaveHidbusValues();

    EndGroup();
}

std::vector<Settings::BasicSetting*>& AndroidConfig::FindRelevantList(Settings::Category category) {
    auto& map = Settings::values.linkage.by_category;
    if (map.contains(category)) {
        return Settings::values.linkage.by_category[category];
    }
    return AndroidSettings::values.linkage.by_category[category];
}

void AndroidConfig::ReadAndroidControlPlayerValues(std::size_t player_index) {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Controls));

    ReadPlayerValues(player_index);
    ReadAndroidPlayerValues(player_index);

    EndGroup();
}

void AndroidConfig::SaveAndroidControlPlayerValues(std::size_t player_index) {
    BeginGroup(Settings::TranslateCategory(Settings::Category::Controls));

    LOG_DEBUG(Config, "Saving players control configuration values");
    SavePlayerValues(player_index);
    SaveAndroidPlayerValues(player_index);

    EndGroup();

    WriteToIni();
}
