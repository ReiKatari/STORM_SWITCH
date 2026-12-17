// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <string>

#include <jni.h>

#include "android_config.h"
#include "android_settings.h"
#include "common/android/android_common.h"
#include "common/android/id_cache.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "common/settings.h"
#include "core/hle/service/game_fix_database.h"
#include "frontend_common/config.h"
#include "frontend_common/settings_generator.h"
#include "native.h"

std::unique_ptr<AndroidConfig> global_config;
std::unique_ptr<AndroidConfig> per_game_config;

static std::string ResolveSettingKey(std::string key) {
    if (key == "pipeline_worker_count") {
        return "pipeline_worker_threads";
    }
    if (key == "fast_cpu_time") {
        return "cpu_clock";
    }
    if (key == "fast_gpu_time") {
        return "gpu_clock";
    }
    if (key == "player_select_applet") {
        return "player_select_applet_mode";
    }
    if (key == "fe_shader_mode") {
        return "fix_bloom_effects";
    }
    return key;
}

static bool IsFrontendOnlySettingKey(const std::string& key) {
    return key == "show_quick_save_load_overlay" ||
           key == "ui_design_style" ||
           key == "performance_preset" ||
           key == "button_slide";
}

static Settings::BasicSetting* getBasicSetting(JNIEnv* env, jstring jkey) {
    auto key = ResolveSettingKey(Common::Android::GetJString(env, jkey));
    if (IsFrontendOnlySettingKey(key)) {
        return nullptr;
    }
    auto basic_setting = Settings::values.linkage.by_key[key];
    if (basic_setting != nullptr) {
        return basic_setting;
    }
    auto basic_android_setting = AndroidSettings::values.linkage.by_key[key];
    if (basic_android_setting != nullptr) {
        return basic_android_setting;
    }
    LOG_ERROR(Frontend, "[Android Native] Could not find basic setting - {}", key);
    return nullptr;
}

extern "C" {

static std::string DetectAndroidSystemLocaleTag(JNIEnv* env) {
    if (!env) {
        return {};
    }
    jclass locale_cls = env->FindClass("java/util/Locale");
    if (!locale_cls) {
        env->ExceptionClear();
        return {};
    }
    std::string result;
    jmethodID get_default = env->GetStaticMethodID(locale_cls, "getDefault", "()Ljava/util/Locale;");
    jmethodID to_tag = env->GetMethodID(locale_cls, "toLanguageTag", "()Ljava/lang/String;");
    if (get_default && to_tag) {
        jobject locale_obj = env->CallStaticObjectMethod(locale_cls, get_default);
        if (locale_obj) {
            jstring tag_jstr = static_cast<jstring>(env->CallObjectMethod(locale_obj, to_tag));
            if (tag_jstr) {
                result = Common::Android::GetJString(env, tag_jstr);
                env->DeleteLocalRef(tag_jstr);
            }
            env->DeleteLocalRef(locale_obj);
        }
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    env->DeleteLocalRef(locale_cls);
    return result;
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_initializeGlobalConfig(JNIEnv* env, jobject obj) {
    const std::string locale_tag = DetectAndroidSystemLocaleTag(env);
    if (!locale_tag.empty()) {
        Settings::ApplySystemLocaleDefaults(locale_tag);
        LOG_INFO(Config, "[Android Native] System locale {} -> default language_index={}, region_index={}",
                 locale_tag, static_cast<int>(Settings::values.language_index.GetDefault()),
                 static_cast<int>(Settings::values.region_index.GetDefault()));
    }
    global_config = std::make_unique<AndroidConfig>();
    FrontendCommon::GenerateSettings();
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_unloadGlobalConfig(JNIEnv* env, jobject obj) {
    global_config.reset();
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_reloadGlobalConfig(JNIEnv* env, jobject obj) {
    if (global_config != nullptr) {
        global_config->AndroidConfig::ReloadAllValues();
    }
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_saveGlobalConfig(JNIEnv* env, jobject obj) {
    if (global_config != nullptr) {
        global_config->AndroidConfig::SaveAllValues();
    }
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_initializePerGameConfig(JNIEnv* env, jobject obj,
                                                                        jstring jprogramId,
                                                                        jstring jfileName) {
    auto program_id = EmulationSession::GetProgramId(env, jprogramId);
    auto file_name = Common::Android::GetJString(env, jfileName);
    const auto config_file_name = program_id == 0 ? file_name : fmt::format("{:016X}", program_id);
    per_game_config =
        std::make_unique<AndroidConfig>(config_file_name, Config::ConfigType::PerGameConfig);
}

jboolean Java_org_yuzu_yuzu_1emu_utils_NativeConfig_isPerGameConfigLoaded(JNIEnv* env,
                                                                          jobject obj) {
    return per_game_config != nullptr;
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_savePerGameConfig(JNIEnv* env, jobject obj) {
    if (per_game_config != nullptr) {
        per_game_config->AndroidConfig::SaveAllValues();
    }
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_reloadPerGameConfig(JNIEnv* env, jobject obj) {
    if (per_game_config != nullptr) {
        per_game_config->AndroidConfig::ReloadAllValues();
    }
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_unloadPerGameConfig(JNIEnv* env, jobject obj) {
    per_game_config.reset();
}

static std::string ReadSettingString(Settings::BasicSetting* setting, jboolean needGlobal) {
    return static_cast<bool>(needGlobal) ? setting->ToStringGlobal() : setting->ToString();
}

static long long ParseIntegralSetting(const std::string& str, long long fallback = -1) {
    if (str.empty() || str == "none") {
        return fallback;
    }
    if (str == "true") {
        return 1;
    }
    if (str == "false") {
        return 0;
    }
    try {
        return std::stoll(str);
    } catch (const std::exception& e) {
        LOG_DEBUG(Config, "Failed to parse integer setting value '{}': {}", str, e.what());
        return fallback;
    }
}

jboolean Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getBoolean(JNIEnv* env, jobject obj,
                                                               jstring jkey, jboolean needGlobal) {
    const auto raw_key = ResolveSettingKey(Common::Android::GetJString(env, jkey));
    const bool global_val = static_cast<bool>(needGlobal);
    if (raw_key == "use_docked_mode") {
        return Settings::values.use_docked_mode.GetValue(global_val) ==
               Settings::ConsoleMode::Docked;
    }
    if (raw_key == "enable_vrr") {
        return static_cast<jboolean>(Settings::values.enable_vrr.GetValue(global_val));
    }
    if (raw_key == "enable_hdr10") {
        return static_cast<jboolean>(Settings::values.enable_hdr10.GetValue(global_val));
    }
    if (raw_key == "mic_enabled") {
        return static_cast<jboolean>(Settings::values.mic_enabled.GetValue(global_val));
    }
    auto* setting = getBasicSetting(env, jkey);
    if (setting == nullptr) {
        return false;
    }
    const auto str = ReadSettingString(setting, needGlobal);
    return str == "true" || str == "1";
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_setBoolean(JNIEnv* env, jobject obj, jstring jkey,
                                                           jboolean value) {
    const auto raw_key = ResolveSettingKey(Common::Android::GetJString(env, jkey));
    const bool is_global = (per_game_config == nullptr);
    if (raw_key == "use_docked_mode") {
        Settings::values.use_docked_mode.SetGlobal(is_global);
        Settings::values.use_docked_mode.SetValue(
            value ? Settings::ConsoleMode::Docked : Settings::ConsoleMode::Handheld);
        return;
    }
    if (raw_key == "enable_vrr") {
        Settings::values.enable_vrr.SetGlobal(is_global);
        Settings::values.enable_vrr.SetValue(static_cast<bool>(value));
        return;
    }
    if (raw_key == "enable_hdr10") {
        Settings::values.enable_hdr10.SetGlobal(is_global);
        Settings::values.enable_hdr10.SetValue(static_cast<bool>(value));
        return;
    }
    if (raw_key == "mic_enabled") {
        Settings::values.mic_enabled.SetGlobal(is_global);
        Settings::values.mic_enabled.SetValue(static_cast<bool>(value));
        return;
    }
    auto* setting = getBasicSetting(env, jkey);
    if (setting == nullptr) {
        return;
    }
    setting->SetGlobal(per_game_config == nullptr);
    setting->LoadString(static_cast<bool>(value) ? "true" : "false");
}

jbyte Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getByte(JNIEnv* env, jobject obj, jstring jkey,
                                                         jboolean needGlobal) {
    const auto raw_key = ResolveSettingKey(Common::Android::GetJString(env, jkey));
    if (raw_key == "mic_gain") {
        return static_cast<jbyte>(Settings::values.mic_gain.GetValue(static_cast<bool>(needGlobal)));
    }
    auto* setting = getBasicSetting(env, jkey);
    if (setting == nullptr) {
        return -1;
    }
    return static_cast<jbyte>(ParseIntegralSetting(ReadSettingString(setting, needGlobal), -1));
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_setByte(JNIEnv* env, jobject obj, jstring jkey,
                                                        jbyte value) {
    const auto raw_key = ResolveSettingKey(Common::Android::GetJString(env, jkey));
    if (raw_key == "mic_gain") {
        Settings::values.mic_gain.SetGlobal(per_game_config == nullptr);
        Settings::values.mic_gain.SetValue(static_cast<u8>(value));
        return;
    }
    auto* setting = getBasicSetting(env, jkey);
    if (setting == nullptr) {
        return;
    }
    setting->SetGlobal(per_game_config == nullptr);
    setting->LoadString(std::to_string(static_cast<unsigned int>(static_cast<u8>(value))));
}

jshort Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getShort(JNIEnv* env, jobject obj, jstring jkey,
                                                           jboolean needGlobal) {
    auto* setting = getBasicSetting(env, jkey);
    if (setting == nullptr) {
        return -1;
    }
    return static_cast<jshort>(ParseIntegralSetting(ReadSettingString(setting, needGlobal), -1));
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_setShort(JNIEnv* env, jobject obj, jstring jkey,
                                                         jshort value) {
    auto* setting = getBasicSetting(env, jkey);
    if (setting == nullptr) {
        return;
    }
    setting->SetGlobal(per_game_config == nullptr);
    setting->LoadString(std::to_string(static_cast<unsigned int>(static_cast<u16>(value))));
}

jint Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getInt(JNIEnv* env, jobject obj, jstring jkey,
                                                       jboolean needGlobal) {
    const auto raw_key = ResolveSettingKey(Common::Android::GetJString(env, jkey));
    const bool global_val = static_cast<bool>(needGlobal);
    if (raw_key == "console_hardware_mode") {
        return static_cast<jint>(Settings::values.console_hardware_mode.GetValue(global_val));
    }
    if (raw_key == "nx2_dlss_mode") {
        return static_cast<jint>(Settings::values.nx2_dlss_mode.GetValue(global_val));
    }
    if (raw_key == "nx2_refresh_rate") {
        return static_cast<jint>(Settings::values.nx2_refresh_rate.GetValue(global_val));
    }
    if (raw_key == "nx2_sparse_texture_mode") {
        return static_cast<jint>(Settings::values.nx2_sparse_texture_mode.GetValue(global_val));
    }
    if (raw_key == "nx2_cpu_topology") {
        return static_cast<jint>(Settings::values.nx2_cpu_topology.GetValue(global_val));
    }
    if (raw_key == "mouse_mode") {
        return static_cast<jint>(Settings::values.mouse_mode.GetValue(global_val));
    }
    auto* setting = getBasicSetting(env, jkey);
    if (setting == nullptr) {
        return -1;
    }
    return static_cast<jint>(ParseIntegralSetting(ReadSettingString(setting, needGlobal), -1));
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_setInt(JNIEnv* env, jobject obj, jstring jkey,
                                                       jint value) {
    const auto raw_key = ResolveSettingKey(Common::Android::GetJString(env, jkey));
    const bool is_global = (per_game_config == nullptr);
    if (raw_key == "console_hardware_mode") {
        Settings::values.console_hardware_mode.SetGlobal(is_global);
        Settings::values.console_hardware_mode.SetValue(static_cast<Settings::ConsoleHardwareMode>(value));
        return;
    }
    if (raw_key == "nx2_dlss_mode") {
        Settings::values.nx2_dlss_mode.SetGlobal(is_global);
        Settings::values.nx2_dlss_mode.SetValue(static_cast<Settings::Nx2DlssMode>(value));
        return;
    }
    if (raw_key == "nx2_refresh_rate") {
        Settings::values.nx2_refresh_rate.SetGlobal(is_global);
        Settings::values.nx2_refresh_rate.SetValue(static_cast<Settings::Nx2RefreshRate>(value));
        return;
    }
    if (raw_key == "nx2_sparse_texture_mode") {
        Settings::values.nx2_sparse_texture_mode.SetGlobal(is_global);
        Settings::values.nx2_sparse_texture_mode.SetValue(static_cast<Settings::Nx2SparseTextureMode>(value));
        return;
    }
    if (raw_key == "nx2_cpu_topology") {
        Settings::values.nx2_cpu_topology.SetGlobal(is_global);
        Settings::values.nx2_cpu_topology.SetValue(static_cast<Settings::Nx2CpuTopology>(value));
        return;
    }
    if (raw_key == "mouse_mode") {
        Settings::values.mouse_mode.SetGlobal(is_global);
        Settings::values.mouse_mode.SetValue(static_cast<Settings::MouseMode>(value));
        return;
    }
    auto* setting = getBasicSetting(env, jkey);
    if (setting == nullptr) {
        return;
    }
    setting->SetGlobal(per_game_config == nullptr);
    setting->LoadString(std::to_string(value));
}

jfloat Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getFloat(JNIEnv* env, jobject obj, jstring jkey,
                                                           jboolean needGlobal) {
    auto* setting = getBasicSetting(env, jkey);
    if (setting == nullptr) {
        return -1.0f;
    }
    const auto str = ReadSettingString(setting, needGlobal);
    try {
        return std::stof(str);
    } catch (const std::exception& e) {
        LOG_DEBUG(Config, "Failed to parse float setting value '{}': {}", str, e.what());
        return -1.0f;
    }
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_setFloat(JNIEnv* env, jobject obj, jstring jkey,
                                                         jfloat value) {
    auto* setting = getBasicSetting(env, jkey);
    if (setting == nullptr) {
        return;
    }
    setting->SetGlobal(per_game_config == nullptr);
    setting->LoadString(fmt::format("{:f}", static_cast<float>(value)));
}

jlong Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getLong(JNIEnv* env, jobject obj, jstring jkey,
                                                         jboolean needGlobal) {
    auto* setting = getBasicSetting(env, jkey);
    if (setting == nullptr) {
        return -1;
    }
    return static_cast<jlong>(ParseIntegralSetting(ReadSettingString(setting, needGlobal), -1));
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_setLong(JNIEnv* env, jobject obj, jstring jkey,
                                                        jlong value) {
    auto* setting = getBasicSetting(env, jkey);
    if (setting == nullptr) {
        return;
    }
    setting->SetGlobal(per_game_config == nullptr);
    setting->LoadString(std::to_string(static_cast<long long>(value)));
}

jstring Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getString(JNIEnv* env, jobject obj, jstring jkey,
                                                             jboolean needGlobal) {
    auto* setting = getBasicSetting(env, jkey);
    if (setting == nullptr) {
        return Common::Android::ToJString(env, "");
    }
    return Common::Android::ToJString(env, ReadSettingString(setting, needGlobal));
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_setString(JNIEnv* env, jobject obj, jstring jkey,
                                                          jstring value) {
    auto* setting = getBasicSetting(env, jkey);
    if (setting == nullptr) {
        return;
    }
    setting->SetGlobal(per_game_config == nullptr);
    setting->LoadString(Common::Android::GetJString(env, value));
}

jboolean Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getIsRuntimeModifiable(JNIEnv* env, jobject obj,
                                                                           jstring jkey) {
    auto* setting = getBasicSetting(env, jkey);
    if (setting != nullptr) {
        return setting->RuntimeModifiable();
    }
    return true;
}

jstring Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getPairedSettingKey(JNIEnv* env, jobject obj,
                                                                       jstring jkey) {
    auto* setting = getBasicSetting(env, jkey);
    if (setting == nullptr || setting->PairedSetting() == nullptr) {
        return Common::Android::ToJString(env, "");
    }
    return Common::Android::ToJString(env, setting->PairedSetting()->GetLabel());
}

jboolean Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getIsSwitchable(JNIEnv* env, jobject obj,
                                                                    jstring jkey) {
    auto setting = getBasicSetting(env, jkey);
    if (setting != nullptr) {
        return setting->Switchable();
    }
    return false;
}

jboolean Java_org_yuzu_yuzu_1emu_utils_NativeConfig_usingGlobal(JNIEnv* env, jobject obj,
                                                                jstring jkey) {
    auto setting = getBasicSetting(env, jkey);
    if (setting != nullptr) {
        return setting->UsingGlobal();
    }
    return true;
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_setGlobal(JNIEnv* env, jobject obj, jstring jkey,
                                                          jboolean global) {
    auto setting = getBasicSetting(env, jkey);
    if (setting != nullptr) {
        setting->SetGlobal(static_cast<bool>(global));
    }
}

jboolean Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getIsSaveable(JNIEnv* env, jobject obj,
                                                                  jstring jkey) {
    auto setting = getBasicSetting(env, jkey);
    if (setting != nullptr) {
        return setting->Save();
    }
    return false;
}

jstring Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getDefaultToString(JNIEnv* env, jobject obj,
                                                                      jstring jkey) {
    auto setting = getBasicSetting(env, jkey);
    if (setting != nullptr) {
        return Common::Android::ToJString(env, setting->DefaultToString());
    }
    return Common::Android::ToJString(env, "");
}

jobjectArray Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getGameDirs(JNIEnv* env, jobject obj) {
    jclass gameDirClass = Common::Android::GetGameDirClass();
    jmethodID gameDirConstructor = Common::Android::GetGameDirConstructor();
    jobjectArray jgameDirArray =
        env->NewObjectArray(AndroidSettings::values.game_dirs.size(), gameDirClass, nullptr);
    for (size_t i = 0; i < AndroidSettings::values.game_dirs.size(); ++i) {
        jobject jgameDir = env->NewObject(
            gameDirClass, gameDirConstructor,
            Common::Android::ToJString(env, AndroidSettings::values.game_dirs[i].path),
            static_cast<jboolean>(AndroidSettings::values.game_dirs[i].deep_scan));
        env->SetObjectArrayElement(jgameDirArray, i, jgameDir);
    }
    return jgameDirArray;
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_setGameDirs(JNIEnv* env, jobject obj,
                                                            jobjectArray gameDirs) {
    AndroidSettings::values.game_dirs.clear();
    int size = env->GetArrayLength(gameDirs);

    if (size == 0) {
        if (global_config != nullptr) {
            global_config->AndroidConfig::SaveAllValues();
        }
        return;
    }

    jobject dir = env->GetObjectArrayElement(gameDirs, 0);
    jclass gameDirClass = Common::Android::GetGameDirClass();
    jfieldID uriStringField = env->GetFieldID(gameDirClass, "uriString", "Ljava/lang/String;");
    jfieldID deepScanBooleanField = env->GetFieldID(gameDirClass, "deepScan", "Z");
    for (int i = 0; i < size; ++i) {
        dir = env->GetObjectArrayElement(gameDirs, i);
        jstring juriString = static_cast<jstring>(env->GetObjectField(dir, uriStringField));
        jboolean jdeepScanBoolean = env->GetBooleanField(dir, deepScanBooleanField);
        std::string uriString = Common::Android::GetJString(env, juriString);
        if (uriString.empty()) {
            continue;
        }
        const auto it = std::find_if(
            AndroidSettings::values.game_dirs.begin(), AndroidSettings::values.game_dirs.end(),
            [&](const AndroidSettings::GameDir& d) { return d.path == uriString; });
        if (it == AndroidSettings::values.game_dirs.end()) {
            AndroidSettings::values.game_dirs.push_back(
                AndroidSettings::GameDir{uriString, static_cast<bool>(jdeepScanBoolean)});
        }
    }
    if (global_config != nullptr) {
        global_config->AndroidConfig::SaveAllValues();
    }
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_addGameDir(JNIEnv* env, jobject obj,
                                                           jobject gameDir) {
    jclass gameDirClass = Common::Android::GetGameDirClass();
    jfieldID uriStringField = env->GetFieldID(gameDirClass, "uriString", "Ljava/lang/String;");
    jfieldID deepScanBooleanField = env->GetFieldID(gameDirClass, "deepScan", "Z");

    jstring juriString = static_cast<jstring>(env->GetObjectField(gameDir, uriStringField));
    jboolean jdeepScanBoolean = env->GetBooleanField(gameDir, deepScanBooleanField);
    std::string uriString = Common::Android::GetJString(env, juriString);

    const auto it = std::find_if(
        AndroidSettings::values.game_dirs.begin(), AndroidSettings::values.game_dirs.end(),
        [&](const AndroidSettings::GameDir& d) { return d.path == uriString; });
    if (it == AndroidSettings::values.game_dirs.end()) {
        AndroidSettings::values.game_dirs.push_back(
            AndroidSettings::GameDir{uriString, static_cast<bool>(jdeepScanBoolean)});
    }
    if (global_config != nullptr) {
        global_config->AndroidConfig::SaveAllValues();
    }
}

jobjectArray Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getDisabledAddons(JNIEnv* env, jobject obj,
                                                                          jstring jprogramId) {
    auto program_id = EmulationSession::GetProgramId(env, jprogramId);
    std::scoped_lock disabled_lock{Settings::disabled_addons_mutex};
    auto& disabledAddons = Settings::values.disabled_addons[program_id];
    jobjectArray jdisabledAddonsArray =
        env->NewObjectArray(disabledAddons.size(), Common::Android::GetStringClass(),
                            Common::Android::ToJString(env, ""));
    for (size_t i = 0; i < disabledAddons.size(); ++i) {
        env->SetObjectArrayElement(jdisabledAddonsArray, i,
                                   Common::Android::ToJString(env, disabledAddons[i]));
    }
    return jdisabledAddonsArray;
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_setDisabledAddons(JNIEnv* env, jobject obj,
                                                                  jstring jprogramId,
                                                                  jobjectArray jdisabledAddons) {
    auto program_id = EmulationSession::GetProgramId(env, jprogramId);
    std::vector<std::string> preserved_cheats;
    std::scoped_lock disabled_lock{Settings::disabled_addons_mutex};
    for (const auto& entry : Settings::values.disabled_addons[program_id]) {
        if (entry.starts_with("__ENABLED__:") || entry.starts_with("__DISABLED__:")) {
            preserved_cheats.push_back(entry);
        }
    }
    std::vector<std::string> disabled_addons;
    const int size = env->GetArrayLength(jdisabledAddons);
    for (int i = 0; i < size; ++i) {
        auto jaddon = static_cast<jstring>(env->GetObjectArrayElement(jdisabledAddons, i));
        disabled_addons.push_back(Common::Android::GetJString(env, jaddon));
    }
    disabled_addons.insert(disabled_addons.end(), preserved_cheats.begin(), preserved_cheats.end());
    Settings::values.disabled_addons[program_id] = std::move(disabled_addons);
}

jobjectArray Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getOverlayControlData(JNIEnv* env,
                                                                              jobject obj) {
    jobjectArray joverlayControlDataArray =
        env->NewObjectArray(AndroidSettings::values.overlay_control_data.size(),
                            Common::Android::GetOverlayControlDataClass(), nullptr);
    for (size_t i = 0; i < AndroidSettings::values.overlay_control_data.size(); ++i) {
        const auto& control_data = AndroidSettings::values.overlay_control_data[i];
        jobject jlandscapePosition =
            env->NewObject(Common::Android::GetPairClass(), Common::Android::GetPairConstructor(),
                           Common::Android::ToJDouble(env, control_data.landscape_position.first),
                           Common::Android::ToJDouble(env, control_data.landscape_position.second));
        jobject jportraitPosition =
            env->NewObject(Common::Android::GetPairClass(), Common::Android::GetPairConstructor(),
                           Common::Android::ToJDouble(env, control_data.portrait_position.first),
                           Common::Android::ToJDouble(env, control_data.portrait_position.second));
        jobject jfoldablePosition =
            env->NewObject(Common::Android::GetPairClass(), Common::Android::GetPairConstructor(),
                           Common::Android::ToJDouble(env, control_data.foldable_position.first),
                           Common::Android::ToJDouble(env, control_data.foldable_position.second));

        jobject jcontrolData =
            env->NewObject(Common::Android::GetOverlayControlDataClass(),
                           Common::Android::GetOverlayControlDataConstructor(),
                           Common::Android::ToJString(env, control_data.id), control_data.enabled,
                           jlandscapePosition, jportraitPosition, jfoldablePosition,
                           control_data.individual_scale, control_data.individual_opacity);

        env->SetObjectArrayElement(joverlayControlDataArray, i, jcontrolData);
    }
    return joverlayControlDataArray;
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_setOverlayControlData(
    JNIEnv* env, jobject obj, jobjectArray joverlayControlDataArray) {
    AndroidSettings::values.overlay_control_data.clear();
    int size = env->GetArrayLength(joverlayControlDataArray);

    if (size == 0) {
        return;
    }

    for (int i = 0; i < size; ++i) {
        jobject joverlayControlData = env->GetObjectArrayElement(joverlayControlDataArray, i);
        jstring jidString = static_cast<jstring>(env->GetObjectField(
            joverlayControlData, Common::Android::GetOverlayControlDataIdField()));
        bool enabled = static_cast<bool>(env->GetBooleanField(
            joverlayControlData, Common::Android::GetOverlayControlDataEnabledField()));

        jobject jlandscapePosition = env->GetObjectField(
            joverlayControlData, Common::Android::GetOverlayControlDataLandscapePositionField());
        std::pair<double, double> landscape_position = std::make_pair(
            Common::Android::GetJDouble(
                env, env->GetObjectField(jlandscapePosition, Common::Android::GetPairFirstField())),
            Common::Android::GetJDouble(
                env,
                env->GetObjectField(jlandscapePosition, Common::Android::GetPairSecondField())));

        jobject jportraitPosition = env->GetObjectField(
            joverlayControlData, Common::Android::GetOverlayControlDataPortraitPositionField());
        std::pair<double, double> portrait_position = std::make_pair(
            Common::Android::GetJDouble(
                env, env->GetObjectField(jportraitPosition, Common::Android::GetPairFirstField())),
            Common::Android::GetJDouble(
                env,
                env->GetObjectField(jportraitPosition, Common::Android::GetPairSecondField())));

        jobject jfoldablePosition = env->GetObjectField(
            joverlayControlData, Common::Android::GetOverlayControlDataFoldablePositionField());
        std::pair<double, double> foldable_position = std::make_pair(
            Common::Android::GetJDouble(
                env, env->GetObjectField(jfoldablePosition, Common::Android::GetPairFirstField())),
            Common::Android::GetJDouble(
                env,
                env->GetObjectField(jfoldablePosition, Common::Android::GetPairSecondField())));

        float individual_scale = static_cast<float>(env->GetFloatField(
            joverlayControlData, Common::Android::GetOverlayControlDataIndividualScaleField()));
        float individual_opacity = static_cast<float>(env->GetFloatField(
            joverlayControlData, Common::Android::GetOverlayControlDataIndividualOpacityField()));

        AndroidSettings::values.overlay_control_data.push_back(AndroidSettings::OverlayControlData{
            Common::Android::GetJString(env, jidString), enabled, landscape_position,
            portrait_position, foldable_position, individual_scale, individual_opacity});
    }
}

jobjectArray Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getInputSettings(JNIEnv* env, jobject obj,
                                                                         jboolean j_global) {
    Settings::values.players.SetGlobal(static_cast<bool>(j_global));
    auto& players = Settings::values.players.GetValue();
    jobjectArray j_input_settings =
        env->NewObjectArray(players.size(), Common::Android::GetPlayerInputClass(), nullptr);
    for (size_t i = 0; i < players.size(); ++i) {
        auto j_connected = static_cast<jboolean>(players[i].connected);

        jobjectArray j_buttons = env->NewObjectArray(
            players[i].buttons.size(), Common::Android::GetStringClass(), env->NewStringUTF(""));
        for (size_t j = 0; j < players[i].buttons.size(); ++j) {
            env->SetObjectArrayElement(j_buttons, j,
                                       Common::Android::ToJString(env, players[i].buttons[j]));
        }
        jobjectArray j_analogs = env->NewObjectArray(
            players[i].analogs.size(), Common::Android::GetStringClass(), env->NewStringUTF(""));
        for (size_t j = 0; j < players[i].analogs.size(); ++j) {
            env->SetObjectArrayElement(j_analogs, j,
                                       Common::Android::ToJString(env, players[i].analogs[j]));
        }
        jobjectArray j_motions = env->NewObjectArray(
            players[i].motions.size(), Common::Android::GetStringClass(), env->NewStringUTF(""));
        for (size_t j = 0; j < players[i].motions.size(); ++j) {
            env->SetObjectArrayElement(j_motions, j,
                                       Common::Android::ToJString(env, players[i].motions[j]));
        }

        auto j_vibration_enabled = static_cast<jboolean>(players[i].vibration_enabled);
        auto j_vibration_strength = static_cast<jint>(players[i].vibration_strength);

        auto j_body_color_left = static_cast<jlong>(players[i].body_color_left);
        auto j_body_color_right = static_cast<jlong>(players[i].body_color_right);
        auto j_button_color_left = static_cast<jlong>(players[i].button_color_left);
        auto j_button_color_right = static_cast<jlong>(players[i].button_color_right);

        auto j_profile_name = Common::Android::ToJString(env, players[i].profile_name);

        auto j_use_system_vibrator = players[i].use_system_vibrator;

        jobject playerInput = env->NewObject(
            Common::Android::GetPlayerInputClass(), Common::Android::GetPlayerInputConstructor(),
            j_connected, j_buttons, j_analogs, j_motions, j_vibration_enabled, j_vibration_strength,
            j_body_color_left, j_body_color_right, j_button_color_left, j_button_color_right,
            j_profile_name, j_use_system_vibrator);
        env->SetObjectArrayElement(j_input_settings, i, playerInput);
    }
    return j_input_settings;
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_setInputSettings(JNIEnv* env, jobject obj,
                                                                 jobjectArray j_value,
                                                                 jboolean j_global) {
    auto& players = Settings::values.players.GetValue(static_cast<bool>(j_global));
    int playersSize = env->GetArrayLength(j_value);
    for (int i = 0; i < playersSize; ++i) {
        jobject jplayer = env->GetObjectArrayElement(j_value, i);

        players[i].connected = static_cast<bool>(
            env->GetBooleanField(jplayer, Common::Android::GetPlayerInputConnectedField()));

        auto j_buttons_array = static_cast<jobjectArray>(
            env->GetObjectField(jplayer, Common::Android::GetPlayerInputButtonsField()));
        int buttons_size = env->GetArrayLength(j_buttons_array);
        for (int j = 0; j < buttons_size; ++j) {
            auto button = static_cast<jstring>(env->GetObjectArrayElement(j_buttons_array, j));
            players[i].buttons[j] = Common::Android::GetJString(env, button);
        }
        auto j_analogs_array = static_cast<jobjectArray>(
            env->GetObjectField(jplayer, Common::Android::GetPlayerInputAnalogsField()));
        int analogs_size = env->GetArrayLength(j_analogs_array);
        for (int j = 0; j < analogs_size; ++j) {
            auto analog = static_cast<jstring>(env->GetObjectArrayElement(j_analogs_array, j));
            players[i].analogs[j] = Common::Android::GetJString(env, analog);
        }
        auto j_motions_array = static_cast<jobjectArray>(
            env->GetObjectField(jplayer, Common::Android::GetPlayerInputMotionsField()));
        int motions_size = env->GetArrayLength(j_motions_array);
        for (int j = 0; j < motions_size; ++j) {
            auto motion = static_cast<jstring>(env->GetObjectArrayElement(j_motions_array, j));
            players[i].motions[j] = Common::Android::GetJString(env, motion);
        }

        players[i].vibration_enabled = static_cast<bool>(
            env->GetBooleanField(jplayer, Common::Android::GetPlayerInputVibrationEnabledField()));
        players[i].vibration_strength = static_cast<int>(
            env->GetIntField(jplayer, Common::Android::GetPlayerInputVibrationStrengthField()));

        players[i].body_color_left = static_cast<u32>(
            env->GetLongField(jplayer, Common::Android::GetPlayerInputBodyColorLeftField()));
        players[i].body_color_right = static_cast<u32>(
            env->GetLongField(jplayer, Common::Android::GetPlayerInputBodyColorRightField()));
        players[i].button_color_left = static_cast<u32>(
            env->GetLongField(jplayer, Common::Android::GetPlayerInputButtonColorLeftField()));
        players[i].button_color_right = static_cast<u32>(
            env->GetLongField(jplayer, Common::Android::GetPlayerInputButtonColorRightField()));

        auto profileName = static_cast<jstring>(
            env->GetObjectField(jplayer, Common::Android::GetPlayerInputProfileNameField()));
        players[i].profile_name = Common::Android::GetJString(env, profileName);

        players[i].use_system_vibrator =
            env->GetBooleanField(jplayer, Common::Android::GetPlayerInputUseSystemVibratorField());
    }
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_saveControlPlayerValues(JNIEnv* env, jobject obj) {
    Settings::values.players.SetGlobal(false);

    // Clear all controls from the config in case the user reverted back to globals
    per_game_config->ClearControlPlayerValues();
    for (size_t index = 0; index < Settings::values.players.GetValue().size(); ++index) {
        per_game_config->SaveAndroidControlPlayerValues(index);
    }
}

jstring Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getSaveDir(JNIEnv* env, jobject obj) {
    auto path = Common::FS::GetEdenPathString(Common::FS::EdenPath::SaveDir);
    if (path.empty() || path.find("dev.storm_switch/files") != std::string::npos) {
        path = "/storage/emulated/0/STORM SWITCH/nand";
        Common::FS::SetEdenPath(Common::FS::EdenPath::SaveDir, path);
    }
    return Common::Android::ToJString(env, path);
}

jstring Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getDefaultSaveDir(JNIEnv* env, jobject obj) {
    auto nand_path = Common::FS::GetEdenPathString(Common::FS::EdenPath::NANDDir);
    if (nand_path.empty() || nand_path.find("dev.storm_switch/files") != std::string::npos) {
        nand_path = "/storage/emulated/0/STORM SWITCH/nand";
        Common::FS::SetEdenPath(Common::FS::EdenPath::NANDDir, nand_path);
    }
    const auto default_save = std::filesystem::path(nand_path);
    return Common::Android::ToJString(env, default_save.string());
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_setSaveDir(JNIEnv* env, jobject obj, jstring jpath) {
    auto path = Common::Android::GetJString(env, jpath);
    if (path.find("dev.storm_switch/files") != std::string::npos) {
        path = "/storage/emulated/0/STORM SWITCH/nand";
    }
    Common::FS::SetEdenPath(Common::FS::EdenPath::SaveDir, path);
}

jstring Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getNandDir(JNIEnv* env, jobject obj) {
    auto path = Common::FS::GetEdenPathString(Common::FS::EdenPath::NANDDir);
    if (path.empty() || path.find("dev.storm_switch/files") != std::string::npos) {
        path = "/storage/emulated/0/STORM SWITCH/nand";
        Common::FS::SetEdenPath(Common::FS::EdenPath::NANDDir, path);
    }
    return Common::Android::ToJString(env, path);
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_setNandDir(JNIEnv* env, jobject obj, jstring jpath) {
    auto path = Common::Android::GetJString(env, jpath);
    if (path.empty() || path.find("dev.storm_switch/files") != std::string::npos) {
        path = "/storage/emulated/0/STORM SWITCH/nand";
    }
    Common::FS::SetEdenPath(Common::FS::EdenPath::NANDDir, path);
}

jstring Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getSdmcDir(JNIEnv* env, jobject obj) {
    auto path = Common::FS::GetEdenPathString(Common::FS::EdenPath::SDMCDir);
    if (path.empty() || path.find("dev.storm_switch/files") != std::string::npos) {
        path = "/storage/emulated/0/STORM SWITCH/sdmc";
        Common::FS::SetEdenPath(Common::FS::EdenPath::SDMCDir, path);
    }
    return Common::Android::ToJString(env, path);
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_setSdmcDir(JNIEnv* env, jobject obj, jstring jpath) {
    auto path = Common::Android::GetJString(env, jpath);
    if (path.empty() || path.find("dev.storm_switch/files") != std::string::npos) {
        path = "/storage/emulated/0/STORM SWITCH/sdmc";
    }
    Common::FS::SetEdenPath(Common::FS::EdenPath::SDMCDir, path);
}

jobjectArray Java_org_yuzu_yuzu_1emu_utils_NativeConfig_getExternalContentDirs(JNIEnv* env,
                                                                               jobject obj) {
    const auto& dirs = Settings::values.external_content_dirs;
    jobjectArray jdirsArray =
        env->NewObjectArray(dirs.size(), Common::Android::GetStringClass(),
                            Common::Android::ToJString(env, ""));
    for (size_t i = 0; i < dirs.size(); ++i) {
        env->SetObjectArrayElement(jdirsArray, i, Common::Android::ToJString(env, dirs[i]));
    }
    return jdirsArray;
}

void Java_org_yuzu_yuzu_1emu_utils_NativeConfig_setExternalContentDirs(JNIEnv* env, jobject obj,
                                                                       jobjectArray jdirs) {
    Settings::values.external_content_dirs.clear();
    const int size = env->GetArrayLength(jdirs);
    for (int i = 0; i < size; ++i) {
        auto jdir = static_cast<jstring>(env->GetObjectArrayElement(jdirs, i));
        Settings::values.external_content_dirs.push_back(Common::Android::GetJString(env, jdir));
    }
}

} // extern "C"
