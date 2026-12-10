// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <version>
#if __cpp_lib_chrono >= 201907L
#include <chrono>
#include <exception>
#include <stdexcept>
#endif
#include <atomic>
#include <compare>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <string_view>
#include <type_traits>
#include <deque>
#include <fmt/core.h>

#include "common/settings_enums.h"
#include "common/assert.h"
#include "common/fs/fs_util.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "common/settings.h"
#include "common/time_zone.h"

#if defined(__linux__ ) && defined(ARCHITECTURE_arm64)
#include <unistd.h>
#endif

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif

namespace Settings {
std::mutex disabled_addons_mutex;

std::vector<std::string> GetDisabledAddons(u64 title_id) {
    std::scoped_lock lock{disabled_addons_mutex};
    if (const auto it = values.disabled_addons.find(title_id);
        it != values.disabled_addons.end()) {
        return it->second;
    }
    return {};
}

// Clang 14 and earlier have errors when explicitly instantiating these classes
#ifndef CANNOT_EXPLICITLY_INSTANTIATE
#define SETTING(TYPE, RANGED) template class Setting<TYPE, RANGED>
#define SWITCHABLE(TYPE, RANGED) template class SwitchableSetting<TYPE, RANGED>

SETTING(AppletMode, false);
SETTING(AudioEngine, false);
SETTING(bool, false);
SETTING(int, false);
SETTING(int, true);
SETTING(std::string, false);
SETTING(u16, false);
SETTING(NetworkMode, false);
SETTING(DnsPreset, false);
SETTING(ProxyMode, false);
SETTING(WebMirrorMode, false);
SWITCHABLE(AnisotropyMode, true);
SWITCHABLE(AntiAliasing, false);
SWITCHABLE(OotAntiAliasing, false);
SWITCHABLE(FrameAheadMode, false);
SWITCHABLE(AspectRatio, true);
SWITCHABLE(AstcDecodeMode, true);
SWITCHABLE(AstcRecompression, true);
SWITCHABLE(AudioMode, true);
SWITCHABLE(CpuBackend, true);
SWITCHABLE(CpuAccuracy, true);
SWITCHABLE(CpuClock, true);
SWITCHABLE(Depth3DMode, true);
SWITCHABLE(FullscreenMode, true);
SWITCHABLE(GpuAccuracy, true);
SWITCHABLE(GpuClock, true);
SWITCHABLE(Language, true);
SWITCHABLE(MemoryLayout, true);
SWITCHABLE(NvdecEmulation, false);
SWITCHABLE(Region, true);
SWITCHABLE(RendererBackend, true);
SWITCHABLE(ScalingFilter, false);
SWITCHABLE(SpirvOptimizeMode, true);
SWITCHABLE(TimeZone, true);
SETTING(VSyncMode, true);
SWITCHABLE(bool, false);
SWITCHABLE(int, false);
SWITCHABLE(int, true);
SWITCHABLE(s64, false);
SWITCHABLE(u16, true);
SWITCHABLE(u32, false);
SWITCHABLE(u8, false);
SWITCHABLE(u8, true);

// Used in UISettings
// TODO see if we can move this to uisettings.cpp
SWITCHABLE(ConfirmStop, true);

#undef SETTING
#undef SWITCHABLE
#endif

Values values;

Language ResolveLanguageFromLocaleTag(std::string_view locale_tag) {
    std::string norm;
    norm.reserve(locale_tag.size());
    for (unsigned char ch : locale_tag) {
        if (ch == '.' || ch == '@' || ch == ';') {
            break;
        }
        if (ch == '_') {
            norm.push_back('-');
        } else if (ch >= 'A' && ch <= 'Z') {
            norm.push_back(static_cast<char>(ch - 'A' + 'a'));
        } else {
            norm.push_back(static_cast<char>(ch));
        }
    }
    const std::string_view s(norm);
    if (s.starts_with("ru") || s.starts_with("be") || s.starts_with("uk") || s.starts_with("kk")) {
        return Language::Russian;
    }
    if (s.starts_with("ja")) {
        return Language::Japanese;
    }
    if (s.starts_with("en-gb")) {
        return Language::EnglishBritish;
    }
    if (s.starts_with("en")) {
        return Language::EnglishAmerican;
    }
    if (s.starts_with("fr-ca")) {
        return Language::FrenchCanadian;
    }
    if (s.starts_with("fr")) {
        return Language::French;
    }
    if (s.starts_with("de")) {
        return Language::German;
    }
    if (s.starts_with("it")) {
        return Language::Italian;
    }
    if (s.starts_with("es-419") || s.starts_with("es-mx") || s.starts_with("es-ar") ||
        s.starts_with("es-co") || s.starts_with("es-cl") || s.starts_with("es-pe") ||
        s.starts_with("es-us")) {
        return Language::SpanishLatin;
    }
    if (s.starts_with("es")) {
        return Language::Spanish;
    }
    if (s.starts_with("zh-tw") || s.starts_with("zh-hk") || s.starts_with("zh-mo") ||
        s.find("hant") != std::string_view::npos) {
        return Language::ChineseTraditional;
    }
    if (s.starts_with("zh")) {
        return Language::ChineseSimplified;
    }
    if (s.starts_with("ko")) {
        return Language::Korean;
    }
    if (s.starts_with("nl")) {
        return Language::Dutch;
    }
    if (s.starts_with("pt-br")) {
        return Language::PortugueseBrazilian;
    }
    if (s.starts_with("pt")) {
        return Language::Portuguese;
    }
    if (s.starts_with("pl")) {
        return Language::Polish;
    }
    if (s.starts_with("th")) {
        return Language::Thai;
    }
    return Language::EnglishAmerican;
}

Region ResolveRegionFromLanguage(Language lang, std::string_view locale_tag) {
    std::string norm;
    norm.reserve(locale_tag.size());
    for (unsigned char ch : locale_tag) {
        if (ch == '.' || ch == '@' || ch == ';') {
            break;
        }
        if (ch == '_') {
            norm.push_back('-');
        } else if (ch >= 'A' && ch <= 'Z') {
            norm.push_back(static_cast<char>(ch - 'A' + 'a'));
        } else {
            norm.push_back(static_cast<char>(ch));
        }
    }
    const std::string_view s(norm);
    if (s.ends_with("-au")) {
        return Region::Australia;
    }
    if (s.ends_with("-gb")) {
        return Region::Europe;
    }
    if (s.ends_with("-jp")) {
        return Region::Japan;
    }
    if (s.ends_with("-kr")) {
        return Region::Korea;
    }
    if (s.ends_with("-tw") || s.ends_with("-hk") || s.ends_with("-mo")) {
        return Region::Taiwan;
    }
    if (s.ends_with("-cn")) {
        return Region::China;
    }

    switch (lang) {
    case Language::Japanese:
        return Region::Japan;
    case Language::Russian:
    case Language::German:
    case Language::French:
    case Language::Italian:
    case Language::Spanish:
    case Language::Dutch:
    case Language::Portuguese:
    case Language::Polish:
    case Language::EnglishBritish:
        return Region::Europe;
    case Language::Chinese:
    case Language::ChineseSimplified:
        return Region::China;
    case Language::Korean:
        return Region::Korea;
    case Language::Taiwanese:
    case Language::ChineseTraditional:
        return Region::Taiwan;
    default:
        return Region::Usa;
    }
}

Language GetDefaultSystemLanguage() {
#ifdef _WIN32
    LANGID lang_id = GetUserDefaultUILanguage();
    WORD primary_lang = PRIMARYLANGID(lang_id);
    switch (primary_lang) {
    case LANG_JAPANESE:
        return Language::Japanese;
    case LANG_ENGLISH:
        if (SUBLANGID(lang_id) == SUBLANG_ENGLISH_UK) {
            return Language::EnglishBritish;
        }
        return Language::EnglishAmerican;
    case LANG_FRENCH:
        if (SUBLANGID(lang_id) == SUBLANG_FRENCH_CANADIAN) {
            return Language::FrenchCanadian;
        }
        return Language::French;
    case LANG_GERMAN:
        return Language::German;
    case LANG_ITALIAN:
        return Language::Italian;
    case LANG_SPANISH:
        if (SUBLANGID(lang_id) != SUBLANG_SPANISH_MODERN && SUBLANGID(lang_id) != SUBLANG_SPANISH) {
            return Language::SpanishLatin;
        }
        return Language::Spanish;
    case LANG_CHINESE:
        if (SUBLANGID(lang_id) == SUBLANG_CHINESE_TRADITIONAL || SUBLANGID(lang_id) == SUBLANG_CHINESE_HONGKONG) {
            return Language::ChineseTraditional;
        }
        return Language::ChineseSimplified;
    case LANG_KOREAN:
        return Language::Korean;
    case LANG_DUTCH:
        return Language::Dutch;
    case LANG_PORTUGUESE:
        if (SUBLANGID(lang_id) == SUBLANG_PORTUGUESE_BRAZILIAN) {
            return Language::PortugueseBrazilian;
        }
        return Language::Portuguese;
    case LANG_RUSSIAN:
    case LANG_BELARUSIAN:
    case LANG_UKRAINIAN:
    case LANG_KAZAK:
        return Language::Russian;
    case LANG_POLISH:
        return Language::Polish;
    case LANG_THAI:
        return Language::Thai;
    default:
        return Language::EnglishAmerican;
    }
#else
    const char* lang_env = std::getenv("LC_ALL");
    if (!lang_env || !*lang_env) {
        lang_env = std::getenv("LC_MESSAGES");
    }
    if (!lang_env || !*lang_env) {
        lang_env = std::getenv("LANGUAGE");
    }
    if (!lang_env || !*lang_env) {
        lang_env = std::getenv("LANG");
    }
#ifdef __ANDROID__
    char prop_buf[PROP_VALUE_MAX] = {};
    if (!lang_env || !*lang_env) {
        if (__system_property_get("persist.sys.locale", prop_buf) > 0 ||
            __system_property_get("ro.product.locale", prop_buf) > 0 ||
            __system_property_get("persist.sys.language", prop_buf) > 0) {
            lang_env = prop_buf;
        }
    }
#endif
    if (lang_env && *lang_env) {
        return ResolveLanguageFromLocaleTag(lang_env);
    }
    return Language::EnglishAmerican;
#endif
}

Region GetDefaultSystemRegion() {
#ifdef _WIN32
    const LANGID lang_id = GetUserDefaultUILanguage();
    if (PRIMARYLANGID(lang_id) == LANG_ENGLISH && SUBLANGID(lang_id) == SUBLANG_ENGLISH_AUS) {
        return Region::Australia;
    }
#endif
    return ResolveRegionFromLanguage(GetDefaultSystemLanguage());
}

void ApplySystemLocaleDefaults(std::string_view locale_tag) {
    if (locale_tag.empty()) {
        return;
    }
    const Language lang = ResolveLanguageFromLocaleTag(locale_tag);
    const Region reg = ResolveRegionFromLanguage(lang, locale_tag);
    values.language_index.SetDefaultValue(lang);
    values.region_index.SetDefaultValue(reg);
}

std::string GetTimeZoneString(TimeZone time_zone) {
    const auto time_zone_index = static_cast<std::size_t>(time_zone);
    ASSERT(time_zone_index < Common::TimeZone::GetTimeZoneStrings().size());

    std::string location_name;
    if (time_zone_index == 0) { // Auto
#if __cpp_lib_chrono >= 201907L && !defined(MINGW)
        // Disabled for MinGW -- tzdb always returns Etc/UTC
        try {
            const struct std::chrono::tzdb& time_zone_data = std::chrono::get_tzdb();
            const std::chrono::time_zone* current_zone = time_zone_data.current_zone();
            std::string_view current_zone_name = current_zone->name();
            location_name = current_zone_name;
        } catch (std::runtime_error& runtime_error) {
            // VCRUNTIME will throw a runtime_error if the operating system's selected time zone
            // cannot be found
            location_name = Common::TimeZone::FindSystemTimeZone();
            LOG_WARNING(Common,
                        "Error occurred when trying to determine system time zone:\n{}\nFalling "
                        "back to hour offset \"{}\"",
                        runtime_error.what(), location_name);
        }
#else
        location_name = Common::TimeZone::FindSystemTimeZone();
#endif
    } else {
        location_name = Common::TimeZone::GetTimeZoneStrings()[time_zone_index];
    }
    return location_name;
}

void LogSettings() {
    std::deque<std::string> settings_list;
    for (auto& [category, settings] : values.linkage.by_category) {
        for (const auto& setting : settings) {
            // Hide the token secret, for security reasons.
            if (setting->Id() != values.eden_token.Id()) {
                auto const is_default = setting->ToString() == setting->DefaultToString();
                auto const name = fmt::format(
                    "{:c}{:c} {}.{}",
                    is_default ? '-' : 'M',
                    setting->UsingGlobal() ? '-' : 'C', TranslateCategory(category),
                    setting->GetLabel());
                if (is_default)
                    settings_list.push_back(fmt::format("{}: {}\n", name, setting->Canonicalize()));
                else
                    settings_list.push_front(fmt::format("{}: {}\n", name, setting->Canonicalize()));
            }
        }
    }
    LOG_INFO(Config, "STORM SWITCH Configuration:");
    for (auto const& e : settings_list)
        LOG_INFO(Config, "{}", e);
#define LOG_PATH(NAME) \
    LOG_INFO(Config, #NAME ": {}", Common::FS::PathToUTF8String(Common::FS::GetEdenPath(Common::FS::EdenPath::NAME)))
    LOG_PATH(CacheDir);
    LOG_PATH(ConfigDir);
    LOG_PATH(LoadDir);
    LOG_PATH(NANDDir);
    LOG_PATH(SaveDir);
    LOG_PATH(SDMCDir);
#undef LOG_PATH
}

bool getDebugKnobAt(u8 i) {
    return (values.debug_knobs.GetValue() & (1 << (i & 0xF))) != 0;
}

void UpdateGPUAccuracy() {
    values.current_gpu_accuracy = values.gpu_accuracy.GetValue();
}

bool IsGPULevelLow() {
    return values.current_gpu_accuracy == GpuAccuracy::Low;
}

bool IsGPULevelNormal() {
    return values.current_gpu_accuracy == GpuAccuracy::Normal;
}

bool IsGPULevelHigh() {
    return values.current_gpu_accuracy == GpuAccuracy::High ||
           values.current_gpu_accuracy == GpuAccuracy::Extreme;
}

bool IsGPULevelExtreme() {
    return values.current_gpu_accuracy == GpuAccuracy::Extreme;
}

bool IsDMALevelDefault() {
    return values.dma_accuracy.GetValue() == DmaAccuracy::Default;
}

bool IsDMALevelNormal() {
    return values.dma_accuracy.GetValue() == DmaAccuracy::Normal;
}

bool IsDMALevelSafe() {
    return values.dma_accuracy.GetValue() == DmaAccuracy::Safe;
}

bool IsGPUFenceBehaviorDefault() {
    return values.gpu_fence_behavior.GetValue() == GpuFenceBehavior::Default;
}

bool IsGPUFenceBehaviorBalanced() {
    return values.gpu_fence_behavior.GetValue() == GpuFenceBehavior::Balanced;
}

bool IsGPUFenceBehaviorAccurate() {
    return values.gpu_fence_behavior.GetValue() == GpuFenceBehavior::Accurate;
}

bool IsGPUFenceBehaviorStrict() {
    return values.gpu_fence_behavior.GetValue() == GpuFenceBehavior::Strict;
}

bool IsFastmemEnabled() {
    if (values.cpu_accuracy.GetValue() == Settings::CpuAccuracy::Debugging)
        return bool(values.cpuopt_fastmem);
    else if (values.cpu_accuracy.GetValue() == CpuAccuracy::Unsafe)
        return bool(values.cpuopt_unsafe_host_mmu);
#if defined(__linux__) && defined(ARCHITECTURE_arm64)
    // Only 4kb systems support host MMU right now
    // TODO: Support this
    return getpagesize() == 4096;
#elif !defined(__APPLE__) && !defined(__ANDROID__) && !defined(_WIN32) && !defined(__linux__) && !defined(__FreeBSD__)
    return false;
#else
    return true;
#endif
}

static bool is_nce_enabled = false;

void SetNceEnabled(bool is_39bit) {
#ifdef HAS_NCE
    const bool is_nce_selected = values.cpu_backend.GetValue() == CpuBackend::Nce;
    if (is_nce_selected && !IsFastmemEnabled()) {
        LOG_WARNING(Common, "Fastmem is required to natively execute code in a performant manner, "
                            "falling back to Dynarmic");
    }
    if (is_nce_selected && !is_39bit) {
        LOG_WARNING(
            Common,
            "Program does not utilize 39-bit address space, unable to natively execute code");
    }
    is_nce_enabled = IsFastmemEnabled() && is_nce_selected && is_39bit;
#else
    is_nce_enabled = false;
#endif
}

bool IsNceEnabled() {
#ifdef HAS_NCE
    return is_nce_enabled;
#else
    return false;
#endif
}

static std::atomic<u64> current_program_id{0};

void SetCurrentProgramID(u64 program_id) {
    current_program_id.store(program_id, std::memory_order_relaxed);
    values.current_program_id.SetValue(program_id);
}

u64 GetCurrentProgramID() {
    return current_program_id.load(std::memory_order_relaxed);
}

bool IsDockedMode() {
    return values.use_docked_mode.GetValue() == Settings::ConsoleMode::Docked;
}

float Volume() {
    if (values.audio_muted) {
        return 0.0f;
    }
    return values.volume.GetValue() / static_cast<f32>(values.volume.GetDefault());
}

const char* TranslateCategory(Category category) {
    switch (category) {
    case Category::Android:
        return "Android";
    case Category::Audio:
        return "Audio";
    case Category::Core:
        return "Core";
    case Category::Cpu:
    case Category::CpuDebug:
    case Category::CpuUnsafe:
        return "Cpu";
    case Category::Overlay:
        return "Overlay";
    case Category::Renderer:
    case Category::RendererAdvanced:
    case Category::RendererHacks:
    case Category::RendererDebug:
    case Category::RendererExtensions:
        return "Renderer";
    case Category::System:
    case Category::SystemAudio:
        return "System";
    case Category::DataStorage:
        return "Data Storage";
    case Category::Debugging:
    case Category::DebuggingGraphics:
        return "Debugging";
    case Category::GpuDriver:
        return "GpuDriver";
    case Category::LibraryApplet:
        return "LibraryApplet";
    case Category::Miscellaneous:
        return "Miscellaneous";
    case Category::Network:
        return "Network";
    case Category::WebService:
        return "WebService";
    case Category::AddOns:
        return "DisabledAddOns";
    case Category::Controls:
        return "Controls";
    case Category::Ui:
    case Category::UiGeneral:
        return "UI";
    case Category::UiAudio:
        return "UiAudio";
    case Category::UiLayout:
        return "UILayout";
    case Category::UiGameList:
        return "UIGameList";
    case Category::Screenshots:
        return "Screenshots";
    case Category::Shortcuts:
        return "Shortcuts";
    case Category::Multiplayer:
        return "Multiplayer";
    case Category::Services:
        return "Services";
    case Category::Paths:
        return "Paths";
    case Category::MaxEnum:
        break;
    }
    return "Miscellaneous";
}

void TranslateResolutionInfo(ResolutionSetup setup, ResolutionScalingInfo& info) {
    info.downscale = false;
    switch (setup) {
    case ResolutionSetup::Res1_4X:
        info.up_scale = 1;
        info.down_shift = 2;
        info.downscale = true;
        break;
    case ResolutionSetup::Res1_2X:
        info.up_scale = 1;
        info.down_shift = 1;
        info.downscale = true;
        break;
    case ResolutionSetup::Res3_4X:
        info.up_scale = 3;
        info.down_shift = 2;
        info.downscale = true;
        break;
    case ResolutionSetup::Res1X:
        info.up_scale = 1;
        info.down_shift = 0;
        break;
    case ResolutionSetup::Res3_2X:
        info.up_scale = 3;
        info.down_shift = 1;
        break;
    case ResolutionSetup::Res5_4X:
        info.up_scale = 5;
        info.down_shift = 2;
        break;
    case ResolutionSetup::Res2X:
        info.up_scale = 2;
        info.down_shift = 0;
        break;
    case ResolutionSetup::Res3X:
        info.up_scale = 3;
        info.down_shift = 0;
        break;
    case ResolutionSetup::Res4X:
        info.up_scale = 4;
        info.down_shift = 0;
        break;
    case ResolutionSetup::Res5X:
        info.up_scale = 5;
        info.down_shift = 0;
        break;
    case ResolutionSetup::Res6X:
        info.up_scale = 6;
        info.down_shift = 0;
        break;
    case ResolutionSetup::Res7X:
        info.up_scale = 7;
        info.down_shift = 0;
        break;
    case ResolutionSetup::Res8X:
        info.up_scale = 8;
        info.down_shift = 0;
        break;
    default:
        info.up_scale = 1;
        info.down_shift = 0;
        break;
    }
    info.up_factor = static_cast<f32>(info.up_scale) / (1U << info.down_shift);
    info.down_factor = static_cast<f32>(1U << info.down_shift) / info.up_scale;
    info.active = info.up_scale != 1 || info.down_shift != 0;
}

namespace {

std::atomic<bool> s_resolution_update_pending{false};

} // namespace

void UpdateRescalingInfo() {
    const auto setup = values.resolution_setup.GetValue();
    auto& info = values.resolution_info;
    TranslateResolutionInfo(setup, info);
}

void RequestResolutionUpdate() noexcept {
    s_resolution_update_pending.store(true, std::memory_order_release);
}

bool ConsumeResolutionUpdate() noexcept {
    return s_resolution_update_pending.exchange(false, std::memory_order_acq_rel);
}

u32 FrameGenMultiplier() {
    return std::clamp(values.frame_gen_multiplier.GetValue(), MIN_FRAME_GEN_MULTIPLIER,
                      MAX_FRAME_GEN_MULTIPLIER);
}

size_t FrameGenGenerations() {
    if (!values.frame_gen.GetValue()) {
        return 0;
    }
    return FrameGenMultiplier() - 1;
}

size_t FrameGenMaxGenerations() {
    if (!values.frame_gen.GetValue()) {
        return 0;
    }
    if (values.frame_gen_target_rate.GetValue() != 0) {
        return MAX_FRAME_GEN_MULTIPLIER - 1;
    }
    return FrameGenMultiplier() - 1;
}

void RestoreGlobalState(bool is_powered_on) {
    // If a game is running, DO NOT restore the global settings state
    if (is_powered_on) {
        return;
    }

    for (const auto& reset : values.linkage.restore_functions) {
        reset();
    }

    // Reset per-game flags
    values.use_squashed_iterated_blend = false;
}

static bool configuring_global = true;

bool IsConfiguringGlobal() {
    return configuring_global;
}

void SetConfiguringGlobal(bool is_global) {
    configuring_global = is_global;
}

u16 SpeedLimit() {
    switch (SpeedMode(values.current_speed_mode)) {
    case SpeedMode::Standard:
        return values.speed_limit.GetValue();
    case SpeedMode::Turbo:
        return values.turbo_speed_limit.GetValue();
    case SpeedMode::Slow:
        return values.slow_speed_limit.GetValue();
    default:
        return 100;
    }

    return 100;
}

void SetSpeedMode(const SpeedMode& mode) {
    values.current_speed_mode.SetValue(mode);

    switch (mode) {
    case SpeedMode::Turbo:
    case SpeedMode::Slow:
        values.use_speed_limit.SetValue(true);
        break;
    case SpeedMode::Standard:
    default:
        break;
    }
}

void ToggleStandardMode() {
    values.use_speed_limit.SetValue(!values.use_speed_limit.GetValue());
    SetSpeedMode(SpeedMode::Standard);
}

void ToggleTurboMode() {
    if (values.current_speed_mode.GetValue() != SpeedMode::Turbo)
        SetSpeedMode(SpeedMode::Turbo);
    else
        SetSpeedMode(SpeedMode::Standard);
}

void ToggleSlowMode() {
    if (values.current_speed_mode.GetValue() != SpeedMode::Slow)
        SetSpeedMode(SpeedMode::Slow);
    else
        SetSpeedMode(SpeedMode::Standard);
}

bool IsOpenGL() {
    const auto backend = Settings::values.renderer_backend.GetValue();
    switch (backend) {
    case RendererBackend::OpenGL_GLSL:
    case RendererBackend::OpenGL_GLASM:
    case RendererBackend::OpenGL_SPIRV:
        return true;
    default:
        return false;
    }
}


static bool current_program_is_switch2 = false;

void SetCurrentProgramIsSwitch2(bool is_switch2) {
    current_program_is_switch2 = is_switch2;
}

bool CurrentProgramIsSwitch2() {
    return current_program_is_switch2;
}

static std::optional<AstcRecompression> astc_recompression_override;

AstcRecompression GetAstcRecompression() {
    return astc_recompression_override.value_or(values.astc_recompression.GetValue());
}

void SetAstcRecompressionOverride(std::optional<AstcRecompression> recompression) {
    astc_recompression_override = recompression;
}

} // namespace Settings
