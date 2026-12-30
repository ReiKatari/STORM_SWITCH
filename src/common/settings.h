// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <map>
#include <mutex>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common/common_types.h"
#include "common/nx2_title_id.h"
#include "common/compat_registry.h"
#include "common/settings_common.h"
#include "common/settings_enums.h"
#include "common/settings_input.h"
#include "common/settings_setting.h"

namespace Settings {

const char* TranslateCategory(Settings::Category category);

struct ResolutionScalingInfo {
    u32 up_scale{1};
    u32 down_shift{0};
    f32 up_factor{1.0f};
    f32 down_factor{1.0f};
    bool active{};
    bool downscale{};

    s32 ScaleUp(s32 value) const {
        if (value == 0) {
            return 0;
        }
        return (std::max)((value * static_cast<s32>(up_scale)) >> static_cast<s32>(down_shift), 1);
    }

    u32 ScaleUp(u32 value) const {
        if (value == 0U) {
            return 0U;
        }
        return (std::max)((value * up_scale) >> down_shift, 1U);
    }
};

#if defined(_MSC_VER) && !defined(CANNOT_EXPLICITLY_INSTANTIATE)
#define CANNOT_EXPLICITLY_INSTANTIATE 1
#endif

#ifndef CANNOT_EXPLICITLY_INSTANTIATE
// Instantiate the classes elsewhere (settings.cpp) to reduce compiler/linker work
// TODO(crueter): Move new enums here
#define SETTING(TYPE, RANGED) extern template class Setting<TYPE, RANGED>
#define SWITCHABLE(TYPE, RANGED) extern template class SwitchableSetting<TYPE, RANGED>

SETTING(AudioEngine, false);
SETTING(bool, false);
SETTING(int, false);
SETTING(s32, false);
SETTING(std::string, false);
SETTING(std::string, false);
SETTING(u16, false);
SWITCHABLE(AnisotropyMode, true);
SWITCHABLE(AntiAliasing, false);
SWITCHABLE(AspectRatio, true);
SWITCHABLE(AstcDecodeMode, true);
SWITCHABLE(AstcRecompression, true);
SWITCHABLE(AudioMode, true);
SWITCHABLE(CpuBackend, true);
SWITCHABLE(CpuAccuracy, true);
SWITCHABLE(Depth3DMode, true);
SWITCHABLE(Depth3DMode, true);
SWITCHABLE(CpuClock, true);
SWITCHABLE(FullscreenMode, true);
SWITCHABLE(GpuAccuracy, true);
SWITCHABLE(GpuClock, true);
SWITCHABLE(Language, true);
SWITCHABLE(MemoryLayout, true);
SWITCHABLE(MouseMode, false);
SWITCHABLE(NvdecEmulation, false);
SWITCHABLE(Region, true);
SWITCHABLE(RendererBackend, true);
SWITCHABLE(ScalingFilter, false);
SWITCHABLE(FrameAheadMode, false);
SWITCHABLE(Nx2SparseTextureMode, false);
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
// TODO see if we can move this to uisettings.h
SWITCHABLE(ConfirmStop, true);

#undef SETTING
#undef SWITCHABLE
#endif

/**
 * The InputSetting class allows for getting a reference to either the global or custom members.
 * This is required as we cannot easily modify the values of user-defined types within containers
 * using the SetValue() member function found in the Setting class. The primary purpose of this
 * class is to store an array of 10 PlayerInput structs for both the global and custom setting and
 * allows for easily accessing and modifying both settings.
 */
template <typename Type>
class InputSetting final {
public:
    InputSetting() = default;
    explicit InputSetting(Type val) : Setting<Type>(val) {}
    ~InputSetting() = default;
    void SetGlobal(bool to_global) {
        use_global = to_global;
    }
    [[nodiscard]] bool UsingGlobal() const {
        return use_global;
    }
    [[nodiscard]] Type& GetValue(bool need_global = false) {
        if (use_global || need_global) {
            return global;
        }
        return custom;
    }

private:
    bool use_global{true}; ///< The setting's global state
    Type global{};         ///< The setting
    Type custom{};         ///< The custom setting value
};

struct TouchFromButtonMap {
    std::string name;
    std::vector<std::string> buttons;
};

Language ResolveLanguageFromLocaleTag(std::string_view locale_tag);
Region ResolveRegionFromLanguage(Language lang, std::string_view locale_tag = {});
Language GetDefaultSystemLanguage();
Region GetDefaultSystemRegion();
void ApplySystemLocaleDefaults(std::string_view locale_tag);

struct Values {
    Linkage linkage{};

    // Applet
    SwitchableSetting<AppletMode> cabinet_applet_mode{linkage, AppletMode::HLE, "cabinet_applet_mode",
                                            Category::LibraryApplet, Specialization::Default, true, true};
    SwitchableSetting<AppletMode> controller_applet_mode{linkage, AppletMode::HLE, "controller_applet_mode",
                                               Category::LibraryApplet, Specialization::Default, true, true};
    Setting<AppletMode> data_erase_applet_mode{linkage, AppletMode::HLE, "data_erase_applet_mode",
                                               Category::LibraryApplet, Specialization::Default, true, true};
    SwitchableSetting<AppletMode> error_applet_mode{linkage, AppletMode::HLE, "error_applet_mode",
                                          Category::LibraryApplet, Specialization::Default, true, true};
    Setting<AppletMode> net_connect_applet_mode{linkage, AppletMode::HLE, "net_connect_applet_mode",
                                                Category::LibraryApplet, Specialization::Default, true, true};
    SwitchableSetting<AppletMode> player_select_applet_mode{
                                                  linkage, AppletMode::HLE, "player_select_applet_mode", Category::LibraryApplet, Specialization::Default, true, true};
    SwitchableSetting<AppletMode> swkbd_applet_mode{linkage, AppletMode::HLE, "swkbd_applet_mode",
                                          Category::LibraryApplet, Specialization::Default, true, true};
    SwitchableSetting<AppletMode> mii_edit_applet_mode{linkage, AppletMode::HLE, "mii_edit_applet_mode",
                                             Category::LibraryApplet, Specialization::Default, true, true};
    SwitchableSetting<AppletMode> web_applet_mode{linkage, AppletMode::HLE, "web_applet_mode",
                                        Category::LibraryApplet, Specialization::Default, true, true};
    Setting<AppletMode> shop_applet_mode{linkage, AppletMode::HLE, "shop_applet_mode",
                                         Category::LibraryApplet, Specialization::Default, true, true};
    SwitchableSetting<AppletMode> photo_viewer_applet_mode{
                                                  linkage, AppletMode::HLE, "photo_viewer_applet_mode", Category::LibraryApplet, Specialization::Default, true, true};
    SwitchableSetting<AppletMode> offline_web_applet_mode{linkage, AppletMode::HLE, "offline_web_applet_mode",
                                                Category::LibraryApplet, Specialization::Default, true, true};
    Setting<AppletMode> login_share_applet_mode{linkage, AppletMode::HLE, "login_share_applet_mode",
                                                Category::LibraryApplet, Specialization::Default, true, true};
    Setting<AppletMode> wifi_web_auth_applet_mode{
                                                  linkage, AppletMode::HLE, "wifi_web_auth_applet_mode", Category::LibraryApplet, Specialization::Default, true, true};
    Setting<AppletMode> my_page_applet_mode{linkage, AppletMode::HLE, "my_page_applet_mode",
                                            Category::LibraryApplet, Specialization::Default, true, true};
    SwitchableSetting<bool> enable_overlay{linkage, false, "enable_overlay", Category::LibraryApplet, Specialization::Default, true, true};

    // Audio
    SwitchableSetting<AudioEngine> sink_id{linkage, AudioEngine::Auto, "output_engine",
                                           Category::Audio, Specialization::RuntimeList, true, true};
    SwitchableSetting<std::string> audio_output_device_id{
                                                          linkage, "auto", "output_device", Category::Audio, Specialization::RuntimeList, true, true};
    SwitchableSetting<std::string> audio_input_device_id{
                                                         linkage, "auto", "input_device", Category::Audio, Specialization::RuntimeList, true, true};
    SwitchableSetting<AudioMode, true> sound_index{
                                                   linkage,       AudioMode::Stereo,
                                                   "sound_index", Category::SystemAudio, Specialization::Default, true,
                                                   true};
    SwitchableSetting<u8, true> volume{linkage,
                                       100,
                                       0,
                                       200,
                                       "volume",
                                       Category::Audio,
                                       Specialization::Scalar | Specialization::Percentage,
                                       true,
                                       true};
    Setting<bool, false> audio_muted{
                                     linkage, false, "audio_muted", Category::Audio, Specialization::Default, true, true};
    Setting<bool> dump_audio_commands{
        linkage, false, "dump_audio_commands", Category::Audio, Specialization::Default, true, true};
    SwitchableSetting<bool> mic_enabled{
        linkage, true, "mic_enabled", Category::Audio, Specialization::Default, true, true};
    SwitchableSetting<u8, true> mic_gain{
        linkage, 100, 0, 200, "mic_gain", Category::Audio,
        Specialization::Scalar | Specialization::Percentage, true, true};
    Setting<bool> mic_push_to_talk{
        linkage, false, "mic_push_to_talk", Category::Audio, Specialization::Default, true, true};

    // Core
    SwitchableSetting<bool> use_multi_core{linkage, true, "use_multi_core", Category::Core, Specialization::Default, true, true};
    SwitchableSetting<MemoryLayout, true> memory_layout_mode{linkage,
                                                             MemoryLayout::Memory_4Gb,
                                                             "memory_layout_mode",
                                                             Category::Core,
                                                             Specialization::Default,
                                                             true,
                                                             true};
    SwitchableSetting<bool> use_speed_limit{
                                            linkage, true, "use_speed_limit", Category::Core, Specialization::Paired, true, true};

    SwitchableSetting<u16, true> speed_limit{linkage,
                                             100,
                                             0,
                                             9999,
                                             "speed_limit",
                                             Category::Core,
                                             Specialization::Countable | Specialization::Percentage,
                                             true,
                                             true,
                                             &use_speed_limit};

    SwitchableSetting<u16, true> slow_speed_limit{linkage,
                                             50,
                                             0,
                                             9999,
                                             "slow_speed_limit",
                                             Category::Core,
                                             Specialization::Countable | Specialization::Percentage,
                                             true,
                                             true};

    SwitchableSetting<u16, true> turbo_speed_limit{linkage,
                                             200,
                                             0,
                                             9999,
                                             "turbo_speed_limit",
                                             Category::Core,
                                             Specialization::Countable | Specialization::Percentage,
                                             true,
                                             true};

    // The currently used speed mode.
    Setting<SpeedMode> current_speed_mode{linkage, SpeedMode::Standard, "current_speed_mode", Category::Core, Specialization::Default, false, true};

    SwitchableSetting<bool> sync_core_speed{linkage, false, "sync_core_speed", Category::Core,
                                            Specialization::Default, true, true};

    SwitchableSetting<bool> enable_cheats_by_default{linkage, true, "enable_cheats_by_default", Category::Core, Specialization::Default, true, true};

    // Cpu
    SwitchableSetting<CpuBackend, true> cpu_backend{linkage,
#ifdef HAS_NCE
                                                    CpuBackend::Nce,
#else
                                                    CpuBackend::Dynarmic,
#endif
                                                    CpuBackend::Dynarmic,
#ifdef HAS_NCE
                                                    CpuBackend::Nce,
#else
                                                    CpuBackend::Dynarmic,
#endif
                                                    "cpu_backend",
                                                    Category::Cpu,
                                                    Specialization::Default,
                                                    true,
                                                    true};
    SwitchableSetting<CpuAccuracy, true> cpu_accuracy{linkage,
                                                      CpuAccuracy::Auto,
                                                      "cpu_accuracy",
                                                      Category::Cpu,
                                                      Specialization::Default,
                                                      true,
                                                      true};
    SwitchableSetting<CpuClock, true> cpu_clock{linkage,
                                                CpuClock::Normal,
                                                "cpu_clock",
                                                Category::Cpu,
                                                Specialization::Default,
                                                true,
                                                true};
    // Issue #119: Custom CPU clock frequency in MHz (active when cpu_clock == Custom)
    SwitchableSetting<u16, true> custom_cpu_clock_mhz{linkage,
                                                      1785,
                                                      510,
                                                      2600,
                                                      "custom_cpu_clock_mhz",
                                                      Category::Cpu,
                                                      Specialization::Scalar,
                                                      true,
                                                      true};
    SwitchableSetting<Nx2CpuTopology> nx2_cpu_topology{linkage,
                                                       Nx2CpuTopology::Auto,
                                                       "nx2_cpu_topology",
                                                       Category::Cpu,
                                                       Specialization::Default,
                                                       true,
                                                       true};

    SwitchableSetting<bool> use_custom_cpu_ticks{linkage,
                                                 false,
                                                 "use_custom_cpu_ticks",
                                                 Category::Cpu,
                                                 Specialization::Paired,
                                                 true,
                                                 true};

    SwitchableSetting<u32, true> cpu_ticks{linkage,
                                           16000,
                                           77,
                                           65535,
                                           "cpu_ticks",
                                           Category::Cpu,
                                           Specialization::Countable,
                                           true,
                                           true,
                                           &use_custom_cpu_ticks};

    Setting<bool> cpuopt_page_tables{linkage, true, "cpuopt_page_tables", Category::CpuDebug};
    Setting<bool> cpuopt_block_linking{linkage, true, "cpuopt_block_linking", Category::CpuDebug};
    Setting<bool> cpuopt_return_stack_buffer{linkage, true, "cpuopt_return_stack_buffer",
                                             Category::CpuDebug};
    Setting<bool> cpuopt_fast_dispatcher{linkage, true, "cpuopt_fast_dispatcher",
                                         Category::CpuDebug};
    Setting<bool> cpuopt_context_elimination{linkage, true, "cpuopt_context_elimination",
                                             Category::CpuDebug};
    Setting<bool> cpuopt_const_prop{linkage, true, "cpuopt_const_prop", Category::CpuDebug};
    Setting<bool> cpuopt_misc_ir{linkage, true, "cpuopt_misc_ir", Category::CpuDebug};
    Setting<bool> cpuopt_reduce_misalign_checks{linkage, true, "cpuopt_reduce_misalign_checks",
                                                Category::CpuDebug};
    SwitchableSetting<bool> cpuopt_fastmem{linkage, true, "cpuopt_fastmem", Category::CpuDebug};
    SwitchableSetting<bool> cpuopt_fastmem_exclusives{linkage, true, "cpuopt_fastmem_exclusives",
                                                      Category::CpuDebug};
    SwitchableSetting<bool> cpuopt_recompile_exclusives{linkage, true, "cpuopt_recompile_exclusives",
                                                        Category::CpuDebug};
    SwitchableSetting<bool> cpuopt_ignore_memory_aborts{linkage, true, "cpuopt_ignore_memory_aborts",
                                                        Category::CpuDebug};

    SwitchableSetting<bool> cpuopt_unsafe_host_mmu{linkage,
#if !defined(__APPLE__) && !defined(__linux__) && !defined(__ANDROID__) && !defined(_WIN32)
                                        false,
#else
                                        true,
#endif
                                        "cpuopt_unsafe_host_mmu",
                                        Category::CpuUnsafe};
    SwitchableSetting<bool> cpuopt_unsafe_unfuse_fma{linkage, true, "cpuopt_unsafe_unfuse_fma",
                                                     Category::CpuUnsafe};
    SwitchableSetting<bool> cpuopt_unsafe_reduce_fp_error{
                                                          linkage, true, "cpuopt_unsafe_reduce_fp_error", Category::CpuUnsafe};
    SwitchableSetting<bool> cpuopt_unsafe_ignore_standard_fpcr{
                                                               linkage, true, "cpuopt_unsafe_ignore_standard_fpcr", Category::CpuUnsafe};
    SwitchableSetting<bool> cpuopt_unsafe_inaccurate_nan{
                                                         linkage, false, "cpuopt_unsafe_inaccurate_nan", Category::CpuUnsafe};
    SwitchableSetting<bool> cpuopt_unsafe_fastmem_check{
                                                        linkage, false, "cpuopt_unsafe_fastmem_check", Category::CpuUnsafe};
    SwitchableSetting<bool> cpuopt_unsafe_ignore_global_monitor{
                                                                linkage, false, "cpuopt_unsafe_ignore_global_monitor", Category::CpuUnsafe};

    // Renderer
    SwitchableSetting<RendererBackend, true> renderer_backend{linkage,
#if defined(__sun__) || defined(__managarm__)
        RendererBackend::OpenGL_GLSL,
#else
        RendererBackend::Vulkan,
#endif
        "backend", Category::Renderer};
    SwitchableSetting<u32> vulkan_device{linkage, 0, "vulkan_device", Category::Renderer, Specialization::RuntimeList};

    // Graphics Settings
    ResolutionScalingInfo resolution_info{};
    SwitchableSetting<ResolutionSetup> resolution_setup{linkage, ResolutionSetup::Res1X,
                                                        "resolution_setup", Category::Renderer,
                                                        Specialization::Default, true, true};

    // E-09: Default to FIFO across all platforms for predictable frame pacing and lower thermals;
    // Mailbox remains available as an optional low-latency mode where supported by the driver.
    SwitchableSetting<VSyncMode, true> vsync_mode{linkage,
                                                  VSyncMode::Fifo,
                                                  "use_vsync",
                                                  Category::Renderer,
                                                  Specialization::RuntimeList,
                                                  true,
                                                  true};

    // Frames left undrawn after each drawn one (0 to 3). A game whose logic advances once
    // per presented frame keeps its speed when the GPU cannot keep up, and shows fewer frames.
    SwitchableSetting<int, true> frame_skip{linkage,
                                            0,
                                            0,
                                            3,
                                            "frame_skip",
                                            Category::Renderer,
                                            Specialization::Scalar,
                                            true,
                                            true};

    // F-09: Default to Bilinear across Desktop and Android for clean non-integer 3D scaling
    // (720p/1080p -> display); NearestNeighbor (pixel-sharp) and AMD FSR 1/3/3.1 remain optional.
    SwitchableSetting<ScalingFilter> scaling_filter{linkage,
                                                    ScalingFilter::Bilinear,
                                                    "scaling_filter",
                                                    Category::Renderer,
                                                    Specialization::Default,
                                                    true,
                                                    true};
    SwitchableSetting<int, true> fsr_sharpening_slider{linkage,
                                                       0,
                                                       0,
                                                       100,
                                                       "fsr_sharpening_slider",
                                                       Category::Renderer,
                                                       Specialization::Scalar |
                                                           Specialization::Percentage,
                                                       true,
                                                       true};
    SwitchableSetting<Fsr2QualityMode, true> fsr2_quality_mode{
        linkage, Fsr2QualityMode::UltraQuality, "fsr2_quality_mode", Category::Renderer,
        Specialization::Default, true, true};
    SwitchableSetting<AspectRatio, true> aspect_ratio{linkage,
                                                      AspectRatio::R16_9,
                                                      "aspect_ratio",
                                                      Category::Renderer,
                                                      Specialization::Default,
                                                      true,
                                                      true};

    SwitchableSetting<AntiAliasing> anti_aliasing{linkage,
                                                  AntiAliasing::None,
                                                  "anti_aliasing",
                                                  Category::Renderer,
                                                  Specialization::Default,
                                                  true,
                                                  true};
    SwitchableSetting<OotAntiAliasing> oot_anti_aliasing{linkage, OotAntiAliasing::Game,
                                                         "oot_anti_aliasing", Category::Renderer};

    SwitchableSetting<bool> frame_gen{linkage, false, "frame_gen", Category::Renderer,
                                      Specialization::Default, true, true};

    SwitchableSetting<u32, true> frame_gen_multiplier{linkage,
                                                      2,
                                                      2,
                                                      4,
                                                      "frame_gen_multiplier",
                                                      Category::Renderer,
                                                      Specialization::Countable,
                                                      true,
                                                      true,
                                                      &frame_gen};

    SwitchableSetting<u32, true> frame_gen_target_rate{linkage,
                                                       0,
                                                       0,
                                                       240,
                                                       "frame_gen_target_rate",
                                                       Category::Renderer,
                                                       Specialization::Countable,
                                                       true,
                                                       true,
                                                       &frame_gen};

    SwitchableSetting<bool> frame_gen_flow_scale_auto{linkage,
                                                      true,
                                                      "frame_gen_flow_scale_auto",
                                                      Category::Renderer,
                                                      Specialization::Default,
                                                      true,
                                                      true,
                                                      &frame_gen};

    SwitchableSetting<u32, true> frame_gen_flow_scale{linkage,
                                                      75,
                                                      25,
                                                      100,
                                                      "frame_gen_flow_scale",
                                                      Category::Renderer,
                                                      Specialization::Countable |
                                                          Specialization::Percentage,
                                                      true,
                                                      true,
                                                      &frame_gen};

    SwitchableSetting<u32, true> frame_gen_queue_target{linkage,
                                                        1,
                                                        0,
                                                        2,
                                                        "frame_gen_queue_target",
                                                        Category::Renderer,
                                                        Specialization::Countable,
                                                        true,
                                                        true,
                                                        &frame_gen};

    SwitchableSetting<bool> frame_gen_fp16{linkage,      true,  "frame_gen_fp16", Category::Renderer,
                                           Specialization::Default, true, true, &frame_gen};

    SwitchableSetting<bool> frame_gen_dump_flow{linkage, false, "frame_gen_dump_flow",
                                                Category::Renderer};

    SwitchableSetting<bool> use_asynchronous_gpu_emulation{linkage,
        true,
        "use_asynchronous_gpu_emulation", Category::Renderer, Specialization::Default, true, false};
    // *nix platforms may have issues with the borderless windowed fullscreen mode.
    // Default to exclusive fullscreen on these platforms for now.
    SwitchableSetting<FullscreenMode, true> fullscreen_mode{linkage,
#ifdef _WIN32
                                                            FullscreenMode::Borderless,
#else
                                                            FullscreenMode::Exclusive,
#endif
                                                            "fullscreen_mode",
                                                            Category::Renderer,
                                                            Specialization::Default,
                                                            true,
                                                            true};

    SwitchableSetting<u8, false> bg_red{
                                        linkage, 0, "bg_red", Category::Renderer, Specialization::Default, true, true};
    SwitchableSetting<u8, false> bg_green{
                                          linkage, 0, "bg_green", Category::Renderer, Specialization::Default, true, true};
    SwitchableSetting<u8, false> bg_blue{
                                         linkage, 0, "bg_blue", Category::Renderer, Specialization::Default, true, true};

    SwitchableSetting<GpuAccuracy, true> gpu_accuracy{linkage,
                                                      GpuAccuracy::Normal,
                                                      "gpu_accuracy",
                                                      Category::RendererAdvanced,
                                                      Specialization::Default,
                                                      true,
                                                      true};

    GpuAccuracy current_gpu_accuracy{GpuAccuracy::Normal};

    SwitchableSetting<DmaAccuracy, true> dma_accuracy{linkage,
                                                      DmaAccuracy::Default,
                                                      "dma_accuracy",
                                                      Category::RendererAdvanced,
                                                      Specialization::Default,
                                                      true,
                                                      true};

    SwitchableSetting<GpuFenceBehavior, true> gpu_fence_behavior{linkage,
                                                                 GpuFenceBehavior::Default,
                                                                 GpuFenceBehavior::Default,
                                                                 GpuFenceBehavior::Strict,
                                                                 "gpu_fence_behavior",
                                                                 Category::RendererAdvanced,
                                                                 Specialization::Default,
                                                                 true,
                                                                 true};

    SwitchableSetting<VramUsageMode, true> vram_usage_mode{linkage,
                                                           VramUsageMode::Normal,
                                                           "vram_usage_mode",
                                                           Category::RendererAdvanced,
                                                           Specialization::Default,
                                                           true,
                                                           true};

    SwitchableSetting<NvdecEmulation> nvdec_emulation{linkage,
#ifdef __ANDROID__
                                                      NvdecEmulation::Hybrid,
#else
                                                      NvdecEmulation::Gpu,
#endif
                                                      "nvdec_emulation", Category::RendererAdvanced,
                                                      Specialization::Default, true, true};

    SwitchableSetting<AnisotropyMode, true> max_anisotropy{linkage,
                                                           AnisotropyMode::Automatic,
                                                           "max_anisotropy",
                                                           Category::RendererAdvanced,
                                                           Specialization::Default,
                                                           true,
                                                           true};
    SwitchableSetting<AstcDecodeMode, true> accelerate_astc{linkage,
                                                            AstcDecodeMode::Gpu,
                                                            "accelerate_astc",
                                                            Category::RendererAdvanced,
                                                            Specialization::Default,
                                                            true,
                                                            true};

    SwitchableSetting<FramePacingMode, true> frame_pacing_mode{linkage,
                                                               FramePacingMode::Target_Auto,
                                                               FramePacingMode::Target_Auto,
                                                               FramePacingMode::Target_Custom,
                                                               "frame_pacing_mode",
                                                               Category::RendererAdvanced,
                                                               Specialization::Default,
                                                               true,
                                                               true};

    SwitchableSetting<u16, true> custom_fps_limit{linkage,
                                                  60,
                                                  30,
                                                  300,
                                                  "custom_fps_limit",
                                                  Category::RendererAdvanced,
                                                  Specialization::Countable,
                                                  true,
                                                  true};

    SwitchableSetting<AstcRecompression, true> astc_recompression{linkage,
                                                                  AstcRecompression::Uncompressed,
                                                                  "astc_recompression",
                                                                  Category::RendererAdvanced,
                                                                  Specialization::Default,
                                                                  true,
                                                                  true};

    SwitchableSetting<bool> drs_resolution_lock{linkage, false, "drs_resolution_lock",
                                                Category::RendererAdvanced, Specialization::Default, true, true};

    SwitchableSetting<bool> sync_memory_operations{linkage,
                                                   false,
                                                   "sync_memory_operations",
                                                   Category::RendererAdvanced,
                                                   Specialization::Default,
                                                   true,
                                                   true};

    SwitchableSetting<bool> renderer_force_max_clock{linkage, false, "force_max_clock",
                                                     Category::RendererAdvanced, Specialization::Default, true, true};

    SwitchableSetting<bool> early_release_fences{linkage, false, "early_release_fences",
                                                 Category::RendererAdvanced, Specialization::Default, true, true};
    SwitchableSetting<SpirvOptimizeMode, true> optimize_spirv_output{
        linkage, SpirvOptimizeMode::OnLoad, "optimize_spirv_output",
        Category::RendererAdvanced, Specialization::Default, true, true};
    SwitchableSetting<bool> use_fast_gpu_time{linkage, false, "use_fast_gpu_time",
                                              Category::RendererAdvanced, Specialization::Default, true, true};
    SwitchableSetting<bool> enable_frame_skipping{linkage, false, "enable_frame_skipping",
                                                  Category::RendererAdvanced, Specialization::Default, true, true};

    SwitchableSetting<bool> use_disk_shader_cache{linkage, true, "use_disk_shader_cache",
                                                  Category::RendererAdvanced, Specialization::Default, true, true};

    SwitchableSetting<bool> use_vulkan_driver_pipeline_cache{
        linkage, true, "use_vulkan_driver_pipeline_cache", Category::RendererAdvanced,
        Specialization::Default, true, true};
    SwitchableSetting<bool> adaptive_pipeline_workers{
        linkage, true, "adaptive_pipeline_workers", Category::RendererAdvanced,
        Specialization::Default, true, true};
    SwitchableSetting<bool> skip_pipeline_optimization{
        linkage, false, "skip_pipeline_optimization", Category::RendererAdvanced,
        Specialization::Default, true, true};
    SwitchableSetting<FrameAheadMode> nx2_frames_ahead{
        linkage, FrameAheadMode::Auto, "nx2_frames_ahead", Category::RendererAdvanced,
        Specialization::Default, true, true};
    SwitchableSetting<Nx2SparseTextureMode> nx2_sparse_texture_mode{
        linkage, Nx2SparseTextureMode::Auto, "nx2_sparse_texture_mode", Category::RendererAdvanced,
        Specialization::Default, true, true};

    SwitchableSetting<bool> enable_compute_pipelines{linkage, true, "enable_compute_pipelines",
                                                     Category::RendererAdvanced, Specialization::Default, true, true};

    SwitchableSetting<bool> use_video_framerate{linkage, false, "use_video_framerate",
                                                Category::RendererAdvanced, Specialization::Default, true, true};

    SwitchableSetting<bool> use_reactive_flushing{linkage,
                                                  false,
                                                  "use_reactive_flushing",
                                                  Category::RendererAdvanced,
                                                  Specialization::Default,
                                                  true,
                                                  true};

    SwitchableSetting<bool> barrier_feedback_loops{linkage, true, "barrier_feedback_loops",
                                                   Category::RendererAdvanced, Specialization::Default, true, true};

    SwitchableSetting<bool> enable_buffer_history{linkage,
                                                  false,
                                                  "enable_buffer_history",
                                                  Category::RendererAdvanced,
                                                  Specialization::Default,
                                                  true,
                                                  true};

#ifdef __ANDROID__
    SwitchableSetting<bool> use_optimized_vertex_buffers{linkage,
                                                 false,
                                                 "use_optimized_vertex_buffers",
                                                 Category::RendererAdvanced,
                                                 Specialization::Default,
                                                 true,
                                                 true};
#endif

    // Optimization & Thermal / Memory Features
    SwitchableSetting<bool> eco_thermal_mode{linkage,
                                             false,
                                             "eco_thermal_mode",
                                             Category::System,
                                             Specialization::Default,
                                             true,
                                             true};
    SwitchableSetting<bool> eco_frame_pacing{linkage,
                                             true,
                                             "eco_frame_pacing",
                                             Category::Renderer,
                                             Specialization::Default,
                                             true,
                                             true};
    SwitchableSetting<bool> smart_shader_throttle{linkage,
                                                  false,
                                                  "smart_shader_throttle",
                                                  Category::RendererAdvanced,
                                                  Specialization::Default,
                                                  true,
                                                  true};
    SwitchableSetting<bool> cpu_affinity_pinning{linkage,
                                                 true,
                                                 "cpu_affinity_pinning",
                                                 Category::Cpu,
                                                 Specialization::Default,
                                                 true,
                                                 true};
    SwitchableSetting<bool> vram_garbage_collection{linkage,
                                                    true,
                                                    "vram_garbage_collection",
                                                    Category::RendererAdvanced,
                                                    Specialization::Default,
                                                    true,
                                                    true};
    // Issue #116: Enable LRU Cache tracking and automatic eviction (Eden's Veil toggle)
    SwitchableSetting<bool> use_lru_cache{linkage,
                                          true,
                                          "use_lru_cache",
                                          Category::RendererAdvanced,
                                          Specialization::Default,
                                          true,
                                          true};
    // Issue #115: Show in-game Flush Memory button to manually reclaim cached VRAM
    SwitchableSetting<bool> enable_flush_memory{linkage,
                                                true,
                                                "enable_flush_memory",
                                                Category::RendererAdvanced,
                                                Specialization::Default,
                                                true,
                                                true};
    SwitchableSetting<bool> enable_hdr10{linkage,
                                         false,
                                         "enable_hdr10",
                                         Category::Renderer,
                                         Specialization::Default,
                                         true,
                                         true};
    SwitchableSetting<Nx2DlssMode> nx2_dlss_mode{linkage,
                                                 Nx2DlssMode::Auto,
                                                 "nx2_dlss_mode",
                                                 Category::Renderer,
                                                 Specialization::Default,
                                                 true,
                                                 true};
    SwitchableSetting<Nx2RefreshRate> nx2_refresh_rate{linkage,
                                                       Nx2RefreshRate::Auto,
                                                       "nx2_refresh_rate",
                                                       Category::Renderer,
                                                       Specialization::Default,
                                                       true,
                                                       true};
    SwitchableSetting<bool> enable_vrr{linkage,
                                       true,
                                       "enable_vrr",
                                       Category::Renderer,
                                       Specialization::Default,
                                       true,
                                       true};
    SwitchableSetting<bool> auto_aspect_ratio_patch{linkage,
                                                    false,
                                                    "auto_aspect_ratio_patch",
                                                    Category::Renderer,
                                                    Specialization::Default,
                                                    true,
                                                    false};
    SwitchableSetting<bool> auto_60fps_unlock{linkage,
                                              false,
                                              "auto_60fps_unlock",
                                              Category::Renderer,
                                              Specialization::Default,
                                              true,
                                              true};
    SwitchableSetting<bool> vram_budget_governor{linkage,
                                                 false,
                                                 "vram_budget_governor",
                                                 Category::RendererAdvanced,
                                                 Specialization::Default,
                                                 true,
                                                 true};
    SwitchableSetting<SceneUploadMemoryLimit> limit_scene_upload_memory{
        linkage,
        SceneUploadMemoryLimit::Auto,
        "limit_scene_upload_memory",
        Category::RendererAdvanced,
        Specialization::Default,
        true,
        true};
    SwitchableSetting<bool> enable_panvk_magenta_fix{linkage,
                                                     true,
                                                     "enable_panvk_magenta_fix",
                                                     Category::RendererAdvanced,
                                                     Specialization::Default,
                                                     true,
                                                     true};
    SwitchableSetting<bool> enable_panvk_gbuffer_fix{linkage,
                                                     false,
                                                     "enable_panvk_gbuffer_fix",
                                                     Category::RendererAdvanced,
                                                     Specialization::Default,
                                                     true,
                                                     true};
    SwitchableSetting<bool> enable_panvk_foliage_fix{linkage,
                                                     false,
                                                     "enable_panvk_foliage_fix",
                                                     Category::RendererAdvanced,
                                                     Specialization::Default,
                                                     true,
                                                     true};
    SwitchableSetting<bool> storm_lowend_turbo{linkage,
                                               false,
                                               "storm_lowend_turbo",
                                               Category::System,
                                               Specialization::Default,
                                               true,
                                               true};
    SwitchableSetting<bool> storm_thermal_governor{linkage,
                                                   false,
                                                  "storm_thermal_governor",
                                                  Category::System,
                                                  Specialization::Default,
                                                  true,
                                                  true};
    SwitchableSetting<bool> low_latency_display{linkage,
                                                false,
                                                "low_latency_display",
                                                Category::RendererAdvanced,
                                                Specialization::Default,
                                                true,
                                                true};

    // Renderer Hacks //
    SwitchableSetting<GpuClock, true> gpu_clock{linkage,
                                                GpuClock::Normal,
                                                "gpu_clock",
                                                Category::RendererAdvanced,
                                                Specialization::Default,
                                                true,
                                                true};
    // Issue #119: Custom GPU clock frequency in MHz (active when gpu_clock == Custom)
    SwitchableSetting<u16, true> custom_gpu_clock_mhz{linkage,
                                                      921,
                                                      153,
                                                      1600,
                                                      "custom_gpu_clock_mhz",
                                                      Category::RendererAdvanced,
                                                      Specialization::Scalar,
                                                      true,
                                                      true};
    // Issue #118: BCn texture handling mode (Auto preserves PanVK/malisx2 driver BCn)
    SwitchableSetting<BcnPatchingMode, true> bcn_patching_mode{linkage,
                                                               BcnPatchingMode::Auto,
                                                               "bcn_patching_mode",
                                                               Category::RendererAdvanced,
                                                               Specialization::Default,
                                                               true,
                                                               true};

    SwitchableSetting<bool> skip_cpu_inner_invalidation{linkage,
                                                        false,
                                                        "skip_cpu_inner_invalidation",
                                                        Category::RendererHacks,
                                                        Specialization::Default,
                                                        true,
                                                        true};
    SwitchableSetting<bool> async_presentation{linkage,
                                               true,
                                               "async_presentation", Category::RendererHacks, Specialization::Default, true, true};

    SwitchableSetting<bool> fix_bloom_effects{linkage, false, "fix_bloom_effects",
                                                     Category::RendererHacks, Specialization::Default, true, true};

    SwitchableSetting<bool> emulate_bgr565{linkage, false, "emulate_bgr565",
                                            Category::RendererHacks, Specialization::Default, true, true};

    SwitchableSetting<bool> rescale_hack{linkage, false, "rescale_hack",
                                         Category::RendererHacks, Specialization::Default, true, true};
    SwitchableSetting<bool> enable_gpu_buffer_readback{linkage,
                                                       false,
                                                       "enable_gpu_buffer_readback",
                                                       Category::RendererAdvanced,
                                                       Specialization::Default,
                                                       true,
                                                       true};

    SwitchableSetting<bool> use_asynchronous_shaders{linkage, true, "use_asynchronous_shaders",
                                                     Category::RendererHacks, Specialization::Default, true, true};

    SwitchableSetting<GpuUnswizzleSize> gpu_unswizzle_texture_size{linkage,
                                                  GpuUnswizzleSize::Large,
                                                  "gpu_unswizzle_texture_size",
                                                  Category::RendererHacks,
                                                  Specialization::Default, true, true};

    SwitchableSetting<GpuUnswizzle> gpu_unswizzle_stream_size{linkage,
                                                  GpuUnswizzle::Medium,
                                                  "gpu_unswizzle_stream_size",
                                                  Category::RendererHacks,
                                                  Specialization::Default, true, true};

    SwitchableSetting<GpuUnswizzleChunk> gpu_unswizzle_chunk_size{linkage,
                                                  GpuUnswizzleChunk::Medium,
                                                  "gpu_unswizzle_chunk_size",
                                                  Category::RendererHacks,
                                                  Specialization::Default, true, true};

    SwitchableSetting<bool> gpu_unswizzle_enabled{linkage, false, "gpu_unswizzle_enabled",
                                                  Category::RendererHacks};

    SwitchableSetting<ExtendedDynamicState> dyna_state{linkage,
#if defined(__ANDROID__)
                                           // B-11: Default to EDS1 on Android; Vulkan Device::Device
                                           // enforces a strict mobile driver whitelist (Turnip,
                                           // malisx2, verified Adreno 7xx >= 512.744) and disables
                                           // EDS on all other mobile GPUs/drivers for stability.
                                           ExtendedDynamicState::EDS1,
#elif defined(__APPLE__)
                                           ExtendedDynamicState::Disabled,
#else
                                           ExtendedDynamicState::EDS2,
#endif
                                           "dyna_state",
                                           Category::RendererExtensions};

    SwitchableSetting<u32, true> sample_shading{linkage,
                                                0,
                                                0,
                                                100,
                                                "sample_shading_fraction",
                                                Category::RendererExtensions,
                                                Specialization::Scalar};

    SwitchableSetting<bool> vertex_input_dynamic_state{linkage,
                                                       false,
                                                       "vertex_input_dynamic_state", Category::RendererExtensions};

    Setting<bool> renderer_debug{linkage, false, "debug", Category::RendererDebug};
    Setting<bool> renderer_shader_feedback{linkage, false, "shader_feedback",
                                           Category::RendererDebug};
    Setting<bool> enable_nsight_aftermath{linkage, false, "nsight_aftermath",
                                          Category::RendererDebug};
    Setting<bool> disable_shader_loop_safety_checks{
                                                    linkage, false, "disable_shader_loop_safety_checks", Category::RendererDebug};
    Setting<bool> enable_renderdoc_hotkey{linkage, false, "renderdoc_hotkey",
                                          Category::RendererDebug};
#if defined(__ANDROID__) && defined(ARCHITECTURE_arm64)
    // Debug override for automatic BCn patching detection
    Setting<bool> patch_old_qcom_drivers{linkage, true, "patch_old_qcom_drivers",
                                         Category::RendererDebug};
#endif
    SwitchableSetting<bool> disable_buffer_reorder{linkage, false, "disable_buffer_reorder",
                                         Category::RendererDebug,
                                         Specialization::Default,
                                                         true,
                                                         true};

    // System
    SwitchableSetting<Language, true> language_index{linkage,
                                                     GetDefaultSystemLanguage(),
                                                     "language_index",
                                                     Category::System,
                                                     Specialization::Default,
                                                     true,
                                                     true};
    SwitchableSetting<Region, true> region_index{linkage, GetDefaultSystemRegion(), "region_index", Category::System, Specialization::Default, true, true};
    SwitchableSetting<TimeZone, true> time_zone_index{linkage, TimeZone::Auto, "time_zone_index", Category::System, Specialization::Default, true, true};
    Setting<u32> serial_battery{linkage, 0, "serial_battery", Category::Debugging};
    Setting<u32> serial_unit{linkage, 0, "serial_unit", Category::Debugging};
    // Measured in seconds since epoch
    SwitchableSetting<bool> custom_rtc_enabled{linkage, false, "custom_rtc_enabled", Category::System, Specialization::Paired, true, true};
    SwitchableSetting<s64> custom_rtc{
                                      linkage, 0,    "custom_rtc",       Category::System, Specialization::Time,
                                      false,   true, &custom_rtc_enabled};
    SwitchableSetting<s64, true> custom_rtc_offset{linkage,
                                                   0,
                                                   (std::numeric_limits<s64>::min)(),
                                                   (std::numeric_limits<s64>::max)(),
                                                   "custom_rtc_offset",
                                                   Category::System,
                                                   Specialization::Countable,
                                                   true,
                                                   true};
    SwitchableSetting<bool> rng_seed_enabled{
                                             linkage, false, "rng_seed_enabled", Category::System, Specialization::Paired, true, true};
    SwitchableSetting<u32> rng_seed{
                                    linkage, 0,    "rng_seed",       Category::System, Specialization::Hex,
                                    true,    true, &rng_seed_enabled};
    Setting<std::string> device_name{
        linkage, "STORM SWITCH", "device_name", Category::System, Specialization::Default, true, true};

    Setting<s32> current_user{linkage, 0, "current_user", Category::System};

    SwitchableSetting<ConsoleMode> use_docked_mode{linkage,
                                                   ConsoleMode::Docked,
                                                   "use_docked_mode",
                                                   Category::System,
                                                   Specialization::Radio,
                                                   true,
                                                   true};

    // C-01: Cartridge IStorage read speed throttling (disabled by default for full NVMe/UFS speed;
    // can be enabled per-game for titles with confirmed fast-load timing races).
    SwitchableSetting<bool> emulate_cartridge_speed{
        linkage, false, "emulate_cartridge_speed", Category::System};
    SwitchableSetting<ConsoleHardwareMode> console_hardware_mode{
        linkage, ConsoleHardwareMode::Auto, "console_hardware_mode", Category::System,
        Specialization::Default, true, true};

    // Controls
    InputSetting<std::array<PlayerInput, 10>> players;
    Setting<bool> disable_wgi_xinput{
        linkage, false, "disable_wgi_xinput", Category::Controls, Specialization::Default,
// Only read/write disable_wgi_xinput on Windows platforms
#ifdef _WIN32
        true
#else
        false
#endif
    };
    Setting<bool> enable_raw_input{
        linkage, false, "enable_raw_input", Category::Controls, Specialization::Default,
// Only read/write enable_raw_input on Windows platforms
#ifdef _WIN32
        true
#else
        false
#endif
    };
    Setting<bool> controller_navigation{linkage, true, "controller_navigation", Category::Controls};
    Setting<bool> enable_joycon_driver{linkage, true, "enable_joycon_driver", Category::Controls};
    Setting<bool> enable_procon_driver{linkage, false, "enable_procon_driver", Category::Controls};

    SwitchableSetting<bool> vibration_enabled{linkage, true, "vibration_enabled",
                                              Category::Controls, Specialization::Default, true, true};
    SwitchableSetting<bool> enable_accurate_vibrations{linkage, false, "enable_accurate_vibrations",
                                                       Category::Controls, Specialization::Default, true, true};

    SwitchableSetting<bool> motion_enabled{linkage, true, "motion_enabled", Category::Controls, Specialization::Default, true, true};
    Setting<std::string> udp_input_servers{linkage, "127.0.0.1:26760", "udp_input_servers",
                                           Category::Controls};
    Setting<bool> enable_udp_controller{linkage, false, "enable_udp_controller",
                                        Category::Controls};

    Setting<bool> pause_tas_on_load{linkage, true, "pause_tas_on_load", Category::Controls};
    Setting<bool> tas_enable{linkage, false, "tas_enable", Category::Controls};
    Setting<bool> tas_loop{linkage, false, "tas_loop", Category::Controls};
    Setting<bool> tas_show_recording_dialog{linkage, true, "tas_show_recording_dialog", Category::Controls};

    SwitchableSetting<MouseMode> mouse_mode{linkage, MouseMode::Off, "mouse_mode", Category::Controls, Specialization::Default, true, true};
    SwitchableSetting<JoyCon2MouseHand> joycon2_mouse_hand{linkage, JoyCon2MouseHand::Right, "joycon2_mouse_hand", Category::Controls, Specialization::Default, true, true};
    SwitchableSetting<u16, true> joycon2_mouse_sensitivity{linkage, 100, 10, 400, "joycon2_mouse_sensitivity", Category::Controls, Specialization::Scalar | Specialization::Percentage, true, true};
    SwitchableSetting<bool> mouse_panning{linkage, false, "mouse_panning", Category::Controls, Specialization::Default, true, true};
    Setting<u8, true> mouse_panning_sensitivity{
                                                linkage, 50, 1, 100, "mouse_panning_sensitivity", Category::Controls};
    SwitchableSetting<bool> mouse_enabled{linkage, false, "mouse_enabled", Category::Controls, Specialization::Default, true, true};

    Setting<u8, true> mouse_panning_x_sensitivity{
                                                  linkage, 50, 1, 100, "mouse_panning_x_sensitivity", Category::Controls};
    Setting<u8, true> mouse_panning_y_sensitivity{
                                                  linkage, 50, 1, 100, "mouse_panning_y_sensitivity", Category::Controls};
    Setting<u8, true> mouse_panning_deadzone_counterweight{
                                                           linkage, 20, 0, 100, "mouse_panning_deadzone_counterweight", Category::Controls};
    Setting<u8, true> mouse_panning_decay_strength{
                                                   linkage, 18, 0, 100, "mouse_panning_decay_strength", Category::Controls};
    Setting<u8, true> mouse_panning_min_decay{
                                              linkage, 6, 0, 100, "mouse_panning_min_decay", Category::Controls};
    Setting<u8, true> mouse_panning_smoothing{
                                              linkage, 25, 0, 100, "mouse_panning_smoothing", Category::Controls};

    Setting<bool> emulate_analog_keyboard{linkage, false, "emulate_analog_keyboard",
                                          Category::Controls};
    Setting<bool> keyboard_enabled{linkage, false, "keyboard_enabled", Category::Controls};

    Setting<bool> debug_pad_enabled{linkage, false, "debug_pad_enabled", Category::Controls};
    ButtonsRaw debug_pad_buttons;
    AnalogsRaw debug_pad_analogs;

    TouchscreenInput touchscreen;

    Setting<std::string> touch_device{linkage, "min_x:100,min_y:50,max_x:1800,max_y:850",
                                      "touch_device", Category::Controls};
    Setting<u32> touch_from_button_map_index{linkage, 0, "touch_from_button_map",
                                             Category::Controls};
    std::vector<TouchFromButtonMap> touch_from_button_maps;

    Setting<bool> enable_ring_controller{linkage, true, "enable_ring_controller",
                                         Category::Controls};
    RingconRaw ringcon_analogs;

    Setting<bool> enable_ir_sensor{linkage, false, "enable_ir_sensor", Category::Controls};
    Setting<std::string> ir_sensor_device{linkage, "auto", "ir_sensor_device", Category::Controls};
    SwitchableSetting<bool> usb_camera_enabled{linkage, false, "usb_camera_enabled", Category::Controls, Specialization::Default, true, true};
    Setting<std::string> usb_camera_device{linkage, std::string(), "usb_camera_device", Category::Controls};

    Setting<bool> random_amiibo_id{linkage, false, "random_amiibo_id", Category::Controls};

    // Data Storage
    Setting<bool> use_virtual_sd{linkage, true, "use_virtual_sd", Category::DataStorage};
    Setting<bool> gamecard_inserted{linkage, false, "gamecard_inserted", Category::DataStorage};
    Setting<bool> gamecard_current_game{linkage, false, "gamecard_current_game",
                                        Category::DataStorage};
    Setting<std::string> gamecard_path{linkage, std::string(), "gamecard_path",
                                       Category::DataStorage};
    Setting<bool> ext_content_from_game_dirs{linkage, true, "ext_content_from_game_dirs",
                                             Category::DataStorage};
    std::vector<std::string> external_content_dirs;

    // Debugging
    bool record_frame_times;
    Setting<bool> use_gdbstub{linkage, false, "use_gdbstub", Category::Debugging};
    Setting<u16> gdbstub_port{linkage, 6543, "gdbstub_port", Category::Debugging};
    SwitchableSetting<std::string> program_args{linkage,
                                                std::string(),
                                                "program_args",
                                                Category::System,
                                                Specialization::Default,
                                                true,    // save_ - persist in config file
                                                true};  // runtime_modifiable_ - startup-only
    Setting<bool> dump_exefs{linkage, false, "dump_exefs", Category::Debugging, Specialization::Default, true, true};
    Setting<bool> dump_nso{linkage, false, "dump_nso", Category::Debugging, Specialization::Default, true, true};
    Setting<bool> dump_guest_shaders{linkage, false, "dump_guest_shaders", Category::DebuggingGraphics, Specialization::Default, true, true};
    Setting<bool> dump_macros{linkage, false, "dump_macros", Category::DebuggingGraphics, Specialization::Default, true, true};
    Setting<bool> enable_fs_access_log{linkage, false, "enable_fs_access_log", Category::Debugging, Specialization::Default, true, true};
    Setting<bool> reporting_services{linkage, false, "reporting_services", Category::Debugging, Specialization::Default, true, true};
    Setting<bool> quest_flag{linkage, false, "quest_flag", Category::Debugging, Specialization::Default, true, true};
    Setting<bool> use_dev_keys{linkage, false, "use_dev_keys", Category::Debugging, Specialization::Default, true, true};
    Setting<bool> disable_macro_jit{linkage, false, "disable_macro_jit", Category::DebuggingGraphics, Specialization::Default, true, true};
    Setting<bool> disable_macro_hle{linkage, false, "disable_macro_hle", Category::DebuggingGraphics, Specialization::Default, true, true};
    Setting<bool> extended_logging{linkage, false, "extended_logging", Category::Debugging, Specialization::Default, true, true};
    Setting<bool> use_debug_asserts{linkage, false, "use_debug_asserts", Category::Debugging, Specialization::Default, true, true};
    Setting<bool> use_auto_stub{linkage, false, "use_auto_stub", Category::Debugging, Specialization::Default, true, true};
    Setting<bool> enable_all_controllers{linkage, false, "enable_all_controllers", Category::Debugging, Specialization::Default, true, true};
    Setting<bool> perform_vulkan_check{linkage, true, "perform_vulkan_check", Category::Debugging, Specialization::Default, true, true};
    Setting<bool> disable_web_applet{linkage, true, "disable_web_applet", Category::Debugging, Specialization::Default, true, true};

    // GPU Logging
    Setting<GpuLogLevel> gpu_log_level{linkage, GpuLogLevel::Off, "gpu_log_level",
                                       Category::Debugging};
    Setting<bool> gpu_log_vulkan_calls{linkage, false, "gpu_log_vulkan_calls", Category::Debugging};
    Setting<bool> gpu_log_shader_dumps{linkage, false, "gpu_log_shader_dumps", Category::Debugging};
    Setting<bool> gpu_log_memory_tracking{linkage, false, "gpu_log_memory_tracking",
                                           Category::Debugging};
    Setting<bool> gpu_log_driver_debug{linkage, false, "gpu_log_driver_debug", Category::Debugging};
    Setting<s32> gpu_log_ring_buffer_size{linkage, 512, "gpu_log_ring_buffer_size",
                                           Category::Debugging};

    SwitchableSetting<u16, true> debug_knobs{linkage,
                                           0,
                                           0,
                                           65535,
                                           "debug_knobs",
                                           Category::Debugging,
                                           Specialization::Countable,
                                           true,
                                           true};

    // Debugging overrides (migrated from hidden EDEN_*/STORM_*/NX2_* environment variables)
    Setting<bool> enable_debug_env_overrides{linkage, false, "enable_debug_env_overrides",
                                             Category::Debugging};
    Setting<std::string> debug_env_overrides{linkage, std::string(), "debug_env_overrides",
                                             Category::Debugging};
    SwitchableSetting<std::string> nx2_sparse_lazy{linkage, std::string(), "nx2_sparse_lazy",
                                                   Category::Debugging};
    SwitchableSetting<std::string> nx2_gpu_only_lazy{linkage, std::string(), "nx2_gpu_only_lazy",
                                                     Category::Debugging};
    SwitchableSetting<std::string> nx2_present_queue{linkage, std::string(), "nx2_present_queue",
                                                     Category::Debugging};
    SwitchableSetting<std::string> nx2_frames_ahead_override{linkage, std::string(),
                                                             "nx2_frames_ahead_override",
                                                             Category::Debugging};
    Setting<u32> nx2_crop_width{linkage, 0, "nx2_crop_width", Category::Debugging};
    Setting<u32> nx2_crop_height{linkage, 0, "nx2_crop_height", Category::Debugging};
    Setting<std::string> nx2_frame_capture_dir{linkage, std::string(), "nx2_frame_capture_dir",
                                               Category::Debugging};
    Setting<std::string> nx2_dump_spec{linkage, std::string(), "nx2_dump_spec",
                                       Category::Debugging};
    SwitchableSetting<std::string> nx2_vi2_max_resolution_mode{
        linkage, std::string(), "nx2_vi2_max_resolution_mode", Category::Debugging};
    SwitchableSetting<u32> nx2_vsync_hz{linkage, 0, "nx2_vsync_hz", Category::Debugging};
    Setting<std::string> nx2_vdec_eos_release_now{
        linkage, std::string(), "nx2_vdec_eos_release_now", Category::Debugging};
    Setting<std::string> nx2_vdec_dump_dir{linkage, std::string(), "nx2_vdec_dump_dir",
                                           Category::Debugging};
    Setting<std::string> native_frame_capture_dir{
        linkage, std::string(), "native_frame_capture_dir", Category::Debugging};
    Setting<bool> native_frame_sequence{linkage, false, "native_frame_sequence",
                                        Category::Debugging};
    Setting<bool> native_frame_on_demand{linkage, false, "native_frame_on_demand",
                                         Category::Debugging};
    Setting<bool> native_draw_diagnostics{linkage, false, "native_draw_diagnostics",
                                          Category::Debugging};
    Setting<bool> native_draw_capture{linkage, false, "native_draw_capture",
                                      Category::Debugging};
    Setting<bool> nx2_gpu_profile{linkage, false, "nx2_gpu_profile", Category::Debugging};
    SwitchableSetting<u64> nx2_cntfrq_override{linkage, 0, "nx2_cntfrq_override", Category::Debugging};
    Setting<bool> storm_tier2_rewrite{linkage, false, "storm_tier2_rewrite", Category::Debugging};

    // Miscellaneous
#ifdef NDEBUG
    Setting<std::string> log_filter{linkage, "*:Warning", "log_filter", Category::Miscellaneous};
#else
    Setting<std::string> log_filter{linkage, "*:Info", "log_filter", Category::Miscellaneous};
#endif
    Setting<bool> log_flush_line{linkage, false, "flush_line", Category::Miscellaneous, Specialization::Default, true, true};
    Setting<bool> censor_username{linkage, true, "censor_username", Category::Miscellaneous};
    Setting<bool> first_launch{linkage, true, "first_launch", Category::Miscellaneous};

    // Network
    Setting<std::string> network_interface{linkage, std::string(), "network_interface",
                                           Category::Network};
    SwitchableSetting<bool> airplane_mode{linkage, false, "airplane_mode", Category::Network, Specialization::Default, true, true};
    SwitchableSetting<NetworkMode> network_mode{linkage, NetworkMode::LanLdn, "network_mode",
                                                Category::Network, Specialization::Default, true, true};
    Setting<DnsPreset> dns_preset{linkage, DnsPreset::Auto, "dns_preset", Category::Network};
    Setting<std::string> custom_dns_primary{linkage, "1.1.1.1", "custom_dns_primary",
                                            Category::Network};
    Setting<std::string> custom_dns_secondary{linkage, "8.8.8.8", "custom_dns_secondary",
                                              Category::Network};
    Setting<bool> tcp_nodelay{linkage, true, "tcp_nodelay", Category::Network};
    Setting<int, true> socket_buffer_kb{linkage, 256, 64, 2048, "socket_buffer_kb",
                                        Category::Network};
    Setting<int, true> network_mtu{linkage, 1500, 576, 1500, "network_mtu",
                                   Category::Network};
    Setting<bool> block_nintendo_telemetry{linkage, true, "block_nintendo_telemetry",
                                           Category::Network};
    Setting<ProxyMode> proxy_mode{linkage, ProxyMode::None, "proxy_mode", Category::Network};
    Setting<std::string> proxy_host{linkage, std::string(), "proxy_host", Category::Network};
    Setting<int, true> proxy_port{linkage, 1080, 1, 65535, "proxy_port", Category::Network};

    // WebService
    Setting<std::string> web_api_url{linkage, "https://api.ynet-fun.xyz", "web_api_url",
                                     Category::WebService};
    SwitchableSetting<bool> nx2_online_redirect_enabled{linkage, false, "nx2_online_redirect_enabled",
                                                        Category::WebService, Specialization::Default, true, true};
    SwitchableSetting<std::string> nx2_online_server{linkage, std::string(), "nx2_online_server", Category::WebService, Specialization::Default, true, true};
    SwitchableSetting<std::string> nx2_online_hosts{linkage, "*.fromsoftware-game.net,*.srv.nintendo.net,*.npln.srv.nintendo.net", "nx2_online_hosts", Category::WebService, Specialization::Default, true, true};
    Setting<std::string> eden_username{linkage, "STORM SWITCH", "eden_username",
                                       Category::WebService};
    Setting<std::string> eden_token{linkage, "",
                                    "eden_token", Category::WebService};
    Setting<WebMirrorMode> web_mirror_mode{linkage, WebMirrorMode::Auto, "web_mirror_mode",
                                           Category::WebService};
    Setting<int, true> web_timeout_sec{linkage, 15, 5, 60, "web_timeout_sec",
                                       Category::WebService};
    Setting<int, true> web_max_connections{linkage, 6, 1, 16, "web_max_connections",
                                           Category::WebService};
    Setting<bool> web_enable_cache{linkage, true, "web_enable_cache", Category::WebService};

    // Add-Ons
    std::map<u64, std::vector<std::string>> disabled_addons;

    // Per-game overrides
    bool use_squashed_iterated_blend{false};
    // D-07: Profile-driven shader compatibility flags (populated by GameFixDatabase profiles)
    bool shader_disable_native_geometry_stage{false};
    bool shader_forbid_async_compute_skip{false};
    bool shader_allow_async_screen_overlay_skip{false};
    bool shader_reject_native_tensor_ops{false};
    // E-05: Profile-driven Ocarina of Time (Switch 2) neural AA / tonemap bypass flag
    bool enable_oot_network_bypass{false};
    // E-09: Runtime swapchain present mode telemetry (-1 when no swapchain is active) and
    // supported VkPresentModeKHR bitmask indexed by Settings::VSyncMode.
    std::atomic<s32> active_present_mode{-1};
    std::atomic<u32> supported_present_modes_mask{0};
    // Active host window width/height aspect ratio for Auto_Window 3D camera patching (non-serialized).
    std::atomic<f32> active_window_aspect_ratio{0.0f};

    // Dynamic Performance Scaler
    SwitchableSetting<bool> dynamic_performance_scaler{linkage,
                                                       false,
                                                       "dynamic_performance_scaler",
                                                       Category::RendererAdvanced,
                                                       Specialization::Default,
                                                       true,
                                                       true};

    // STORM Tier-2 Superblock JIT Compiler
    SwitchableSetting<bool> use_storm_tier2_compiler{linkage,
                                                     true,
                                                     "use_storm_tier2_compiler",
                                                     Category::Cpu,
                                                     Specialization::Default,
                                                     true,
                                                     true};

    // RetroArch Post-Processing Shader Preset (0 = Off, 1..74 = Active Shader)
    SwitchableSetting<int, true> post_processing_shader{linkage,
                                                        0,
                                                        0,
                                                        74,
                                                        "post_processing_shader",
                                                        Category::Renderer,
                                                        Specialization::Default,
                                                        true,
                                                        true};

    // Issue #114: Unified Single-Pass Stackable Post-Processing Pipeline (live, zero rebuilds)
    SwitchableSetting<bool> post_proc_enabled{linkage, false, "post_proc_enabled",
                                              Category::Renderer, Specialization::Default,
                                              true, true};
    SwitchableSetting<int, true> post_proc_sharpening{linkage, 0, 0, 100, "post_proc_sharpening",
                                                      Category::Renderer, Specialization::Scalar,
                                                      true, true};
    SwitchableSetting<int, true> post_proc_vibrance{linkage, 0, -50, 100, "post_proc_vibrance",
                                                    Category::Renderer, Specialization::Scalar,
                                                    true, true};
    SwitchableSetting<int, true> post_proc_saturation{linkage, 100, 0, 200, "post_proc_saturation",
                                                      Category::Renderer, Specialization::Scalar,
                                                      true, true};
    SwitchableSetting<int, true> post_proc_contrast{linkage, 100, 50, 150, "post_proc_contrast",
                                                    Category::Renderer, Specialization::Scalar,
                                                    true, true};
    SwitchableSetting<int, true> post_proc_brightness{linkage, 0, -50, 50, "post_proc_brightness",
                                                      Category::Renderer, Specialization::Scalar,
                                                      true, true};
    SwitchableSetting<int, true> post_proc_gamma{linkage, 100, 50, 200, "post_proc_gamma",
                                                 Category::Renderer, Specialization::Scalar,
                                                 true, true};
    SwitchableSetting<int, true> post_proc_bloom{linkage, 0, 0, 100, "post_proc_bloom",
                                                 Category::Renderer, Specialization::Scalar,
                                                 true, true};
    SwitchableSetting<int, true> post_proc_hdr_tonemap{linkage, 0, 0, 100, "post_proc_hdr_tonemap",
                                                       Category::Renderer, Specialization::Scalar,
                                                       true, true};
    SwitchableSetting<int, true> post_proc_temperature{linkage, 0, -50, 50, "post_proc_temperature",
                                                       Category::Renderer, Specialization::Scalar,
                                                       true, true};
    SwitchableSetting<int, true> post_proc_vignette{linkage, 0, 0, 100, "post_proc_vignette",
                                                    Category::Renderer, Specialization::Scalar,
                                                    true, true};
    SwitchableSetting<int, true> post_proc_deband{linkage, 0, 0, 100, "post_proc_deband",
                                                  Category::Renderer, Specialization::Scalar,
                                                  true, true};
    SwitchableSetting<int, true> post_proc_scanlines{linkage, 0, 0, 100, "post_proc_scanlines",
                                                     Category::Renderer, Specialization::Scalar,
                                                     true, true};

    // 3D Depth Effect (Off by default)
    SwitchableSetting<Depth3DMode, true> depth_3d_mode{linkage,
                                                       Depth3DMode::Off,
                                                       "depth_3d_mode",
                                                       Category::Renderer,
                                                       Specialization::Default,
                                                       true,
                                                       true};
    SwitchableSetting<int, true> depth_3d_strength{linkage,
                                                   50,
                                                   0,
                                                   100,
                                                   "depth_3d_strength",
                                                   Category::Renderer,
                                                   Specialization::Scalar,
                                                   true,
                                                   true};
    SwitchableSetting<int, true> depth_3d_convergence{linkage,
                                                      50,
                                                      0,
                                                      100,
                                                      "depth_3d_convergence",
                                                      Category::Renderer,
                                                      Specialization::Scalar,
                                                      true,
                                                      true};
    SwitchableSetting<bool> depth_3d_swap_eyes{linkage,
                                               false,
                                               "depth_3d_swap_eyes",
                                               Category::Renderer,
                                               Specialization::Default,
                                               true,
                                               true};

    // Live gyro/accelerometer/mouse parallax state for 3D Depth Effect (non-serialized)
    std::atomic<f32> depth_3d_tilt_x{0.0f};
    std::atomic<f32> depth_3d_tilt_y{0.0f};
    std::atomic<u64> depth_3d_last_input_ms{0};

    // Shader Pipeline Compiler Worker Threads (0 = Auto / Hardware Concurrency)
    SwitchableSetting<u32, true> pipeline_worker_threads{linkage,
                                                         0,
                                                         0,
                                                         64,
                                                         "pipeline_worker_threads",
                                                         Category::RendererAdvanced,
                                                         Specialization::Default,
                                                         true,
                                                         true};

    // Frame Interpolation (Lossless Scaling / LSFG temporal interpolation)
    SwitchableSetting<bool> enable_frame_interpolation{linkage,
                                                       false,
                                                       "enable_frame_interpolation",
                                                       Category::RendererAdvanced,
                                                       Specialization::Default,
                                                       true,
                                                       true};

    // Quick Save/Load state mode (Off, VerifiedOnly, AllGames)
    SwitchableSetting<SaveStatesMode> save_states_mode{linkage,
                                                       SaveStatesMode::VerifiedOnly,
                                                       "save_states_mode",
                                                       Category::System,
                                                       Specialization::Default,
                                                       true,
                                                       true};

    // Current Program ID for runtime per-game quirks (not persisted to INI)
    Setting<u64> current_program_id{linkage, 0, "current_program_id", Category::Core,
                                    Specialization::Default, false, true};
};

extern Values values;

[[nodiscard]] inline bool IsAnyMouseModeActive() {
    return values.mouse_mode.GetValue() != MouseMode::Off ||
           values.mouse_enabled.GetValue() ||
           values.mouse_panning.GetValue();
}
extern std::mutex disabled_addons_mutex;
std::vector<std::string> GetDisabledAddons(u64 title_id);

constexpr u32 MIN_FRAME_GEN_MULTIPLIER = 2;
constexpr u32 MAX_FRAME_GEN_MULTIPLIER = 4;

[[nodiscard]] u32 FrameGenMultiplier();

[[nodiscard]] size_t FrameGenGenerations();

[[nodiscard]] size_t FrameGenMaxGenerations();

bool getDebugKnobAt(u8 i);

void UpdateGPUAccuracy();
bool IsGPULevelLow();
bool IsGPULevelNormal();
bool IsGPULevelHigh();
bool IsGPULevelExtreme();

bool IsDMALevelDefault();
bool IsDMALevelNormal();
bool IsDMALevelSafe();

bool IsGPUFenceBehaviorDefault();
bool IsGPUFenceBehaviorBalanced();
bool IsGPUFenceBehaviorAccurate();
bool IsGPUFenceBehaviorStrict();

bool IsFastmemEnabled();
void SetNceEnabled(bool is_64bit);
bool IsNceEnabled();

void SetCurrentProgramID(u64 program_id);
u64 GetCurrentProgramID();
void SetCurrentProgramBuildID(const std::array<u8, 32>& build_id);
std::array<u8, 32> GetCurrentProgramBuildID();

// Value of a numeric EDEN_NX2_* environment switch for the running program. The variable holds a
// plain number for every game, or a comma separated list of <title id>:<number> entries, where a
// plain number in the list applies to the titles not named. 0 when unset or not matched.
u32 PerTitleEnv(const char* name);

bool IsOpenGL();

bool IsDockedMode();

float Volume();

// speed limit ops
u16 SpeedLimit();
void SetSpeedMode(const SpeedMode &mode);
void ToggleStandardMode();
void ToggleTurboMode();
void ToggleSlowMode();

std::string GetTimeZoneString(TimeZone time_zone);

void LogSettings();

/// Resolves a Debugging override value by its canonical variable name (e.g. "EDEN_NX2_SPLIT").
/// Precedence: dedicated [Debugging] setting -> [Debugging]\debug_env_overrides -> OS env var
/// (only when [Debugging]\enable_debug_env_overrides is true). Returns a permanently-valid
/// C-string pointer or nullptr when unset.
[[nodiscard]] const char* GetDebugOverride(const char* key);
/// Refreshes cached hot-path Debugging override flags (such as nx2_gpu_profile).
void RefreshDebugOverrides();
/// Logs all active Debugging overrides and any ignored OS EDEN_*/STORM_*/NX2_* env vars.
void LogDebugOverrides();
/// Fast lock-free query for hot-path Switch 2 GPU zone profiling.
[[nodiscard]] bool IsNx2GpuProfileEnabled() noexcept;

void TranslateResolutionInfo(ResolutionSetup setup, ResolutionScalingInfo& info);
void UpdateRescalingInfo();
void RequestResolutionUpdate() noexcept;
[[nodiscard]] bool ConsumeResolutionUpdate() noexcept;

// Restore the global state of all applicable settings in the Values struct
void RestoreGlobalState(bool is_powered_on);

bool IsConfiguringGlobal();
void SetConfiguringGlobal(bool is_global);


void SetCurrentProgramIsSwitch2(bool is_switch2);
bool CurrentProgramIsSwitch2();
inline bool IsCurrentProgramSwitch2() {
    return CurrentProgramIsSwitch2();
}
inline bool ResolveSwitch2Mode(bool detected_switch2) {
    switch (values.console_hardware_mode.GetValue()) {
    case ConsoleHardwareMode::Switch2Ounce:
        return true;
    case ConsoleHardwareMode::Switch1:
        return false;
    case ConsoleHardwareMode::Auto:
    default:
        return detected_switch2;
    }
}
inline void ResolveNx2CoreCounts(bool is_switch2, u32 sw1_cores, u32 sw2_cores, u32 sw2_game_cores,
                                 u32& out_total, u32& out_game) {
    const auto topo = values.nx2_cpu_topology.GetValue();
    const bool use_sw2 = (topo == Nx2CpuTopology::Switch2_6Core ||
                          topo == Nx2CpuTopology::Switch2_8Core) ||
                         (topo == Nx2CpuTopology::Auto && is_switch2);
    out_total = use_sw2 ? sw2_cores : sw1_cores;
    out_game = (topo == Nx2CpuTopology::Switch2_8Core)
                   ? sw2_cores
                   : (use_sw2 ? sw2_game_cores : sw1_cores);
}
inline bool IsEglantineProgram() {
    if (!CurrentProgramIsSwitch2()) {
        return false;
    }
    return Common::Compat::HasQuirk(GetCurrentProgramID(),
                                    Common::Compat::Quirk::IsEglantineProgram);
}
inline bool IsBananaNativeProgram() {
    return CurrentProgramIsSwitch2() && !IsEglantineProgram();
}
AstcRecompression GetAstcRecompression();
void SetAstcRecompressionOverride(std::optional<AstcRecompression> recompression);

} // namespace Settings
