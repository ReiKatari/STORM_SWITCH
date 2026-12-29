// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#define VMA_IMPLEMENTATION
#include "video_core/vulkan_common/vma.h"

#include <codecvt>
#include <cstdio>
#include <cstring>
#include <condition_variable>
#include <locale>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include "video_core/renderer_vulkan/nxspack.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include <dlfcn.h>
#include <unistd.h>

#include <iostream>
#ifdef ARCHITECTURE_arm64
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <adrenotools/driver.h>
#include <sys/system_properties.h>
#endif

#include <android/api-level.h>
#include <android/native_window_jni.h>
#include <common/fs/fs.h>
#include <core/file_sys/patch_manager.h>
#include <core/file_sys/savedata_factory.h>
#include <core/loader/nro.h>
#include <frontend_common/content_manager.h>
#include <jni.h>

extern "C" {
#include <libavcodec/jni.h>
}

#if defined(YUZU_PGO_INSTRUMENTED)
extern "C" int __llvm_profile_write_file(void) __attribute__((weak));
#endif

#include "common/android/multiplayer/multiplayer.h"
#include "common/android/android_common.h"
#include "common/compat_registry.h"
#include "core/perf_bottleneck.h"
#include "common/android/id_cache.h"
#include "common/dynamic_library.h"
#include "common/fs/fs_util.h"
#include "common/hex_util.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "common/scm_rev.h"
#include "common/scope_exit.h"
#include "common/settings.h"
#include "common/string_util.h"
#include "common/thread.h"
#include "frontend_common/play_time_manager.h"
#include "core/constants.h"
#include "core/core.h"
#include "core/save_state.h"
#include "core/save_state_whitelist.h"
#include "core/cpu_manager.h"
#include "core/crypto/key_manager.h"
#include "core/file_sys/card_image.h"
#include "core/hle/service/game_fix_database.h"
#include "android_config.h"
#include "core/file_sys/content_archive.h"
#include "core/file_sys/control_metadata.h"
#include "core/file_sys/fs_filesystem.h"
#include "core/file_sys/romfs.h"
#include "core/file_sys/nca_metadata.h"
#include "core/file_sys/romfs.h"
#include "core/file_sys/submission_package.h"
#include "core/file_sys/vfs/vfs.h"
#include "core/file_sys/vfs/vfs_real.h"
#include "core/memory/dmnt_cheat_types.h"
#include "core/frontend/applets/cabinet.h"
#include "core/frontend/applets/controller.h"
#include "core/frontend/applets/error.h"
#include "core/frontend/applets/general.h"
#include "core/frontend/applets/mii_edit.h"
#include "core/frontend/applets/profile_select.h"
#include "core/frontend/applets/software_keyboard.h"
#include "core/frontend/applets/web_browser.h"
#include "common/android/applets/web_browser.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/kernel/k_page_table.h"
#include "core/hle/service/am/applet_manager.h"
#include "core/hle/service/am/frontend/applets.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/hle/service/game_fix_database.h"
#include "core/hle/service/set/system_settings_server.h"
#include "core/loader/loader.h"
#include "frontend_common/config.h"
#include "frontend_common/firmware_manager.h"
#ifdef ENABLE_UPDATE_CHECKER
#include "frontend_common/update_checker.h"
#endif
#include "hid_core/frontend/emulated_controller.h"
#include "hid_core/hid_core.h"
#include "hid_core/hid_types.h"
#include "input_common/drivers/virtual_amiibo.h"
#include "jni/native.h"
#include "video_core/frame_gen/lossless_dll.h"
#include "video_core/renderer_base.h"
#include "video_core/renderer_vulkan/renderer_vulkan.h"
#include "video_core/capture.h"
#include "video_core/textures/decoders.h"
#include "video_core/vulkan_common/vulkan_instance.h"
#include "video_core/vulkan_common/vulkan_surface.h"
#include "video_core/shader_notify.h"
#include "network/announce_multiplayer_session.h"

#define jconst [[maybe_unused]] const auto
#define jauto [[maybe_unused]] auto

static EmulationSession s_instance;

//Abdroid Multiplayer which can be initialized with parameters
std::unique_ptr<AndroidMultiplayer> multiplayer{nullptr};
std::shared_ptr<Core::AnnounceMultiplayerSession> announce_multiplayer_session;

//Power Status default values
std::atomic<int> g_battery_percentage = {100};
std::atomic<bool> g_is_charging = {false};
std::atomic<bool> g_has_battery = {true};

// playtime
std::unique_ptr<PlayTime::PlayTimeManager> play_time_manager;

EmulationSession::EmulationSession() {
    m_vfs = std::make_shared<FileSys::RealVfsFilesystem>();
    m_system.SetFilesystem(m_vfs);
}

EmulationSession& EmulationSession::GetInstance() {
    return s_instance;
}

const Core::System& EmulationSession::System() const {
    return m_system;
}

Core::System& EmulationSession::System() {
    return m_system;
}

static std::recursive_mutex s_session_fs_mutex;

FileSys::ManualContentProvider* EmulationSession::GetContentProvider() {
    std::scoped_lock lock{s_session_fs_mutex};
    if (!m_manual_provider) {
        m_manual_provider = std::make_unique<FileSys::ManualContentProvider>();
        m_system.SetFilesystem(m_vfs);
        m_system.RegisterContentProvider(FileSys::ContentProviderUnionSlot::FrontendManual,
                                         m_manual_provider.get());
    }
    return m_manual_provider.get();
}

InputCommon::InputSubsystem& EmulationSession::GetInputSubsystem() {
    return m_input_subsystem;
}

const EmuWindow_Android& EmulationSession::Window() const {
    return *m_window;
}

EmuWindow_Android& EmulationSession::Window() {
    return *m_window;
}

ANativeWindow* EmulationSession::NativeWindow() const {
    return m_native_window;
}

void EmulationSession::SetNativeWindow(ANativeWindow* native_window) {
    if (m_native_window == native_window) {
        if (native_window != nullptr) {
            ANativeWindow_release(native_window);
        }
        return;
    }
    if (m_native_window != nullptr) {
        ANativeWindow_release(m_native_window);
    }
    m_native_window = native_window;
}

#ifdef ARCHITECTURE_arm64
[[maybe_unused]] static bool CheckKgslPresent() {
    constexpr auto KgslPath{"/dev/kgsl-3d0"};
    return access(KgslPath, F_OK) == 0;
}

[[maybe_unused]] static bool CheckMaliPresent() {
    return access("/dev/mali0", F_OK) == 0 || access("/dev/panfrost", F_OK) == 0 ||
           access("/dev/panthor", F_OK) == 0;
}

[[maybe_unused]] bool SupportsCustomDriver() {
    return android_get_device_api_level() >= 28 && (CheckKgslPresent() || CheckMaliPresent());
}
#endif

[[maybe_unused]] static void UpdateCustomDriverDisplayNameFromMeta(const std::string& custom_driver_dir) {
    if (custom_driver_dir.empty()) {
        Vulkan::SetCustomDriverDisplayName("");
        return;
    }
    std::string safe_dir = custom_driver_dir;
    if (!safe_dir.empty() && safe_dir.back() != '/') {
        safe_dir.push_back('/');
    }
    std::ifstream meta_file(safe_dir + "meta.json");
    if (!meta_file.is_open()) {
        Vulkan::SetCustomDriverDisplayName("");
        return;
    }
    std::string content((std::istreambuf_iterator<char>(meta_file)),
                        std::istreambuf_iterator<char>());
    auto extract_string_value = [](const std::string& json, const std::string& key) -> std::string {
        const std::string search = "\"" + key + "\"";
        size_t pos = json.find(search);
        if (pos == std::string::npos) return "";
        pos = json.find(':', pos + search.size());
        if (pos == std::string::npos) return "";
        pos = json.find('\"', pos + 1);
        if (pos == std::string::npos) return "";
        size_t end_pos = json.find('\"', pos + 1);
        if (end_pos == std::string::npos) return "";
        return json.substr(pos + 1, end_pos - (pos + 1));
    };

    std::string name = extract_string_value(content, "name");
    std::string version = extract_string_value(content, "driverVersion");
    if (version.empty()) {
        version = extract_string_value(content, "version");
    }

    if (name.starts_with("Vulkan ")) {
        name = name.substr(7);
    }

    std::string display_name;
    if (name == "STORM DRIVER") {
        if (!version.empty() && name.find(version) == std::string::npos) {
            display_name = name + " " + version;
        } else {
            display_name = name;
        }
    } else if (!name.empty()) {
        if (!version.empty() && name.find(version) == std::string::npos) {
            display_name = name + " " + version;
        } else {
            display_name = name;
        }
    } else if (!version.empty()) {
        display_name = "STORM DRIVER " + version;
    }

    Vulkan::SetCustomDriverDisplayName(display_name);
}

void EmulationSession::InitializeGpuDriver(const std::string& hook_lib_dir,
                                           const std::string& custom_driver_dir,
                                           const std::string& custom_driver_name,
                                           const std::string& file_redirect_dir) {
#ifdef ARCHITECTURE_arm64
    void* handle{};
    const char* file_redirect_dir_{};
    int featureFlags{};

    std::string safe_custom_driver_dir = custom_driver_dir;
    if (!safe_custom_driver_dir.empty() && safe_custom_driver_dir.back() != '/') {
        safe_custom_driver_dir.push_back('/');
    }
    Vulkan::SetCustomDriverDisplayName("");
    unsetenv("STORM_DRIVER_INFLIGHT_PATH");
    unsetenv("STORM_DRIVER_DIR");
    bool custom_driver_loaded = false;
    const std::string blacklisted_path =
        safe_custom_driver_dir.empty() ? std::string{} : (safe_custom_driver_dir + ".driver_blacklisted");
    const std::string dlopen_inflight_path =
        safe_custom_driver_dir.empty() ? std::string{} : (safe_custom_driver_dir + ".driver_inflight_dlopen");
    std::string safe_hook_lib_dir = hook_lib_dir;
    if (!safe_hook_lib_dir.empty() && safe_hook_lib_dir.back() != '/') {
        safe_hook_lib_dir.push_back('/');
    }
    std::string safe_file_redirect_dir = file_redirect_dir;
    if (!safe_file_redirect_dir.empty() && safe_file_redirect_dir.back() != '/') {
        safe_file_redirect_dir.push_back('/');
    }
    std::string effective_custom_driver_name = custom_driver_name;

    std::string gpu_model;
    {
        std::ifstream f("/sys/class/kgsl/kgsl-3d0/gpu_model");
        if (f.is_open()) {
            std::getline(f, gpu_model);
            while (!gpu_model.empty() && (std::isspace(static_cast<unsigned char>(gpu_model.back())) ||
                                          gpu_model.back() == '\r' || gpu_model.back() == '\n' ||
                                          gpu_model.back() == '\0')) {
                gpu_model.pop_back();
            }
            size_t start = 0;
            while (start < gpu_model.size() && std::isspace(static_cast<unsigned char>(gpu_model[start]))) {
                start++;
            }
            if (start > 0) {
                gpu_model = gpu_model.substr(start);
            }
        }
    }

    auto is_driver_malisx2 = [&]() -> bool {
        const std::string ln = Common::ToLower(effective_custom_driver_name);
        const std::string ld = Common::ToLower(safe_custom_driver_dir);
        if (ln.find("malisx2") != std::string::npos || ld.find("malisx2") != std::string::npos) {
            return true;
        }
        if (!safe_custom_driver_dir.empty()) {
            std::ifstream mf(safe_custom_driver_dir + "meta.json");
            if (mf.is_open()) {
                std::string meta_txt((std::istreambuf_iterator<char>(mf)), std::istreambuf_iterator<char>());
                if (Common::ToLower(meta_txt).find("malisx2") != std::string::npos) {
                    return true;
                }
            }
        }
        return false;
    };

    auto apply_crash_guards = [&]() {
        if (!effective_custom_driver_name.empty() && !blacklisted_path.empty() &&
            access(blacklisted_path.c_str(), R_OK) == 0) {
            std::ifstream bf(blacklisted_path);
            std::string bl_content((std::istreambuf_iterator<char>(bf)), std::istreambuf_iterator<char>());
            if (bl_content.find(effective_custom_driver_name) != std::string::npos ||
                bl_content == "crashed_custom_driver") {
                LOG_WARNING(Frontend, "[GpuDriver] Skipping blacklisted custom driver '{}'",
                            effective_custom_driver_name);
                effective_custom_driver_name.clear();
            }
        }
        if (!effective_custom_driver_name.empty() && !dlopen_inflight_path.empty() &&
            access(dlopen_inflight_path.c_str(), F_OK) == 0) {
            LOG_ERROR(Frontend,
                      "[GpuDriver] Detected prior native crash while loading '{}'; blacklisting and "
                      "falling back to System Vulkan",
                      effective_custom_driver_name);
            if (!blacklisted_path.empty()) {
                std::ofstream bf(blacklisted_path, std::ios::app);
                bf << effective_custom_driver_name << "\n";
            }
            std::remove(dlopen_inflight_path.c_str());
            effective_custom_driver_name.clear();
        }
    };

    const bool is_malisx2_driver = is_driver_malisx2();
    const std::string lower_custom_name = Common::ToLower(effective_custom_driver_name);
    const std::string lower_custom_dir = Common::ToLower(safe_custom_driver_dir);
    const bool is_panvk_driver = !is_malisx2_driver && (
                                 lower_custom_name.find("panvk") != std::string::npos ||
                                 lower_custom_name.find("panfrost") != std::string::npos ||
                                 lower_custom_dir.find("panvk") != std::string::npos ||
                                 lower_custom_dir.find("panfrost") != std::string::npos);

    const bool is_adreno_kgsl = android_get_device_api_level() >= 28 && CheckKgslPresent();
    // Adreno hardware (KGSL) custom driver loading via adrenotools
    if (is_adreno_kgsl) {
        // Never attempt to load a Mali-only driver (malisx2/PanVK) on Adreno hardware
        if (is_malisx2_driver || is_panvk_driver) {
            LOG_WARNING(Frontend, "[GpuDriver] Skipping Mali-only custom driver '{}' on Adreno GPU",
                        effective_custom_driver_name);
            effective_custom_driver_name.clear();
        }

        // Enable driver file redirection whenever file_redirect_dir is provided
        if (!safe_file_redirect_dir.empty()) {
            featureFlags |= ADRENOTOOLS_DRIVER_FILE_REDIRECT;
            file_redirect_dir_ = safe_file_redirect_dir.c_str();
        }

        if (!safe_custom_driver_dir.empty() && !effective_custom_driver_name.empty()) {
            bool is_gen8 = false;
            static const char* const gen8_subs[] = {"810", "812", "825", "829", "830", "840", "845", "850"};
            for (const auto* sub : gen8_subs) {
                if (gpu_model.find(sub) != std::string::npos) {
                    is_gen8 = true;
                    break;
                }
            }
            if (gpu_model.starts_with("Adreno8") || gpu_model.starts_with("Adreno (TM) 8")) {
                is_gen8 = true;
            }

            if (is_gen8 && access((safe_custom_driver_dir + "vulkan.adreno_gen8.so").c_str(), R_OK) == 0) {
                effective_custom_driver_name = "vulkan.adreno_gen8.so";
            } else if (is_gen8) {
                LOG_INFO(Frontend, "Adreno Gen8 detected without dedicated vulkan.adreno_gen8.so; falling back to system Vulkan");
                effective_custom_driver_name.clear();
            } else if ((gpu_model.find("Adreno6") != std::string::npos ||
                        gpu_model.find("Adreno7") != std::string::npos ||
                        gpu_model.find("Adreno (TM) 6") != std::string::npos ||
                        gpu_model.find("Adreno (TM) 7") != std::string::npos) &&
                       access((safe_custom_driver_dir + "vulkan.adreno_a7xx.so").c_str(), R_OK) == 0) {
                effective_custom_driver_name = "vulkan.adreno_a7xx.so";
            } else if (access((safe_custom_driver_dir + effective_custom_driver_name).c_str(), R_OK) != 0) {
                if (access((safe_custom_driver_dir + "vulkan.freedreno.so").c_str(), R_OK) == 0) {
                    effective_custom_driver_name = "vulkan.freedreno.so";
                } else if (access((safe_custom_driver_dir + "libvulkan_freedreno.so").c_str(), R_OK) == 0) {
                    effective_custom_driver_name = "libvulkan_freedreno.so";
                }
            }
        }

        apply_crash_guards();

        // Try to load a custom driver.
        if (!effective_custom_driver_name.empty()) {
            if (!dlopen_inflight_path.empty()) {
                std::ofstream df(dlopen_inflight_path, std::ios::trunc);
                df << effective_custom_driver_name << "\n";
                df.flush();
            }
            handle = adrenotools_open_libvulkan(
                RTLD_NOW, featureFlags | ADRENOTOOLS_DRIVER_CUSTOM, nullptr,
                safe_hook_lib_dir.empty() ? nullptr : safe_hook_lib_dir.c_str(),
                safe_custom_driver_dir.c_str(), effective_custom_driver_name.c_str(),
                file_redirect_dir_, nullptr);
            if (!dlopen_inflight_path.empty()) {
                std::remove(dlopen_inflight_path.c_str());
            }
            if (handle) {
                custom_driver_loaded = true;
            }
        }

        // Try to load the system driver via adrenotools.
        if (!handle && !safe_hook_lib_dir.empty()) {
            handle = adrenotools_open_libvulkan(
                RTLD_NOW, featureFlags, nullptr, safe_hook_lib_dir.c_str(),
                nullptr, nullptr, file_redirect_dir_, nullptr);
            custom_driver_loaded = false;
        }

        LOG_INFO(Frontend, "[GpuDriver] adrenotools_open_libvulkan dir='{}' lib='{}' gpu='{}' custom={} -> {}",
                 safe_custom_driver_dir, effective_custom_driver_name, gpu_model, custom_driver_loaded,
                 handle ? "SUCCESS" : "FAILED (fallback to system Vulkan)");
    } else if (!effective_custom_driver_name.empty() && !safe_custom_driver_dir.empty()) {
        // Non-KGSL hardware (Arm Mali / Immortalis): load custom Vulkan HAL drivers (malisx2, PanVK)
        // via adrenotools namespace hook WITHOUT FILE_REDIRECT or KGSL flags so Android's libvulkan.so
        // opens the custom HAL module (HMI symbol) and manages WSI swapchains cleanly.
        if (is_malisx2_driver) {
            unsetenv("PAN_I_WANT_A_BROKEN_VULKAN_DRIVER");
            unsetenv("PAN_MESA_DEBUG");
            unsetenv("MESA_NO_ERROR");
            if (android_get_device_api_level() < 29) {
                LOG_WARNING(Frontend, "[GpuDriver] malisx2 requires Android 10 (API 29+), current API={}; using system Vulkan",
                            android_get_device_api_level());
                effective_custom_driver_name.clear();
            } else if (access("/dev/mali0", F_OK) != 0) {
                LOG_WARNING(Frontend, "[GpuDriver] malisx2 requires Arm Mali kbase (/dev/mali0); device node missing, using system Vulkan");
                effective_custom_driver_name.clear();
            }
        } else if (is_panvk_driver) {
            setenv("PAN_I_WANT_A_BROKEN_VULKAN_DRIVER", "1", 1);
            setenv("MESA_NO_ERROR", "1", 1);
            LOG_INFO(Frontend, "Exported PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1 and MESA_NO_ERROR=1 for PanVK");
        }

        apply_crash_guards();

        if (!effective_custom_driver_name.empty() && !safe_hook_lib_dir.empty() &&
            access((safe_custom_driver_dir + effective_custom_driver_name).c_str(), R_OK) == 0) {
            if (!dlopen_inflight_path.empty()) {
                std::ofstream df(dlopen_inflight_path, std::ios::trunc);
                df << effective_custom_driver_name << "\n";
                df.flush();
            }
            handle = adrenotools_open_libvulkan(
                RTLD_NOW, ADRENOTOOLS_DRIVER_CUSTOM, safe_custom_driver_dir.c_str(),
                safe_hook_lib_dir.c_str(), safe_custom_driver_dir.c_str(),
                effective_custom_driver_name.c_str(), nullptr, nullptr);
            if (!dlopen_inflight_path.empty()) {
                std::remove(dlopen_inflight_path.c_str());
            }
            if (handle) {
                custom_driver_loaded = true;
                LOG_INFO(Frontend, "[GpuDriver] Loaded Mali custom Vulkan HAL driver via adrenotools: {}{} (malisx2={})",
                         safe_custom_driver_dir, effective_custom_driver_name, is_malisx2_driver);
            } else {
                LOG_WARNING(Frontend, "[GpuDriver] adrenotools HAL hook failed for {}{}; trying direct dlopen fallback",
                            safe_custom_driver_dir, effective_custom_driver_name);
            }
        }
    }

    // Fallback: load standalone non-HAL custom driver directly via dlopen (must export vkGetInstanceProcAddr)
    if (!handle && !effective_custom_driver_name.empty() && !safe_custom_driver_dir.empty() && !is_malisx2_driver) {
        std::string full_custom_driver_path = safe_custom_driver_dir + effective_custom_driver_name;
        if (access(full_custom_driver_path.c_str(), R_OK) == 0) {
            if (!dlopen_inflight_path.empty()) {
                std::ofstream df(dlopen_inflight_path, std::ios::trunc);
                df << effective_custom_driver_name << "\n";
                df.flush();
            }
            handle = dlopen(full_custom_driver_path.c_str(), RTLD_NOW | RTLD_LOCAL);
            if (!dlopen_inflight_path.empty()) {
                std::remove(dlopen_inflight_path.c_str());
            }
            if (handle) {
                custom_driver_loaded = true;
                LOG_INFO(Frontend, "Loaded custom Vulkan driver directly via dlopen: {}", full_custom_driver_path);
            }
        }
    }

    // Validate driver handle exports Vulkan entrypoint; drop invalid/incompatible driver so system fallback engages cleanly
    if (handle && !dlsym(handle, "vkGetInstanceProcAddr")) {
        LOG_WARNING(Frontend, "Custom or hooked driver does not export vkGetInstanceProcAddr, falling back to system libvulkan.so");
        dlclose(handle);
        handle = nullptr;
        custom_driver_loaded = false;
    }

    // Direct system libvulkan.so loader for Mali/Dimensity/Exynos/Tensor and fallback
    if (!handle) {
        custom_driver_loaded = false;
        handle = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
        if (!handle) {
            handle = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
        }
        if (handle) {
            LOG_INFO(Frontend, "Loaded native system libvulkan.so via direct dlopen");
        } else {
            LOG_CRITICAL(Frontend, "Failed to dlopen libvulkan.so: {}", dlerror());
        }
    }

    if (custom_driver_loaded && handle != nullptr) {
        UpdateCustomDriverDisplayNameFromMeta(safe_custom_driver_dir);
        std::string drirc_dir = safe_custom_driver_dir;
        if (!drirc_dir.empty() && drirc_dir.back() == '/') {
            drirc_dir.pop_back();
        }
        if (!is_malisx2_driver && !drirc_dir.empty() &&
            (access((safe_custom_driver_dir + "00-storm.conf").c_str(), R_OK) == 0 ||
             access((safe_custom_driver_dir + "drirc").c_str(), R_OK) == 0)) {
            setenv("DRIRC_CONFIGDIR", drirc_dir.c_str(), 1);
            setenv("MESA_DRIRC_DIR", drirc_dir.c_str(), 1);
        }
        setenv("STORM_DRIVER_DIR", safe_custom_driver_dir.c_str(), 1);
    } else {
        Vulkan::SetCustomDriverDisplayName("");
        unsetenv("STORM_DRIVER_INFLIGHT_PATH");
        unsetenv("STORM_DRIVER_DIR");
        unsetenv("DRIRC_CONFIGDIR");
        unsetenv("MESA_DRIRC_DIR");
        unsetenv("MESA_DRIRC_FILE");
        unsetenv("TU_DEBUG");
        unsetenv("IR3_SHADER_DEBUG");
        unsetenv("FD_DEV_FEATURES");
        if (!safe_custom_driver_dir.empty()) {
            std::remove((safe_custom_driver_dir + ".driver_inflight").c_str());
            std::remove((safe_custom_driver_dir + ".driver_inflight_vkinit").c_str());
        }
    }

    m_vulkan_library = std::make_shared<Common::DynamicLibrary>(handle);
#endif
}

bool EmulationSession::IsRunning() const {
    return m_is_running;
}

bool EmulationSession::IsPaused() const {
    return m_is_running && m_is_paused;
}

const Core::PerfStatsResults& EmulationSession::PerfStats() {
    m_perf_stats = m_system.GetAndResetPerfStats();
    return m_perf_stats;
}

int EmulationSession::ShadersBuilding() {
    auto& shader_notify = m_system.GPU().ShaderNotify();
    m_shaders_building = shader_notify.ShadersBuilding();
    return m_shaders_building;
}

void EmulationSession::OnSurfaceChanged(ANativeWindow* surface, u32 width, u32 height) {
    std::scoped_lock lock{m_mutex};
    SetNativeWindow(surface);
    if (width > 0 && height > 0) {
        m_surface_width = width;
        m_surface_height = height;
    }
    if (!IsRunning() || !m_window) {
        return;
    }
    m_window->OnSurfaceChanged(m_native_window, m_surface_width, m_surface_height);
}

void EmulationSession::SurfaceChanged() {
    std::scoped_lock lock{m_mutex};
    if (!IsRunning() || !m_window) {
        return;
    }
    m_window->OnSurfaceChanged(m_native_window, m_surface_width, m_surface_height);
}

void EmulationSession::ConfigureFilesystemProviderWithFile(const FileSys::VirtualFile& file,
                                                             Loader::AppLoader* preloaded_loader,
                                                             const std::string& filepath) {
    try {
        if (!file || file->GetSize() == 0) return;
        auto* manual_provider = GetContentProvider();
        if (!manual_provider) return;
        const auto extension =
            Common::ToLower(std::string(Common::FS::GetExtensionFromFilename(file->GetName())));
        if (extension != "edenpack" && extension != "epk" && manual_provider->AddEntriesFromContainer(file)) {
            return;
        }
        std::unique_ptr<Loader::AppLoader> owned_loader;
        Loader::AppLoader* loader = preloaded_loader;
        if (!loader) {
            owned_loader = Loader::GetLoader(m_system, file);
            loader = owned_loader.get();
        }
        if (!loader) return;
        const auto file_type = loader->GetFileType();
        if (file_type == Loader::FileType::Unknown || file_type == Loader::FileType::Error) return;
        u64 program_id = 0;
        if (loader->ReadProgramId(program_id) == Loader::ResultStatus::Success && file_type == Loader::FileType::NCA) {
            manual_provider->AddEntry(FileSys::TitleType::Application,
                                      FileSys::GetCRTypeFromNCAType(FileSys::NCA{file}.GetType()),
                                      program_id, file);
        }
    } catch (const std::exception& e) {
        LOG_WARNING(Frontend, "Failed to configure filesystem provider for {}: {}", filepath, e.what());
    } catch (...) {
        LOG_WARNING(Frontend, "Failed to configure filesystem provider for {} with unknown error", filepath);
    }
}

void EmulationSession::ConfigureFilesystemProvider(const std::string& filepath) {
    ConfigureFilesystemProviderWithFile(
        m_system.GetFilesystem()->OpenFile(filepath, FileSys::OpenMode::Read), nullptr, filepath);
}

void EmulationSession::ConfigureFilesystemProviderFromGameFolder(const std::string& filepath) {
    if (!Settings::values.ext_content_from_game_dirs.GetValue()) {
        return;
    }
    ConfigureFilesystemProvider(filepath);
}

void EmulationSession::InitializeSystem(bool reload) {
    if (!reload) {
        // Initialize logging system
        Common::Log::Initialize();
        Common::Log::SetColorConsoleBackendEnabled(true);
        Common::Log::SetFileBackendEnabled(true);
        Common::Log::Start();

        m_input_subsystem.Initialize();
    }

    // Initialize filesystem.
    std::scoped_lock lock{s_session_fs_mutex};
    m_system.SetFilesystem(m_vfs);
    m_system.GetUserChannel().clear();
    // Keep existing ContentProvider instances alive across reloads: background metadata queries may
    // hold raw pointers or references obtained outside s_session_fs_mutex. ClearAllEntries() is
    // internally synchronized by entries_mutex, avoiding use-after-free on provider replacement.
    if (!m_manual_provider) {
        m_manual_provider = std::make_unique<FileSys::ManualContentProvider>();
    } else if (reload) {
        m_manual_provider->ClearAllEntries();
    }
    auto& union_provider = m_system.GetContentProviderUnion();
    if (union_provider.GetSlotProvider(FileSys::ContentProviderUnionSlot::FrontendManual) !=
        m_manual_provider.get()) {
        m_system.RegisterContentProvider(FileSys::ContentProviderUnionSlot::FrontendManual,
                                         m_manual_provider.get());
    }
    m_system.GetFileSystemController().CreateFactories(*m_vfs);
}

void EmulationSession::SetAppletId(int applet_id) {
    m_applet_id = applet_id;
    m_system.GetFrontendAppletHolder().SetCurrentAppletId(
        static_cast<Service::AM::AppletId>(m_applet_id));
}

static void ApplyGameSpecificSafetyOverrides(u64 title_id, u64 host_ram_bytes,
                                              std::string_view hint_text = {}) {
    const u64 effective_tid =
        title_id != 0 ? title_id : Common::Compat::ExtractBaseTitleIdFromHint(hint_text);
    std::string lower_hint{hint_text};
    std::transform(lower_hint.begin(), lower_hint.end(), lower_hint.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const bool is_wonder_match =
        Common::Compat::HasQuirk(effective_tid, Common::Compat::Quirk::SafetyOverrideWonder) ||
        (lower_hint.find("wonder") != std::string::npos &&
         lower_hint.find("mario") != std::string::npos &&
         lower_hint.find("0400") == std::string::npos &&
         lower_hint.find("ns2") == std::string::npos);

    if (effective_tid == 0 && !is_wonder_match) return;

    // 1) Super Mario Bros. Wonder Golden 60 FPS Lunchpack Matrix
    if (is_wonder_match) {
        Settings::values.memory_layout_mode.SetGlobal(false);
        Settings::values.memory_layout_mode.SetValue(Settings::MemoryLayout::Memory_4Gb);
        Settings::values.gpu_accuracy.SetGlobal(false);
        Settings::values.gpu_accuracy.SetValue(Settings::GpuAccuracy::Normal);
        Settings::values.use_asynchronous_shaders.SetGlobal(false);
        Settings::values.use_asynchronous_shaders.SetValue(false);
        Settings::values.barrier_feedback_loops.SetGlobal(false);
        Settings::values.barrier_feedback_loops.SetValue(true);
        Settings::values.early_release_fences.SetGlobal(false);
        Settings::values.early_release_fences.SetValue(false);
        Settings::values.use_reactive_flushing.SetGlobal(false);
        Settings::values.use_reactive_flushing.SetValue(false);
        Settings::values.use_fast_gpu_time.SetGlobal(false);
        Settings::values.use_fast_gpu_time.SetValue(true);
        Settings::values.astc_recompression.SetGlobal(false);
        Settings::values.astc_recompression.SetValue(Settings::AstcRecompression::Uncompressed);
        Settings::values.drs_resolution_lock.SetGlobal(false);
        Settings::values.drs_resolution_lock.SetValue(false);
        Settings::values.enable_frame_skipping.SetGlobal(false);
        Settings::values.enable_frame_skipping.SetValue(false);
        Settings::values.vram_budget_governor.SetGlobal(false);
        Settings::values.vram_budget_governor.SetValue(false);
        Settings::values.dynamic_performance_scaler.SetGlobal(false);
        Settings::values.dynamic_performance_scaler.SetValue(false);
        Settings::values.smart_shader_throttle.SetGlobal(false);
        Settings::values.smart_shader_throttle.SetValue(false);
        Settings::values.use_video_framerate.SetGlobal(false);
        Settings::values.use_video_framerate.SetValue(false);
        Settings::values.enable_gpu_buffer_readback.SetGlobal(false);
        Settings::values.enable_gpu_buffer_readback.SetValue(false);
        Settings::values.cpuopt_ignore_memory_aborts.SetGlobal(false);
        Settings::values.cpuopt_ignore_memory_aborts.SetValue(true);
        LOG_INFO(Frontend, "Guaranteed Super Mario Bros. Wonder Golden Matrix (4GB, Normal GPU, Async Shaders OFF, Barrier Feedback ON, Early Fences OFF, Fast GPU Time ON)");
    }

    // 2) Diablo II: Resurrected
    if (Common::Compat::HasQuirk(effective_tid, Common::Compat::Quirk::SafetyOverrideD2R)) {
        auto force_d2r = [](auto& setting, auto val) {
            setting.SetGlobal(false);
            setting.SetValue(val);
        };
        force_d2r(Settings::values.memory_layout_mode, Settings::MemoryLayout::Memory_6Gb);
        force_d2r(Settings::values.gpu_accuracy, Settings::GpuAccuracy::Normal);
        force_d2r(Settings::values.dyna_state, Settings::ExtendedDynamicState::EDS1);
        force_d2r(Settings::values.fix_bloom_effects, false);
        force_d2r(Settings::values.use_asynchronous_shaders, false);
        force_d2r(Settings::values.async_presentation, true);
        force_d2r(Settings::values.use_vulkan_driver_pipeline_cache, true);
        force_d2r(Settings::values.use_reactive_flushing, true);
        force_d2r(Settings::values.use_fast_gpu_time, true);
        force_d2r(Settings::values.vram_budget_governor, false);
        force_d2r(Settings::values.vram_garbage_collection, false);
        force_d2r(Settings::values.early_release_fences, false);
        force_d2r(Settings::values.enable_frame_skipping, false);
        force_d2r(Settings::values.barrier_feedback_loops, true);
        force_d2r(Settings::values.airplane_mode, true);
        force_d2r(Settings::values.sync_memory_operations, true);
        force_d2r(Settings::values.enable_gpu_buffer_readback, false);
        force_d2r(Settings::values.disable_buffer_reorder, true);
        force_d2r(Settings::values.dma_accuracy, Settings::DmaAccuracy::Normal);
        LOG_INFO(Frontend, "Guaranteed Diablo II: Resurrected fast & glyph-safe overrides (6GB DRAM, GPU Normal, EDS1, DMA Normal, SyncMem/ReactiveFlush/VkPipelineCache/FastGpuTime/FeedbackLoops ON, AsyncShaders/EarlyFences/VRAM_GC/Readback OFF)");
    }

    // 3) Unravel Two
    if (Common::Compat::HasQuirk(effective_tid, Common::Compat::Quirk::SafetyOverrideUnravel2)) {
        Settings::values.early_release_fences.SetGlobal(false);
        Settings::values.early_release_fences.SetValue(false);
        Settings::values.use_fast_gpu_time.SetGlobal(false);
        Settings::values.use_fast_gpu_time.SetValue(false);
        Settings::values.cpuopt_ignore_memory_aborts.SetGlobal(false);
        Settings::values.cpuopt_ignore_memory_aborts.SetValue(true);
        LOG_INFO(Frontend, "Guaranteed Unravel Two safety overrides (GPU/MediaCodec NVDEC preserved, fences & fast_gpu_time disabled, ignore aborts)");
    }

    // 4) Switch 2 games
    if (Common::IsSwitch2TitleId(title_id) || Settings::IsCurrentProgramSwitch2()) {
        Settings::values.cpuopt_ignore_memory_aborts.SetGlobal(false);
        Settings::values.cpuopt_ignore_memory_aborts.SetValue(true);
        LOG_INFO(Frontend, "Guaranteed Switch 2 safety overrides (ignore memory aborts for PAuth)");
    }

    // 5) Mario + Rabbids: Kingdom Battle
    if (Common::Compat::HasQuirk(effective_tid, Common::Compat::Quirk::SafetyOverrideMrKb)) {
        auto force_mr = [](auto& setting, auto val) {
            setting.SetGlobal(false);
            setting.SetValue(val);
        };
        force_mr(Settings::values.memory_layout_mode, Settings::MemoryLayout::Memory_4Gb);
        force_mr(Settings::values.fix_bloom_effects, true);
        force_mr(Settings::values.airplane_mode, true);
        force_mr(Settings::values.enable_gpu_buffer_readback, true);
        force_mr(Settings::values.sync_memory_operations, true);
        force_mr(Settings::values.gpu_accuracy, Settings::GpuAccuracy::High);
        force_mr(Settings::values.dma_accuracy, Settings::DmaAccuracy::Safe);
        force_mr(Settings::values.use_asynchronous_shaders, false);
        force_mr(Settings::values.async_presentation, false);
        force_mr(Settings::values.use_fast_gpu_time, false);
        force_mr(Settings::values.barrier_feedback_loops, true);
        force_mr(Settings::values.use_reactive_flushing, true);
        force_mr(Settings::values.vram_garbage_collection, true);
        force_mr(Settings::values.vram_budget_governor, true);
        force_mr(Settings::values.early_release_fences, false);
        LOG_INFO(Frontend, "Guaranteed Mario + Rabbids: Kingdom Battle overrides (4GB DRAM, FixBloom ON, Airplane ON, GPU High, DMA Safe, AsyncShaders/AsyncPresent OFF, Readback/Sync ON)");
    }

    // 5b) Mario + Rabbids: Sparks of Hope
    if (Common::Compat::HasQuirk(effective_tid, Common::Compat::Quirk::SafetyOverrideMrSoh)) {
        auto force_soh = [](auto& setting, auto val) {
            setting.SetGlobal(false);
            setting.SetValue(val);
        };
        force_soh(Settings::values.memory_layout_mode, Settings::MemoryLayout::Memory_4Gb);
        force_soh(Settings::values.fix_bloom_effects, true);
        force_soh(Settings::values.airplane_mode, true);
        force_soh(Settings::values.enable_gpu_buffer_readback, true);
        force_soh(Settings::values.sync_memory_operations, true);
        force_soh(Settings::values.gpu_accuracy, Settings::GpuAccuracy::High);
        force_soh(Settings::values.dma_accuracy, Settings::DmaAccuracy::Safe);
        force_soh(Settings::values.nvdec_emulation, Settings::NvdecEmulation::Cpu);
        force_soh(Settings::values.use_asynchronous_shaders, false);
        force_soh(Settings::values.async_presentation, false);
        force_soh(Settings::values.use_fast_gpu_time, false);
        force_soh(Settings::values.barrier_feedback_loops, true);
        force_soh(Settings::values.use_reactive_flushing, true);
        force_soh(Settings::values.vram_garbage_collection, false);
        force_soh(Settings::values.vram_budget_governor, false);
        force_soh(Settings::values.early_release_fences, false);
        force_soh(Settings::values.enable_frame_skipping, false);
        force_soh(Settings::values.smart_shader_throttle, false);
        LOG_INFO(Frontend, "Guaranteed Mario + Rabbids: Sparks of Hope Snowdrop overrides (4GB DRAM, FixBloom ON, Airplane ON, GPU High, DMA Safe, Async OFF, Readback/Sync ON)");
    }

    // 6) Absolum
    if (Common::Compat::HasQuirk(effective_tid, Common::Compat::Quirk::SafetyOverrideAbsolum)) {
        auto force_abs = [](auto& setting, auto val) {
            setting.SetGlobal(false);
            setting.SetValue(val);
        };
        force_abs(Settings::values.memory_layout_mode, Settings::MemoryLayout::Memory_4Gb);
        force_abs(Settings::values.gpu_accuracy, Settings::GpuAccuracy::High);
        force_abs(Settings::values.fix_bloom_effects, true);
        force_abs(Settings::values.nvdec_emulation, Settings::NvdecEmulation::Gpu);
        force_abs(Settings::values.async_presentation, false);
        force_abs(Settings::values.use_asynchronous_shaders, true);
        force_abs(Settings::values.use_fast_gpu_time, false);
        force_abs(Settings::values.enable_gpu_buffer_readback, true);
        force_abs(Settings::values.sync_memory_operations, true);
        force_abs(Settings::values.use_reactive_flushing, true);
        force_abs(Settings::values.barrier_feedback_loops, true);
        force_abs(Settings::values.vram_garbage_collection, true);
        force_abs(Settings::values.vram_budget_governor, true);
        force_abs(Settings::values.early_release_fences, false);
        force_abs(Settings::values.dma_accuracy, Settings::DmaAccuracy::Safe);
        force_abs(Settings::values.airplane_mode, true);
        LOG_INFO(Frontend, "Guaranteed Absolum golden overrides (4GB DRAM, GPU High, FixBloom ON, NVDEC GPU, AsyncPresent & FastGpuTime OFF, DMA Safe, Readback/Sync ON)");
    }
}

Core::SystemResultStatus EmulationSession::InitializeEmulation(const std::string& filepath,
                                                               const std::size_t program_index,
                                                               const bool frontend_initiated,
                                                               u64 cached_program_id,
                                                               std::string cached_title) {
    std::scoped_lock lock(m_mutex);
    if (!m_native_window) {
        LOG_CRITICAL(Frontend, "InitializeEmulation aborted: m_native_window is null!");
        return Core::SystemResultStatus::ErrorVideoCore;
    }
    if (!m_vulkan_library) {
        LOG_CRITICAL(Frontend, "InitializeEmulation aborted: m_vulkan_library is null!");
        return Core::SystemResultStatus::ErrorVideoCore;
    }

    // Create the render window.
    m_window = std::make_unique<EmuWindow_Android>(m_native_window, m_vulkan_library);

    // Initialize system.
    jauto android_keyboard = std::make_unique<Common::Android::SoftwareKeyboard::AndroidKeyboard>();
    jauto android_webapplet = std::make_unique<Common::Android::WebBrowser::AndroidWebBrowser>();
    m_software_keyboard = android_keyboard.get();
    Settings::RestoreGlobalState(false);
    if (per_game_config != nullptr) {
        per_game_config->ReloadAllValues();
    }
    u64 early_title_id = cached_program_id;
    std::string early_title = std::move(cached_title);
    FileSys::VirtualFile early_file;
    std::unique_ptr<Loader::AppLoader> early_loader;
    try {
        early_file = Core::GetGameFileFromPath(m_system.GetFilesystem(), filepath);
        if (early_file) {
            early_loader = Loader::GetLoader(m_system, early_file, early_title_id, program_index);
            if (early_loader) {
                if (early_title_id == 0) early_loader->ReadProgramId(early_title_id);
                if (early_title.empty()) early_loader->ReadTitle(early_title);
            }
        }
    } catch (const std::exception& e) {
        LOG_WARNING(Frontend, "Early loader probe failed for {}: {}", filepath, e.what());
    } catch (...) {
        LOG_WARNING(Frontend, "Early loader probe failed for {} with unknown exception", filepath);
    }

#ifdef __ANDROID__
    if (Common::Compat::HasQuirk(early_title_id, Common::Compat::Quirk::AndroidDarkestDungeon4GbDram)) {
        Settings::values.memory_layout_mode.SetValue(Settings::MemoryLayout::Memory_4Gb);
    }
    const u64 host_ram_bytes = static_cast<u64>(sysconf(_SC_PHYS_PAGES)) * static_cast<u64>(sysconf(_SC_PAGESIZE));
    AndroidSwitch2::ClampAndroidGuestMemoryLayout(host_ram_bytes);
#endif

    if (Core::GameFixDatabase::AreFixesEnabled()) {
        bool applied_early = false;
        if (early_title_id != 0) {
            applied_early = Core::GameFixDatabase::ApplyProfileDirectly(early_title_id);
            if (applied_early) {
                LOG_INFO(Frontend, "Applied early GameFix profile for title_id={:016X}", early_title_id);
            }
        }
        if (!applied_early) {
            const Core::GameFixProfile* by_name = nullptr;
            if (!early_title.empty()) {
                by_name = Core::GameFixDatabase::GetProfileByTitleOrPath(early_title_id, early_title);
            }
            if (!by_name && !filepath.empty()) {
                by_name = Core::GameFixDatabase::GetProfileByTitleOrPath(early_title_id, filepath);
            }
            if (by_name && Core::GameFixDatabase::ApplyProfileDirectly(by_name->title_id)) {
                LOG_INFO(Frontend, "Applied early GameFix profile by title match '{}' -> {:016X}",
                         early_title.empty() ? filepath : early_title, by_name->title_id);
            }
        }
    }
    Core::GameFixDatabase::SanitizeSettingsForHostHardware();
    ApplyGameSpecificSafetyOverrides(early_title_id, host_ram_bytes, !early_title.empty() ? std::string_view{early_title} : std::string_view{filepath});

#ifdef __ANDROID__
    const u64 host_ram_bytes_post = host_ram_bytes;
    AndroidSwitch2::ClampAndroidGuestMemoryLayout(host_ram_bytes_post);
#endif

    m_shutting_down.store(false, std::memory_order_release);
    m_system.SetShuttingDown(false);
    Settings::SetSpeedMode(Settings::SpeedMode::Standard);
    m_system.ApplySettings();
    Settings::LogSettings();
    m_system.HIDCore().ReloadInputDevices();
    m_system.SetFrontendAppletSet({
        nullptr,                     // Amiibo Settings
        nullptr,                     // Controller Selector
        nullptr,                     // Error Display
        nullptr,                     // Mii Editor
        nullptr,                     // Parental Controls
        nullptr,                     // Photo Viewer
        nullptr,                     // Profile Selector
        std::move(android_keyboard), // Software Keyboard
        std::move(android_webapplet),// Web Browser
        nullptr,                     // Net Connect
    });

    // Initialize filesystem & hand pre-opened VirtualFile/AppLoader directly to Core::System::Load.
    if (early_file) {
        ConfigureFilesystemProviderWithFile(early_file, early_loader.get(), filepath);
    } else {
        ConfigureFilesystemProvider(filepath);
    }
    if (early_file && early_loader) {
        m_system.SetPreloadedLoader(filepath, early_file, std::move(early_loader), early_title_id, program_index);
    }

    Service::AM::FrontendAppletParameters params{
        .program_id = early_title_id,
        .applet_id = static_cast<Service::AM::AppletId>(m_applet_id),
        .launch_type = frontend_initiated ? Service::AM::LaunchType::FrontendInitiated
                                          : Service::AM::LaunchType::ApplicationInitiated,
        .program_index = static_cast<s32>(program_index),
    };

    m_load_result = m_system.Load(EmulationSession::GetInstance().Window(), filepath, params);
    if (m_load_result != Core::SystemResultStatus::Success) {
        return m_load_result;
    }

    // If early title ID was 0, apply profile now strictly BEFORE GPU().Start() and OnGpuReady()
    if (early_title_id == 0 && Core::GameFixDatabase::AreFixesEnabled()) {
        const u64 title_id = m_system.GetApplicationProcessProgramID();
        if (title_id != 0 && Core::GameFixDatabase::ApplyProfileDirectly(title_id)) {
            LOG_INFO(Frontend, "Applied deferred GameFix profile for title_id={:016X}", title_id);
            m_system.ApplySettings();
        }
    }

    {
        const u64 cur_tid = m_system.GetApplicationProcessProgramID();
        if (cur_tid != 0) {
            ApplyGameSpecificSafetyOverrides(cur_tid, host_ram_bytes_post);
            m_system.ApplySettings();
        }
    }

    // Complete initialization.
    m_system.GPU().Start();
    m_system.GetCpuManager().OnGpuReady();

    m_system.RegisterExitCallback([&] { HaltEmulation(); });

    // Register an ExecuteProgram callback such that Core can execute a sub-program
    m_system.RegisterExecuteProgramCallback([&](std::size_t program_index_) {
        m_next_program_index = program_index_;
        EmulationSession::GetInstance().HaltEmulation();
    });

    OnEmulationStarted();
    return Core::SystemResultStatus::Success;
}

void EmulationSession::ShutdownEmulation() {
    m_shutting_down.store(true, std::memory_order_release);
    std::scoped_lock hid_lock(m_hid_lifecycle_mutex);
    std::scoped_lock lock(m_mutex);

    if (m_next_program_index != -1) {
        ChangeProgram(m_next_program_index);
        m_next_program_index = -1;
    }

    m_is_running = false;

    // Unload user input.
    m_system.HIDCore().UnloadInputDevices();

    // Enable all controllers
    m_system.HIDCore().SetSupportedStyleTag({Core::HID::NpadStyleSet::All});

    // Flush any background ZSTD save states before tearing down process
    Core::FlushPendingSaveStates();

    // Shutdown the main emulated process
    m_system.DetachDebugger();
    m_system.ShutdownMainProcess();
    Settings::SetCurrentProgramID(0);
    if (per_game_config != nullptr) {
        per_game_config.reset();
    }
    Settings::RestoreGlobalState(false);
    Core::GameFixDatabase::SetFixesEnabled(false);
    m_system.ApplySettings();
    const auto result = (m_load_result == Core::SystemResultStatus::Success)
                            ? Core::SystemResultStatus::Success
                            : m_load_result;
    m_load_result = Core::SystemResultStatus::ErrorNotInitialized;
    m_window.reset();
    OnEmulationStopped(result);
#if defined(YUZU_PGO_INSTRUMENTED)
    if (__llvm_profile_write_file != nullptr) {
        const int pgo_rc = __llvm_profile_write_file();
        LOG_INFO(Frontend, "PGO: Flushed LLVM profile data after game session (rc={})", pgo_rc);
    }
#endif
    m_shutting_down.store(false, std::memory_order_release);
}

void EmulationSession::PauseEmulation() {
    std::scoped_lock lock(m_mutex);
    m_system.Pause();
    m_is_paused = true;
}

void EmulationSession::UnPauseEmulation() {
    std::scoped_lock lock(m_mutex);
    m_system.Run();
    m_is_paused = false;
}

void EmulationSession::HaltEmulation() {
    std::scoped_lock lock(m_mutex);
    m_is_running = false;
    m_cv.notify_one();
}

void EmulationSession::RunEmulation() {
    {
        std::scoped_lock lock(m_mutex);
        m_is_running = true;
    }

    // Load the disk shader cache.
    if (Settings::values.use_disk_shader_cache.GetValue()) {
        LoadDiskCacheProgress(VideoCore::LoadCallbackStage::Prepare, 0, 0);
        m_system.Renderer().ReadRasterizer()->LoadDiskResources(
            m_system.GetApplicationProcessProgramID(), std::stop_token{}, LoadDiskCacheProgress);
        LoadDiskCacheProgress(VideoCore::LoadCallbackStage::Complete, 0, 0);
    }

    void(m_system.Run());

    if (m_system.DebuggerEnabled()) {
        m_system.InitializeDebugger();
    }

    while (true) {
        {
            [[maybe_unused]] std::unique_lock lock(m_mutex);
            if (m_cv.wait_for(lock, std::chrono::milliseconds(800),
                              [&]() { return !m_is_running; })) {
                // Emulation halted.
                break;
            }
        }
    }

    // Reset current applet ID.
    m_applet_id = static_cast<int>(Service::AM::AppletId::Application);
}

Common::Android::SoftwareKeyboard::AndroidKeyboard* EmulationSession::SoftwareKeyboard() {
    return m_software_keyboard;
}

void EmulationSession::LoadDiskCacheProgress(VideoCore::LoadCallbackStage stage, int progress,
                                             int max) {
    JNIEnv* env = Common::Android::GetEnvForThread();
    env->CallStaticVoidMethod(Common::Android::GetDiskCacheProgressClass(),
                              Common::Android::GetDiskCacheLoadProgress(), static_cast<jint>(stage),
                              static_cast<jint>(progress), static_cast<jint>(max));
}

void EmulationSession::OnEmulationStarted() {
    JNIEnv* env = Common::Android::GetEnvForThread();
    env->CallStaticVoidMethod(Common::Android::GetNativeLibraryClass(),
                              Common::Android::GetOnEmulationStarted());
}

void EmulationSession::OnEmulationStopped(Core::SystemResultStatus result) {
    JNIEnv* env = Common::Android::GetEnvForThread();
    env->CallStaticVoidMethod(Common::Android::GetNativeLibraryClass(),
                              Common::Android::GetOnEmulationStopped(), static_cast<jint>(result));
}

void EmulationSession::ChangeProgram(std::size_t program_index) {
    JNIEnv* env = Common::Android::GetEnvForThread();
    env->CallStaticVoidMethod(Common::Android::GetNativeLibraryClass(),
                              Common::Android::GetOnProgramChanged(),
                              static_cast<jint>(program_index));
}

u64 EmulationSession::GetProgramId(JNIEnv* env, jstring jprogramId) {
    if (!jprogramId) {
        return 0;
    }
    auto program_id_string = Common::Android::GetJString(env, jprogramId);
    if (program_id_string.empty()) {
        return 0;
    }
    try {
        std::size_t pos = 0;
        const u64 val = std::stoull(program_id_string, &pos, 16);
        if (pos == program_id_string.size()) {
            return val;
        }
    } catch (const std::exception& e) {
        LOG_DEBUG(Frontend, "Hex program ID parse fallback for '{}': {}", program_id_string, e.what());
    }
    try {
        std::size_t pos = 0;
        const u64 val = std::stoull(program_id_string, &pos, 10);
        if (pos == program_id_string.size()) {
            return val;
        }
    } catch (const std::exception& e) {
        LOG_WARNING(Frontend, "Failed to parse program ID string '{}': {}", program_id_string, e.what());
    }
    return 0;
}

static std::atomic<pid_t> s_emu_tid{0};
static std::atomic<pid_t> s_render_tid{0};

extern "C" void SetRenderThreadTid(pid_t tid) {
    s_render_tid.store(tid, std::memory_order_relaxed);
}

Core::SystemResultStatus EmulationSession::RunEmulationWithMetadata(
    const std::string& filepath, std::size_t program_index, bool frontend_initiated,
    u64 cached_program_id, std::string cached_title) {
    LOG_INFO(Frontend, "starting");
    if (filepath.empty()) {
        LOG_CRITICAL(Frontend, "failed to load: filepath empty!");
        return Core::SystemResultStatus::ErrorLoader;
    }
    SCOPE_EXIT {
        s_emu_tid.store(0, std::memory_order_relaxed);
        s_render_tid.store(0, std::memory_order_relaxed);
        EmulationSession::GetInstance().ShutdownEmulation();
    };
    s_emu_tid.store(gettid(), std::memory_order_relaxed);
    jconst result = EmulationSession::GetInstance().InitializeEmulation(
        filepath, program_index, frontend_initiated, cached_program_id, std::move(cached_title));
    if (result != Core::SystemResultStatus::Success) return result;
    EmulationSession::GetInstance().RunEmulation();
    return Core::SystemResultStatus::Success;
}

static Core::SystemResultStatus RunEmulation(const std::string& filepath, const size_t program_index,
                                             const bool frontend_initiated) {
    return EmulationSession::RunEmulationWithMetadata(filepath, program_index, frontend_initiated);
}

namespace {

struct CpuPartInfo {
    u32 vendor;
    u32 part;
    const char* name;
};

constexpr CpuPartInfo s_cpu_list[] = {
    // ARM - 0x41
    {0x41, 0xd01, "Cortex-A32"},
    {0x41, 0xd02, "Cortex-A34"},
    {0x41, 0xd04, "Cortex-A35"},
    {0x41, 0xd03, "Cortex-A53"},
    {0x41, 0xd05, "Cortex-A55"},
    {0x41, 0xd46, "Cortex-A510"},
    {0x41, 0xd80, "Cortex-A520"},
    {0x41, 0xd88, "Cortex-A520AE"},
    {0x41, 0xd07, "Cortex-A57"},
    {0x41, 0xd06, "Cortex-A65"},
    {0x41, 0xd43, "Cortex-A65AE"},
    {0x41, 0xd08, "Cortex-A72"},
    {0x41, 0xd09, "Cortex-A73"},
    {0x41, 0xd0a, "Cortex-A75"},
    {0x41, 0xd0b, "Cortex-A76"},
    {0x41, 0xd0e, "Cortex-A76AE"},
    {0x41, 0xd0d, "Cortex-A77"},
    {0x41, 0xd41, "Cortex-A78"},
    {0x41, 0xd42, "Cortex-A78AE"},
    {0x41, 0xd4b, "Cortex-A78C"},
    {0x41, 0xd47, "Cortex-A710"},
    {0x41, 0xd4d, "Cortex-A715"},
    {0x41, 0xd81, "Cortex-A720"},
    {0x41, 0xd89, "Cortex-A720AE"},
    {0x41, 0xd87, "Cortex-A725"},
    {0x41, 0xd44, "Cortex-X1"},
    {0x41, 0xd4c, "Cortex-X1C"},
    {0x41, 0xd48, "Cortex-X2"},
    {0x41, 0xd4e, "Cortex-X3"},
    {0x41, 0xd82, "Cortex-X4"},
    {0x41, 0xd85, "Cortex-X925"},
    {0x41, 0xd4a, "Neoverse E1"},
    {0x41, 0xd0c, "Neoverse N1"},
    {0x41, 0xd49, "Neoverse N2"},
    {0x41, 0xd8e, "Neoverse N3"},
    {0x41, 0xd40, "Neoverse V1"},
    {0x41, 0xd4f, "Neoverse V2"},
    {0x41, 0xd84, "Neoverse V3"},
    {0x41, 0xd83, "Neoverse V3AE"},
    // Qualcomm - 0x51
    {0x51, 0x201, "Kryo"},
    {0x51, 0x205, "Kryo"},
    {0x51, 0x211, "Kryo"},
    {0x51, 0x800, "Kryo 385 Gold"},
    {0x51, 0x801, "Kryo 385 Silver"},
    {0x51, 0x802, "Kryo 485 Gold"},
    {0x51, 0x803, "Kryo 485 Silver"},
    {0x51, 0x804, "Kryo 680 Prime"},
    {0x51, 0x805, "Kryo 680 Gold"},
    {0x51, 0x06f, "Krait"},
    {0x51, 0xc00, "Falkor"},
    {0x51, 0xc01, "Saphira"},
    {0x51, 0x001, "Oryon"},
    {0x51, 0x002, "Oryon"},
};

const char* find_cpu_name(u32 vendor, u32 part) {
    for (const auto& cpu : s_cpu_list) {
        if (cpu.vendor == vendor && cpu.part == part) {
            return cpu.name;
        }
    }
    return "Unknown";
}

u64 read_midr_sysfs(u32 cpu_id) {
    char path[128];
    std::snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%u/regs/identification/midr_el1", cpu_id);

    FILE* f = std::fopen(path, "r");
    if (!f) return 0;

    char value[32];
    if (!std::fgets(value, sizeof(value), f)) {
        std::fclose(f);
        return 0;
    }
    std::fclose(f);

    return std::strtoull(value, nullptr, 16);
}

std::pair<u32, std::string> get_pretty_cpus() {
    std::map<u64, int> core_layout;
    u32 valid_cpus = 0;
    for (u32 i = 0; i < std::thread::hardware_concurrency(); ++i) {
        const auto midr = read_midr_sysfs(i);
        if (midr == 0) break;

        valid_cpus++;
        core_layout[midr]++;
    }

    std::string cpus;

    if (!core_layout.empty()) {
        const CpuPartInfo* lowest_part = nullptr;
        u32 lowest_part_id = 0xFFFFFFFF;

        for (const auto& [midr, count] : core_layout) {
            const auto vendor = (midr >> 24) & 0xff;
            const auto part = (midr >> 4) & 0xfff;

            if (!cpus.empty()) cpus += " + ";
            const char* cpu_name = find_cpu_name(vendor, part);
            if (cpu_name && std::strcmp(cpu_name, "Unknown") != 0) {
                cpus += fmt::format("{}x {}", count, cpu_name);
            } else {
                cpus += fmt::format("{}x Core (0x{:X}:0x{:03X})", count, vendor, part);
            }
        }
    }

    return {valid_cpus, cpus};
}

std::string get_arm_cpu_name() {
    std::map<u64, int> core_layout;
    for (u32 i = 0; i < std::thread::hardware_concurrency(); ++i) {
        const auto midr = read_midr_sysfs(i);
        if (midr == 0) break;

        core_layout[midr]++;
    }

    if (!core_layout.empty()) {
        const CpuPartInfo* lowest_part = nullptr;
        u32 lowest_part_id = 0xFFFFFFFF;

        for (const auto& [midr, count] : core_layout) {
            const auto vendor = (midr >> 24) & 0xff;
            const auto part = (midr >> 4) & 0xfff;

            for (const auto& cpu : s_cpu_list) {
                if (cpu.vendor == vendor && cpu.part == part) {
                    if (cpu.part < lowest_part_id) {
                        lowest_part_id = cpu.part;
                        lowest_part = &cpu;
                    }
                    break;
                }
            }
        }

        if (lowest_part) {
            return lowest_part->name;
        }
    }

    FILE* f = std::fopen("/proc/cpuinfo", "r");
    if (!f) return "";

    char buf[512];
    std::string result;

    auto trim = [](std::string& s) {
        const auto start = s.find_first_not_of(" \t\r\n");
        const auto end = s.find_last_not_of(" \t\r\n");
        s = (start == std::string::npos) ? "" : s.substr(start, end - start + 1);
    };

    while (std::fgets(buf, sizeof(buf), f)) {
        std::string line(buf);
        if (line.find("Hardware") == 0) {
            auto pos = line.find(':');
            if (pos != std::string::npos) {
                result = line.substr(pos + 1);
                trim(result);
                break;
            }
        }
    }
    std::fclose(f);

    if (!result.empty()) {
        std::transform(result.begin(), result.end(), result.begin(), ::tolower);
    }

    return result;
}

const char* fallback_cpu_detection() {
    static std::string s_result = []() -> std::string {
        std::string result = get_arm_cpu_name();
        if (result.empty()) {
            return "Cortex-A34";
        }
        return result;
    }();

    return s_result.c_str();
}

struct CachedSystemVulkanInfo {
    VkPhysicalDeviceProperties props{};
    std::string version_string{"1.1.0"};
    std::string driver_name{"generic"};
};

const CachedSystemVulkanInfo& GetCachedSystemVulkanInfo(std::string_view hook_lib_dir = {}) {
    static CachedSystemVulkanInfo cached;
    static std::once_flag once;
    std::call_once(once, [&]() {
        try {
            std::shared_ptr<Common::DynamicLibrary> driver_library;
#ifdef ARCHITECTURE_arm64
            const char* file_redirect_dir_{};
            int featureFlags{};
            std::string hook_dir(hook_lib_dir);
            if (!hook_dir.empty() && hook_dir.back() != '/') {
                hook_dir.push_back('/');
            }
            void* handle = nullptr;
            if (SupportsCustomDriver() && !hook_dir.empty()) {
                handle = adrenotools_open_libvulkan(RTLD_NOW, featureFlags, nullptr, hook_dir.c_str(),
                                                     nullptr, nullptr, file_redirect_dir_, nullptr);
            }
            if (handle && !dlsym(handle, "vkGetInstanceProcAddr")) {
                dlclose(handle);
                handle = nullptr;
            }
            if (!handle) {
                handle = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
                if (!handle) {
                    handle = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
                }
            }
            if (handle) {
                driver_library = std::make_shared<Common::DynamicLibrary>(handle);
            }
#else
            auto lib = std::make_shared<Common::DynamicLibrary>();
            if (lib->Open("libvulkan.so") || lib->Open("libvulkan.so.1")) {
                driver_library = std::move(lib);
            }
#endif
            if (driver_library && driver_library->IsOpen()) {
                Vulkan::vk::InstanceDispatch dld;
                Vulkan::vk::Instance vk_instance = Vulkan::CreateInstance(
                    *driver_library, dld, VK_API_VERSION_1_1);
                const auto physical_devices = vk_instance.EnumeratePhysicalDevices();
                if (!physical_devices.empty()) {
                    const Vulkan::vk::PhysicalDevice physical_device(physical_devices[0], dld);
                    cached.props = physical_device.GetProperties();
                    const auto driver_version = cached.props.driverVersion;
                    cached.version_string = fmt::format(
                        "{}.{}.{}", VK_API_VERSION_MAJOR(driver_version),
                        VK_API_VERSION_MINOR(driver_version), VK_API_VERSION_PATCH(driver_version));
                    VkPhysicalDeviceDriverProperties driver_properties{
                        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES,
                        .pNext = nullptr,
                    };
                    VkPhysicalDeviceProperties2 properties2{
                        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
                        .pNext = &driver_properties,
                    };
                    if (dld.vkGetPhysicalDeviceProperties2) {
                        dld.vkGetPhysicalDeviceProperties2(physical_devices[0], &properties2);
                        cached.driver_name = Vulkan::vk::GetDriverName(driver_properties);
                    }
                    if (cached.driver_name.empty() || cached.driver_name == "Unknown") {
                        cached.driver_name = cached.props.deviceName;
                    }
                }
            }
        } catch (const std::exception& e) {
            LOG_WARNING(Frontend, "Failed to query cached system Vulkan info: {}", e.what());
        } catch (...) {
            LOG_WARNING(Frontend, "Failed to query cached system Vulkan info with unknown exception");
        }
    });
    return cached;
}

} // namespace

extern "C" {
jint InitFFmpegOnLoad(JavaVM* vm) {
    av_jni_set_java_vm(vm, nullptr);
    return 0;
}
}

extern "C" {

void Java_org_yuzu_yuzu_1emu_NativeLibrary_surfaceChanged(JNIEnv* env, jobject instance,
                                                          [[maybe_unused]] jobject surf,
                                                          jint width, jint height) {
    ANativeWindow* window = (surf != nullptr) ? ANativeWindow_fromSurface(env, surf) : nullptr;
    EmulationSession::GetInstance().OnSurfaceChanged(
        window, static_cast<u32>(std::max(0, width)), static_cast<u32>(std::max(0, height)));
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_surfaceDestroyed(JNIEnv* env, jobject instance) {
    EmulationSession::GetInstance().OnSurfaceChanged(nullptr, 0, 0);
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_setAppDirectory(JNIEnv* env, jobject instance,
                                                           [[maybe_unused]] jstring j_directory) {
    Common::FS::SetAppDirectory(Common::Android::GetJString(env, j_directory));
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_setThermalThrottle(JNIEnv* env, jclass clazz, jboolean throttle) {
    const bool should_throttle = static_cast<bool>(throttle);
    Settings::values.eco_thermal_mode.SetValue(should_throttle);
    Settings::values.eco_frame_pacing.SetValue(should_throttle);
    // NOTE: Never mutate Settings::values.resolution_setup or call Settings::UpdateRescalingInfo()
    // mid-game! Changing resolution_setup while a game is running causes newly created or
    // re-evaluated render targets to use 0.75x dimensions while existing VkImages/viewports stay
    // at 1.0x, zooming in the image by 1.33x and cropping the right/bottom of the screen.
    if (should_throttle) {
        LOG_INFO(Frontend, "Thermal Governor: Throttling ACTIVATED (eco mode ON)");
    } else {
        LOG_INFO(Frontend, "Thermal Governor: Throttling DEACTIVATED (normal mode restored)");
    }
}

extern "C" JNIEXPORT jintArray JNICALL
Java_org_yuzu_yuzu_1emu_NativeLibrary_getEmulationTids(JNIEnv* env, jclass clazz) {
    std::vector<jint> tids;
    pid_t emu = s_emu_tid.load(std::memory_order_relaxed);
    if (emu > 0) {
        tids.push_back(static_cast<jint>(emu));
    }
    pid_t render = s_render_tid.load(std::memory_order_relaxed);
    if (render > 0 && render != emu) {
        tids.push_back(static_cast<jint>(render));
    }
    jintArray result = env->NewIntArray(static_cast<jsize>(tids.size()));
    if (result && !tids.empty()) {
        env->SetIntArrayRegion(result, 0, static_cast<jsize>(tids.size()), tids.data());
    }
    return result;
}

int Java_org_yuzu_yuzu_1emu_NativeLibrary_installFileToNand(JNIEnv* env, jobject instance,
                                                            jstring j_file, jobject jcallback) {
    auto jlambdaClass = env->GetObjectClass(jcallback);
    auto jlambdaInvokeMethod = env->GetMethodID(
        jlambdaClass, "invoke", "(Ljava/lang/Object;Ljava/lang/Object;)Ljava/lang/Object;");
    const auto callback = [env, jcallback, jlambdaInvokeMethod](size_t max, size_t progress) {
        auto jwasCancelled = env->CallObjectMethod(jcallback, jlambdaInvokeMethod,
                                                   Common::Android::ToJLong(env, static_cast<s64>(max)),
                                                   Common::Android::ToJLong(env, static_cast<s64>(progress)));
        return Common::Android::GetJBoolean(env, jwasCancelled);
    };

    return static_cast<int>(
        ContentManager::InstallNSP(EmulationSession::GetInstance().System(),
                                   *EmulationSession::GetInstance().System().GetFilesystem(),
                                   Common::Android::GetJString(env, j_file), callback));
}

jboolean Java_org_yuzu_yuzu_1emu_NativeLibrary_doesUpdateMatchProgram(JNIEnv* env, jobject jobj,
                                                                      jstring jprogramId,
                                                                      jstring jupdatePath) {
    const u64 program_id = FileSys::GetBaseTitleID(EmulationSession::GetProgramId(env, jprogramId));
    std::string updatePath = Common::Android::GetJString(env, jupdatePath);
    std::shared_ptr<FileSys::NSP> nsp = std::make_shared<FileSys::NSP>(
        EmulationSession::GetInstance().System().GetFilesystem()->OpenFile(
            updatePath, FileSys::OpenMode::Read));
    for (const auto& item : nsp->GetNCAs()) {
        for (const auto& nca_details : item.second) {
            if (nca_details.second->GetName().ends_with(".cnmt.nca")) {
                const auto update_id = FileSys::GetBaseTitleID(nca_details.second->GetTitleId());
                if (update_id == program_id) {
                    return true;
                }
            }
        }
    }
    return false;
}

void JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_initializeGpuDriver(JNIEnv* env,
                                                                       [[maybe_unused]] jclass clazz,
                                                                       jstring hook_lib_dir,
                                                                       jstring custom_driver_dir,
                                                                       jstring custom_driver_name,
                                                                       jstring file_redirect_dir) {
    // Log active Freedreno environment variables
    const char* tu_debug = getenv("TU_DEBUG");
    const char* fd_debug = getenv("FD_MESA_DEBUG");
    const char* ir3_debug = getenv("IR3_SHADER_DEBUG");
    const char* fd_rd_dump = getenv("FD_RD_DUMP");
    const char* tu_breadcrumbs = getenv("TU_BREADCRUMBS");

    if (tu_debug || fd_debug || ir3_debug || fd_rd_dump || tu_breadcrumbs) {
        LOG_INFO(Frontend, "[Freedreno] Initializing GPU driver with configuration:");
        if (tu_debug) LOG_INFO(Frontend, "[Freedreno]   TU_DEBUG={}", tu_debug);
        if (fd_debug) LOG_INFO(Frontend, "[Freedreno]   FD_MESA_DEBUG={}", fd_debug);
        if (ir3_debug) LOG_INFO(Frontend, "[Freedreno]   IR3_SHADER_DEBUG={}", ir3_debug);
        if (fd_rd_dump) LOG_INFO(Frontend, "[Freedreno]   FD_RD_DUMP={}", fd_rd_dump);
        if (tu_breadcrumbs) LOG_INFO(Frontend, "[Freedreno]   TU_BREADCRUMBS={}", tu_breadcrumbs);
    }

    const auto custom_driver_name_str = Common::Android::GetJString(env, custom_driver_name);
    const auto custom_driver_dir_str = Common::Android::GetJString(env, custom_driver_dir);
    const auto hook_lib_dir_str = Common::Android::GetJString(env, hook_lib_dir);
    const auto file_redirect_dir_str = Common::Android::GetJString(env, file_redirect_dir);

    std::string safe_driver_dir = custom_driver_dir_str;
    if (!safe_driver_dir.empty() && safe_driver_dir.back() != '/') {
        safe_driver_dir.push_back('/');
    }
    Vulkan::SetCustomDriverDisplayName("");

    std::string safe_hook_dir = hook_lib_dir_str;
    if (!safe_hook_dir.empty() && safe_hook_dir.back() != '/') {
        safe_hook_dir.push_back('/');
    }

    std::string safe_redirect_dir = file_redirect_dir_str;
    if (!safe_redirect_dir.empty() && safe_redirect_dir.back() != '/') {
        safe_redirect_dir.push_back('/');
    }

    std::string full_custom_driver_path;
    if (!safe_driver_dir.empty() && !custom_driver_name_str.empty()) {
        full_custom_driver_path = safe_driver_dir + custom_driver_name_str;
    }

    const std::string lower_driver_name = Common::ToLower(custom_driver_name_str);
    const std::string lower_driver_dir = Common::ToLower(safe_driver_dir);
    bool is_malisx2 = lower_driver_name.find("malisx2") != std::string::npos ||
                      lower_driver_dir.find("malisx2") != std::string::npos;
    if (!is_malisx2 && !safe_driver_dir.empty()) {
        std::ifstream mf(safe_driver_dir + "meta.json");
        if (mf.is_open()) {
            std::string meta_txt((std::istreambuf_iterator<char>(mf)), std::istreambuf_iterator<char>());
            if (Common::ToLower(meta_txt).find("malisx2") != std::string::npos) {
                is_malisx2 = true;
            }
        }
    }
    const bool is_panvk = !is_malisx2 && (
                          lower_driver_name.find("panvk") != std::string::npos ||
                          lower_driver_name.find("panfrost") != std::string::npos ||
                          lower_driver_dir.find("panvk") != std::string::npos ||
                          lower_driver_dir.find("panfrost") != std::string::npos);

#ifdef ARCHITECTURE_arm64
    const bool has_kgsl = CheckKgslPresent();
    const bool has_mali_kbase = !has_kgsl && CheckMaliPresent();
    const bool api_supports_malisx2 = android_get_device_api_level() >= 29;
#else
    const bool has_kgsl = false;
    const bool has_mali_kbase = false;
    const bool api_supports_malisx2 = false;
#endif

    if (is_malisx2 && has_mali_kbase && api_supports_malisx2) {
        unsetenv("PAN_I_WANT_A_BROKEN_VULKAN_DRIVER");
        unsetenv("PAN_MESA_DEBUG");
        unsetenv("MESA_NO_ERROR");
        Core::GameFixDatabase::SetDetectedGpuVendor("ARM");
        LOG_INFO(Frontend, "malisx2 Vulkan driver detected: {}, tagged vendor ARM", full_custom_driver_path);
    } else if (is_panvk && has_mali_kbase) {
        setenv("PAN_I_WANT_A_BROKEN_VULKAN_DRIVER", "1", 1);
        setenv("MESA_NO_ERROR", "1", 1);
        Core::GameFixDatabase::SetDetectedGpuVendor("ARM");
        LOG_INFO(Frontend, "PanVK driver detected: exported PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1 and MESA_NO_ERROR=1, tagged vendor ARM");
    } else if (!full_custom_driver_path.empty() && std::filesystem::exists(full_custom_driver_path) &&
               has_kgsl && !is_malisx2 && !is_panvk) {
        Core::GameFixDatabase::SetDetectedGpuVendor("Qualcomm");
        LOG_INFO(Frontend, "Custom Turnip driver exists on disk: {}, tagged vendor Qualcomm", full_custom_driver_path);
    } else if (tu_debug != nullptr && has_kgsl) {
        Core::GameFixDatabase::SetDetectedGpuVendor("Qualcomm");
    } else {
        LOG_INFO(Frontend, "No custom driver active, leaving GPU vendor empty for VulkanDevice auto-detection");
    }

    EmulationSession::GetInstance().InitializeGpuDriver(
        safe_hook_dir,
        safe_driver_dir,
        custom_driver_name_str,
        safe_redirect_dir);
}

jboolean JNICALL Java_org_yuzu_yuzu_1emu_utils_GpuDriverHelper_supportsCustomDriverLoading(
    JNIEnv* env, jobject instance) {
#ifdef ARCHITECTURE_arm64
    // Adrenotools custom drivers are supported on Adreno (KGSL), and custom Vulkan drivers (e.g. PanVK) on Mali/ARM64
    return SupportsCustomDriver() || android_get_device_api_level() >= 28;
#else
    return false;
#endif
}

jobjectArray Java_org_yuzu_yuzu_1emu_utils_GpuDriverHelper_getSystemDriverInfo(
    JNIEnv* env, jobject j_obj, jobject j_surf, jstring j_hook_lib_dir) {
#ifdef ARCHITECTURE_arm64
    const auto hook_lib_dir = Common::Android::GetJString(env, j_hook_lib_dir);
    const auto& info = GetCachedSystemVulkanInfo(hook_lib_dir);
    const auto& version_string = info.version_string;
    const auto& driver_name = info.driver_name;
#else
    auto version_string = "1.1.0"; //Assume lowest Vulkan level
    auto driver_name = "generic";
#endif
    jobjectArray j_driver_info = env->NewObjectArray(2, Common::Android::GetStringClass(), Common::Android::ToJString(env, version_string));
    env->SetObjectArrayElement(j_driver_info, 1, Common::Android::ToJString(env, driver_name));
    return j_driver_info;
}

jstring Java_org_yuzu_yuzu_1emu_utils_GpuDriverHelper_getGpuModel(JNIEnv *env, jobject j_obj, jobject j_surf, jstring j_hook_lib_dir) {
#ifdef ARCHITECTURE_arm64
    static std::mutex s_gpu_model_mutex;
    static std::string s_cached_gpu_model;
    {
        std::scoped_lock lock(s_gpu_model_mutex);
        if (!s_cached_gpu_model.empty()) {
            return Common::Android::ToJString(env, s_cached_gpu_model);
        }
    }

    auto trim_ascii = [](std::string& s) {
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == '\0' ||
                              s.back() == ' ' || s.back() == '\t')) {
            s.pop_back();
        }
        size_t start = 0;
        while (start < s.size() && (s[start] == ' ' || s[start] == '\t')) {
            ++start;
        }
        if (start > 0) {
            s.erase(0, start);
        }
    };

    auto read_sysfs_line = [&](const char* path) -> std::string {
        std::ifstream f{path};
        if (!f.is_open()) {
            return {};
        }
        std::string line;
        if (std::getline(f, line)) {
            trim_ascii(line);
            return line;
        }
        return {};
    };

    auto get_sys_prop = [&](const char* name) -> std::string {
        char val[PROP_VALUE_MAX]{};
        const int len = __system_property_get(name, val);
        if (len > 0) {
            std::string out(val, static_cast<size_t>(len));
            trim_ascii(out);
            return out;
        }
        return {};
    };

    auto query_egl_renderer = [&]() -> std::string {
        try {
            if (eglGetCurrentContext() != EGL_NO_CONTEXT) {
                const auto* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
                if (renderer != nullptr && renderer[0] != '\0') {
                    std::string out(renderer);
                    trim_ascii(out);
                    return out;
                }
            }
            EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
            if (display == EGL_NO_DISPLAY) {
                return {};
            }
            EGLint major = 0;
            EGLint minor = 0;
            if (!eglInitialize(display, &major, &minor)) {
                return {};
            }
            static constexpr EGLint config_attribs[] = {
                EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                EGL_NONE,
            };
            EGLConfig config = nullptr;
            EGLint num_configs = 0;
            if (!eglChooseConfig(display, config_attribs, &config, 1, &num_configs) || num_configs < 1) {
                return {};
            }
            static constexpr EGLint pbuffer_attribs[] = {
                EGL_WIDTH, 1,
                EGL_HEIGHT, 1,
                EGL_NONE,
            };
            EGLSurface surface = eglCreatePbufferSurface(display, config, pbuffer_attribs);
            if (surface == EGL_NO_SURFACE) {
                return {};
            }
            static constexpr EGLint ctx_attribs[] = {
                EGL_CONTEXT_CLIENT_VERSION, 2,
                EGL_NONE,
            };
            EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, ctx_attribs);
            if (context == EGL_NO_CONTEXT) {
                eglDestroySurface(display, surface);
                return {};
            }
            std::string out;
            if (eglMakeCurrent(display, surface, surface, context)) {
                const auto* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
                if (renderer != nullptr && renderer[0] != '\0') {
                    out.assign(renderer);
                    trim_ascii(out);
                }
                eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            }
            eglDestroyContext(display, context);
            eglDestroySurface(display, surface);
            return out;
        } catch (const std::exception& e) {
            LOG_WARNING(Frontend, "EGL GPU model probe failed: {}", e.what());
            return {};
        }
    };

    auto cache_and_return = [&](std::string resolved) -> jstring {
        {
            std::scoped_lock lock(s_gpu_model_mutex);
            if (s_cached_gpu_model.empty() && !resolved.empty()) {
                s_cached_gpu_model = resolved;
            }
        }
        return Common::Android::ToJString(env, resolved);
    };

    // 1. Read sysfs kgsl gpu_model directly when available (Adreno).
    if (std::string kgsl_model = read_sysfs_line("/sys/class/kgsl/kgsl-3d0/gpu_model");
        !kgsl_model.empty()) {
        return cache_and_return(std::move(kgsl_model));
    }

    // 2. Safely query EGL GL_RENDERER (avoids creating an unsafe VkInstance on Mali-G77 / Android 13).
    if (std::string egl_renderer = query_egl_renderer(); !egl_renderer.empty()) {
        return cache_and_return(std::move(egl_renderer));
    }

    // 3. Check Mali sysfs / Android system properties before falling back to Vulkan probing.
    if (std::string mali_info = read_sysfs_line("/sys/class/misc/mali0/device/gpuinfo");
        !mali_info.empty()) {
        return cache_and_return(std::move(mali_info));
    }
    const std::string ro_vulkan = Common::ToLower(get_sys_prop("ro.hardware.vulkan"));
    const std::string ro_egl = Common::ToLower(get_sys_prop("ro.hardware.egl"));
    const bool has_mali_node = (access("/dev/mali0", F_OK) == 0) ||
                               (access("/dev/panfrost", F_OK) == 0) ||
                               (access("/dev/panthor", F_OK) == 0) ||
                               ro_vulkan.find("mali") != std::string::npos ||
                               ro_egl.find("mali") != std::string::npos;
    if (has_mali_node) {
        return cache_and_return("Mali");
    }

    std::string model_name = "Adreno";
    try {
        const char* file_redirect_dir_{};
        int featureFlags{};
        std::string hook_lib_dir = Common::Android::GetJString(env, j_hook_lib_dir);
        if (!hook_lib_dir.empty() && hook_lib_dir.back() != '/') {
            hook_lib_dir.push_back('/');
        }
        void* handle = nullptr;
        if (SupportsCustomDriver() && hook_lib_dir.size()) {
            handle = adrenotools_open_libvulkan(RTLD_NOW, featureFlags, nullptr, hook_lib_dir.c_str(),
                                                 nullptr, nullptr, file_redirect_dir_, nullptr);
        }
        if (handle && !dlsym(handle, "vkGetInstanceProcAddr")) {
            dlclose(handle);
            handle = nullptr;
        }
        if (!handle) {
            handle = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
            if (!handle) {
                handle = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
            }
        }
        if (handle) {
            auto driver_library = std::make_shared<Common::DynamicLibrary>(handle);
            Vulkan::vk::InstanceDispatch dld;
            Vulkan::vk::Instance vk_instance = Vulkan::CreateInstance(
                    *driver_library, dld, VK_API_VERSION_1_1, Core::Frontend::WindowSystemType::Android);

            const auto physical_devices = vk_instance.EnumeratePhysicalDevices();
            if (!physical_devices.empty()) {
                const Vulkan::vk::PhysicalDevice physical_device(physical_devices[0], dld);
                const auto props = physical_device.GetProperties();
                model_name = props.deviceName;
            }
        }
    } catch (const std::exception& e) {
        LOG_WARNING(Frontend, "Failed to query GPU model: {}", e.what());
    }

    return cache_and_return(std::move(model_name));
#else
    return Common::Android::ToJString(env, "no-info");
#endif
}

jboolean Java_org_yuzu_yuzu_1emu_NativeLibrary_reloadKeys(JNIEnv* env, jclass clazz) {
    Core::Crypto::KeyManager::Instance().ReloadKeys();
    return static_cast<jboolean>(Core::Crypto::KeyManager::Instance().AreKeysLoaded());
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_unpauseEmulation(JNIEnv* env, jclass clazz) {
    EmulationSession::GetInstance().UnPauseEmulation();
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_pauseEmulation(JNIEnv* env, jclass clazz) {
    EmulationSession::GetInstance().PauseEmulation();
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_stopEmulation(JNIEnv* env, jclass clazz) {
    EmulationSession::GetInstance().HaltEmulation();
}

jboolean Java_org_yuzu_yuzu_1emu_NativeLibrary_isRunning(JNIEnv* env, jclass clazz) {
    return static_cast<jboolean>(EmulationSession::GetInstance().IsRunning());
}

jboolean Java_org_yuzu_yuzu_1emu_NativeLibrary_isPaused(JNIEnv* env, jclass clazz) {
    return static_cast<jboolean>(EmulationSession::GetInstance().IsPaused());
}

jobjectArray Java_org_yuzu_yuzu_1emu_NativeLibrary_getRuntimeCheats(JNIEnv* env, jclass clazz) {
    const auto cheats = EmulationSession::GetInstance().System().GetRuntimeCheats();
    const auto runtime_cheat_class = env->FindClass("org/yuzu/yuzu_emu/NativeLibrary$RuntimeCheat");
    const auto constructor = env->GetMethodID(runtime_cheat_class, "<init>", "(ILjava/lang/String;ZZII)V");
    auto result = env->NewObjectArray(static_cast<jsize>(cheats.size()), runtime_cheat_class, nullptr);
    for (jsize i = 0; i < static_cast<jsize>(cheats.size()); ++i) {
        const auto& cheat = cheats[i];
        const auto name = Common::Android::ToJString(env, cheat.name);
        const auto item = env->NewObject(runtime_cheat_class, constructor, static_cast<jint>(cheat.id), name,
                                         static_cast<jboolean>(cheat.enabled),
                                         static_cast<jboolean>(cheat.is_master),
                                         static_cast<jint>(cheat.type),
                                         static_cast<jint>(cheat.parent_id));
        env->SetObjectArrayElement(result, i, item);
        env->DeleteLocalRef(name);
        env->DeleteLocalRef(item);
    }
    env->DeleteLocalRef(runtime_cheat_class);
    return result;
}

jboolean Java_org_yuzu_yuzu_1emu_NativeLibrary_setRuntimeCheatEnabled(JNIEnv* env, jclass clazz,
                                                                      jint id, jboolean enabled) {
    return static_cast<jboolean>(EmulationSession::GetInstance().System().SetCheatEnabled(
        static_cast<u32>(id), static_cast<bool>(enabled)));
}

jbyteArray Java_org_yuzu_yuzu_1emu_NativeLibrary_getAppletCaptureBuffer(JNIEnv* env, jclass clazz) {
    using namespace VideoCore::Capture;
    if (!EmulationSession::GetInstance().IsRunning()) {
        return env->NewByteArray(0);
    }
    auto& system = EmulationSession::GetInstance().System();
    const std::size_t frame_bytes = static_cast<std::size_t>(LinearWidth) * LinearHeight * BytesPerPixel;
    std::vector<u8> linear(frame_bytes);
    bool captured = false;
    if (system.IsPoweredOn() && !system.Renderer().IsScreenshotPending()) {
        struct ScreenshotWait {
            std::mutex mtx;
            std::condition_variable cv;
            bool done{false};
            bool invert_y{false};
        };
        auto wait = std::make_shared<ScreenshotWait>();
        auto raw_bgra = std::make_shared<std::vector<u8>>(frame_bytes);
        system.Renderer().RequestScreenshot(
            raw_bgra->data(),
            [wait, raw_bgra](bool inv_y) {
                { std::scoped_lock lk{wait->mtx}; wait->invert_y = inv_y; wait->done = true; }
                wait->cv.notify_all();
            },
            VideoCore::Capture::Layout);
        system.GPU().RefreshPresent();
        std::unique_lock lk{wait->mtx};
        if (wait->cv.wait_for(lk, std::chrono::milliseconds(300), [&] { return wait->done; })) {
            const std::size_t row_bytes = static_cast<std::size_t>(LinearWidth) * BytesPerPixel;
            for (u32 y = 0; y < LinearHeight; ++y) {
                const u32 src_y = wait->invert_y ? (LinearHeight - 1U - y) : y;
                const u8* src = raw_bgra->data() + static_cast<std::size_t>(src_y) * row_bytes;
                u8* dst = linear.data() + static_cast<std::size_t>(y) * row_bytes;
                for (u32 x = 0; x < LinearWidth; ++x) {
                    const std::size_t off = static_cast<std::size_t>(x) * BytesPerPixel;
                    dst[off + 0] = src[off + 2]; dst[off + 1] = src[off + 1];
                    dst[off + 2] = src[off + 0]; dst[off + 3] = 0xFF;
                }
            }
            captured = true;
        }
    }
    if (!captured) {
        const auto tiled = system.GPU().GetAppletCaptureBuffer();
        if (tiled.size() < TiledSize) { return env->NewByteArray(0); }
        Tegra::Texture::UnswizzleTexture(linear, tiled, BytesPerPixel, LinearWidth, LinearHeight,
                                         LinearDepth, BlockHeight, BlockDepth);
    }
    auto buffer = env->NewByteArray(static_cast<jsize>(linear.size()));
    if (!buffer) { return env->NewByteArray(0); }
    env->SetByteArrayRegion(buffer, 0, static_cast<jsize>(linear.size()),
                            reinterpret_cast<const jbyte*>(linear.data()));
    return buffer;
}

jint Java_org_yuzu_yuzu_1emu_NativeLibrary_getAppletCaptureWidth(JNIEnv* env, jclass clazz) {
    return static_cast<jint>(VideoCore::Capture::LinearWidth);
}

jint Java_org_yuzu_yuzu_1emu_NativeLibrary_getAppletCaptureHeight(JNIEnv* env, jclass clazz) {
    return static_cast<jint>(VideoCore::Capture::LinearHeight);
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_initializeSystem(JNIEnv* env, jclass clazz,
                                                            jboolean reload) {
    // Initialize the emulated system.
    if (!reload) {
        EmulationSession::GetInstance().System().Initialize();
    }
    EmulationSession::GetInstance().InitializeSystem(reload);
}

jdoubleArray Java_org_yuzu_yuzu_1emu_NativeLibrary_getPerfStats(JNIEnv* env, jclass clazz) {
    jdoubleArray j_stats = env->NewDoubleArray(4);

    if (EmulationSession::GetInstance().IsRunning()) {
        const auto results = EmulationSession::GetInstance().PerfStats();

        double system_fps = results.system_fps;
        const double game_fps = results.average_game_fps;

        if (Settings::values.frame_gen.GetValue()) {
            const u32 mult = std::clamp<u32>(Settings::values.frame_gen_multiplier.GetValue(), 2, 4);
            system_fps = (game_fps > 0.0 ? game_fps : system_fps) * static_cast<double>(mult);
        }

        // Converting the structure into an array makes it easier to pass it to the frontend
        double stats[4] = {system_fps, game_fps, results.frametime,
                           results.emulation_speed};

        env->SetDoubleArrayRegion(j_stats, 0, 4, stats);
    }

    return j_stats;
}

jint Java_org_yuzu_yuzu_1emu_NativeLibrary_getShadersBuilding(JNIEnv* env, jclass clazz) {
    jint j_shaders = 0;

    if (EmulationSession::GetInstance().IsRunning()) {
        j_shaders = EmulationSession::GetInstance().ShadersBuilding();
    }

    return j_shaders;
}

jstring Java_org_yuzu_yuzu_1emu_NativeLibrary_getCpuBackend(JNIEnv* env, jclass clazz) {
    if (Settings::IsNceEnabled()) {
        return Common::Android::ToJString(env, "NCE");
    }

    return Common::Android::ToJString(env, "JIT");
}

jstring Java_org_yuzu_yuzu_1emu_NativeLibrary_getGpuDriver(JNIEnv* env, jobject jobj) {
    return Common::Android::ToJString(
        env, EmulationSession::GetInstance().System().GPU().Renderer().GetDeviceVendor());
}

jstring Java_org_yuzu_yuzu_1emu_NativeLibrary_getCpuSummary(JNIEnv* env, jobject /*jobj*/) {
    static std::string s_cached_cpu_summary;
    static std::mutex s_cpu_summary_mutex;
    {
        std::scoped_lock lk{s_cpu_summary_mutex};
        if (!s_cached_cpu_summary.empty()) {
            return Common::Android::ToJString(env, s_cached_cpu_summary);
        }
    }
    auto trim = [](std::string& s) {
        const auto start = s.find_first_not_of(" \t\r\n");
        const auto end = s.find_last_not_of(" \t\r\n");
        s = (start == std::string::npos) ? "" : s.substr(start, end - start + 1);
    };

    auto to_lower = [](std::string s) {
        for (auto& c : s) c = std::tolower(c);
        return s;
    };

    try {
        get_arm_cpu_name();
        constexpr const char* CPUINFO_PATH = "/proc/cpuinfo";
        std::string result;
        std::pair<u32, std::string> pretty_cpus = get_pretty_cpus();
        u32 threads = pretty_cpus.first;
        std::string cpus = pretty_cpus.second;

        fmt::format_to(std::back_inserter(result), "CPUs: {}\n{} Threads",
                       cpus, threads);

        FILE* f = std::fopen(CPUINFO_PATH, "r");
        if (!f) return Common::Android::ToJString(env, result);

        char buf[4096];

        if (f) {
            std::set<std::string> feature_set;
            while (std::fgets(buf, sizeof(buf), f)) {
                std::string line(buf);
                if (line.find("Features") == 0 || line.find("features") == 0) {
                    auto pos = line.find(':');
                    if (pos != std::string::npos) {
                        std::string feat_line = line.substr(pos + 1);
                        trim(feat_line);

                        std::istringstream iss(feat_line);
                        std::string feature;
                        while (iss >> feature) {
                            feature_set.insert(to_lower(feature));
                        }
                    }
                }
            }
            std::fclose(f);

            bool has_neon = feature_set.count("neon") || feature_set.count("asimd");
            bool has_fp = feature_set.count("fp") || feature_set.count("vfp");
            bool has_sve = feature_set.count("sve");
            bool has_sve2 = feature_set.count("sve2");
            bool has_crypto = feature_set.count("aes") || feature_set.count("sha1") ||
                             feature_set.count("sha2") || feature_set.count("pmull");
            bool has_dotprod = feature_set.count("asimddp") || feature_set.count("dotprod");
            bool has_i8mm = feature_set.count("i8mm");
            bool has_bf16 = feature_set.count("bf16");
            bool has_fp16 = feature_set.count("fphp") || feature_set.count("asimdhp");
            bool has_atomics = feature_set.count("atomics") || feature_set.count("lse");
            bool has_lse2 = feature_set.count("uscat");
            bool has_rcpc = feature_set.count("lrcpc");
            bool has_rcpc2 = feature_set.count("ilrcpc");
            bool has_flagm = feature_set.count("flagm");
            bool has_flagm2 = feature_set.count("flagm2");

            std::string features;
            if (has_neon || has_fp) {
                features += "NEON";
                if (has_dotprod) features += "+DP";
                if (has_i8mm) features += "+I8MM";
                if (has_bf16) features += "+BF16";
                if (has_fp16) features += "+FP16";
            }

            if (has_sve) {
                if (!features.empty()) features += " | ";
                features += "SVE";
                if (has_sve2) features += "2";
            }

            if (has_crypto) {
                if (!features.empty()) features += " | ";
                features += "Crypto";
            }

            if (has_atomics) {
                if (!features.empty()) features += " | ";
                features += "LSE";
                if (has_lse2) features += "2";
            }

            if (has_rcpc) {
                if (!features.empty()) features += " | ";
                features += "RCpc";
                if (has_rcpc2) features += "2";
            }

            if (has_flagm) {
                if (!features.empty()) features += " | ";
                features += "FlagM";
                if (has_flagm2) features += "2";
            }

            if (!features.empty()) {
                result += "\nFeatures: " + features;
            }
        }

        fmt::format_to(std::back_inserter(result), "\nLLVM CPU: {}", fallback_cpu_detection());
        {
            std::scoped_lock lk{s_cpu_summary_mutex};
            s_cached_cpu_summary = result;
        }
        return Common::Android::ToJString(env, result);
    } catch (const std::exception& e) {
        LOG_WARNING(Frontend, "Failed to collect CPU summary: {}", e.what());
        return Common::Android::ToJString(env, "Unknown");
    }
}


namespace {
constexpr u32 VENDOR_QUALCOMM = 0x5143;
constexpr u32 VENDOR_ARM = 0x13B5;

VkPhysicalDeviceProperties GetVulkanDeviceProperties() {
    return GetCachedSystemVulkanInfo().props;
}

bool GetVulkanMemoryModelSupport() {
    Common::DynamicLibrary library;
    if (!library.Open("libvulkan.so")) {
        return false;
    }

    Vulkan::vk::InstanceDispatch dld;
    const auto instance = Vulkan::CreateInstance(library, dld, VK_API_VERSION_1_1);
    const auto physical_devices = instance.EnumeratePhysicalDevices();
    if (physical_devices.empty()) {
        return false;
    }

    const Vulkan::vk::PhysicalDevice physical_device(physical_devices[0], dld);

    VkPhysicalDeviceVulkanMemoryModelFeatures memory_model{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES,
        .pNext = nullptr,
    };
    VkPhysicalDeviceFeatures2 features{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
        .pNext = &memory_model,
    };
    physical_device.GetFeatures2(features);

    return memory_model.vulkanMemoryModel == VK_TRUE;
}
} // namespace

jstring Java_org_yuzu_yuzu_1emu_NativeLibrary_getVulkanDriverVersion(JNIEnv* env, jobject jobj) {
    const auto props = GetVulkanDeviceProperties();
    const u32 driver_version = props.driverVersion;
    if (props.deviceID == 0 || driver_version == 0) {
        return Common::Android::ToJString(env, "N/A");
    }
    const u32 vendor_id = props.vendorID;
    std::string version_str;
    if (vendor_id == VENDOR_QUALCOMM) {
        version_str = fmt::format("{}.{}.{}", (driver_version >> 24) << 2,
                                  (driver_version >> 12) & 0xFFF, driver_version & 0xFFF);
    } else if (vendor_id == VENDOR_ARM && VK_API_VERSION_MAJOR(driver_version) > 10) {
        version_str = fmt::format("{}.{}.{}", (driver_version >> 22) & 0x3FF,
                                  (driver_version >> 12) & 0x3FF, driver_version & 0xFFF);
    } else {
        version_str = fmt::format("{}.{}.{}", VK_API_VERSION_MAJOR(driver_version),
                                  VK_API_VERSION_MINOR(driver_version), VK_API_VERSION_PATCH(driver_version));
    }
    return Common::Android::ToJString(env, version_str);
}

jstring Java_org_yuzu_yuzu_1emu_NativeLibrary_getVulkanApiVersion(JNIEnv* env, jobject jobj) {
    const auto props = GetVulkanDeviceProperties();
    if (props.deviceID == 0) {
        return Common::Android::ToJString(env, "N/A");
    }
    const u32 api_version = props.apiVersion;
    const u32 major = VK_API_VERSION_MAJOR(api_version);
    const u32 minor = VK_API_VERSION_MINOR(api_version);
    const u32 patch = VK_API_VERSION_PATCH(api_version);
    const u32 variant = VK_API_VERSION_VARIANT(api_version);
    const std::string version_str = variant > 0
        ? fmt::format("{}.{}.{}.{}", variant, major, minor, patch)
        : fmt::format("{}.{}.{}", major, minor, patch);
    return Common::Android::ToJString(env, version_str);
}

jboolean Java_org_yuzu_yuzu_1emu_NativeLibrary_supportsFrameGeneration(JNIEnv* env, jobject jobj) {
    return static_cast<jboolean>(true);
}

jstring Java_org_yuzu_yuzu_1emu_NativeLibrary_getGpuModel(JNIEnv* env, jobject jobj) {
    const auto props = GetVulkanDeviceProperties();
    const char* name = (props.deviceID == 0 || props.deviceName[0] == '\0') ? "Unknown" : props.deviceName;
    return Common::Android::ToJString(env, name);
}

jstring Java_org_yuzu_yuzu_1emu_NativeLibrary_getSystemDriverName(JNIEnv* env, jobject jobj) {
#ifdef ARCHITECTURE_arm64
    return Common::Android::ToJString(env, GetCachedSystemVulkanInfo().driver_name);
#else
    return Common::Android::ToJString(env, "generic");
#endif
}

jstring Java_org_yuzu_yuzu_1emu_NativeLibrary_getEmulationBuildId(JNIEnv* env, jclass clazz) {
    const auto build_id = EmulationSession::GetInstance().System().GetApplicationProcessBuildID();
    bool all_zero = true;
    for (auto b : build_id) {
        if (b != 0) {
            all_zero = false;
            break;
        }
    }
    if (all_zero) {
        return Common::Android::ToJString(env, "");
    }
    const auto bid_str = Common::HexToString(build_id, true);
    return Common::Android::ToJString(env, bid_str.size() >= 16 ? bid_str.substr(0, 16) : bid_str);
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_applySettings(JNIEnv* env, jobject jobj) {
    Settings::UpdateGPUAccuracy();
    Settings::UpdateRescalingInfo();
    auto& system = EmulationSession::GetInstance().System();
    system.ApplySettings();
    if (system.IsPoweredOn()) {
        system.GetAppletManager().OperationModeChanged();
    }
    system.HIDCore().ReloadInputDevices();
    EmulationSession::GetInstance().SurfaceChanged();
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_logSettings(JNIEnv* env, jobject jobj) {
    Settings::LogSettings();
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_refreshThreadPolicies(JNIEnv* env, jobject jobj) {
    Common::RefreshThreadPolicies();
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_flushMemoryCaches(JNIEnv* env, jobject jobj) {
    auto& system = EmulationSession::GetInstance().System();
    if (!system.IsPoweredOn()) {
        return;
    }
    system.GPU().Renderer().RequestMemoryFlush();
}

jboolean Java_org_yuzu_yuzu_1emu_NativeLibrary_getDebugKnobAt(JNIEnv* env, jobject jobj, jint index) {
    return static_cast<jboolean>(Settings::getDebugKnobAt(static_cast<u8>(index)));
}

static bool g_turbo_saved_limit_valid = false;
static bool g_turbo_saved_use_speed_limit = true;

void Java_org_yuzu_yuzu_1emu_NativeLibrary_setTurboSpeedLimit(JNIEnv *env, jobject jobj, jboolean enabled) {
    if (enabled) {
        if (!g_turbo_saved_limit_valid) {
            g_turbo_saved_use_speed_limit = Settings::values.use_speed_limit.GetValue();
            g_turbo_saved_limit_valid = true;
        }
        Settings::values.use_speed_limit.SetValue(true);
        Settings::SetSpeedMode(Settings::SpeedMode::Turbo);
    } else {
        Settings::SetSpeedMode(Settings::SpeedMode::Standard);
        if (g_turbo_saved_limit_valid) {
            Settings::values.use_speed_limit.SetValue(g_turbo_saved_use_speed_limit);
            g_turbo_saved_limit_valid = false;
        }
    }
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_setSlowSpeedLimit(JNIEnv *env, jobject jobj, jboolean enabled) {
    if (enabled) {
        if (!g_turbo_saved_limit_valid) {
            g_turbo_saved_use_speed_limit = Settings::values.use_speed_limit.GetValue();
            g_turbo_saved_limit_valid = true;
        }
        Settings::values.use_speed_limit.SetValue(true);
        Settings::SetSpeedMode(Settings::SpeedMode::Slow);
    } else {
        Settings::SetSpeedMode(Settings::SpeedMode::Standard);
        if (g_turbo_saved_limit_valid) {
            Settings::values.use_speed_limit.SetValue(g_turbo_saved_use_speed_limit);
            g_turbo_saved_limit_valid = false;
        }
    }
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_setStandardSpeedLimit(JNIEnv *env, jobject jobj, jboolean enabled) {
    g_turbo_saved_limit_valid = false;
    Settings::values.use_speed_limit.SetValue(enabled);
    if (enabled) {
        Settings::SetSpeedMode(Settings::SpeedMode::Standard);
    }
}

jboolean Java_org_yuzu_yuzu_1emu_NativeLibrary_isTurboMode(JNIEnv *env, jobject jobj) {
    return Settings::values.current_speed_mode.GetValue() == Settings::SpeedMode::Turbo;
}

jboolean Java_org_yuzu_yuzu_1emu_NativeLibrary_isSlowMode(JNIEnv *env, jobject jobj) {
    return Settings::values.current_speed_mode.GetValue() == Settings::SpeedMode::Slow;
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_run(JNIEnv* env, jobject jobj, jstring j_path,
                                               jint j_program_index,
                                               jboolean j_frontend_initiated) {
    const std::string path = Common::Android::GetJString(env, j_path);

    const Core::SystemResultStatus result{
        RunEmulation(path, j_program_index, j_frontend_initiated)};
    if (result != Core::SystemResultStatus::Success) {
        env->CallStaticVoidMethod(Common::Android::GetNativeLibraryClass(),
                                  Common::Android::GetExitEmulationActivity(),
                                  static_cast<int>(result));
    }
}

jstring Java_org_yuzu_yuzu_1emu_NativeLibrary_getLastLoadError(JNIEnv* env, jobject jobj) {
    return Common::Android::ToJString(env, Core::GetLastLoadError());
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_logDeviceInfo(JNIEnv* env, jclass clazz) {
    LOG_INFO(Frontend, "eden Version: {}-{}", Common::g_scm_branch, Common::g_scm_desc);
    LOG_INFO(Frontend, "Host OS: Android API level {}", android_get_device_api_level());
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_submitInlineKeyboardText(JNIEnv* env, jclass clazz,
                                                                    jstring j_text) {
    const std::u16string input = Common::UTF8ToUTF16(Common::Android::GetJString(env, j_text));
    EmulationSession::GetInstance().SoftwareKeyboard()->SubmitInlineKeyboardText(input);
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_submitInlineKeyboardInput(JNIEnv* env, jclass clazz,
                                                                     jint j_key_code) {
    EmulationSession::GetInstance().SoftwareKeyboard()->SubmitInlineKeyboardInput(j_key_code);
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_initializeEmptyUserDirectory(JNIEnv* env,
                                                                        jobject instance) {
    const auto nand_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir);
    auto vfs_nand_dir = EmulationSession::GetInstance().System().GetFilesystem()->OpenDirectory(
        Common::FS::PathToUTF8String(nand_dir), FileSys::OpenMode::Read);

    const auto user_id = EmulationSession::GetInstance().System().GetProfileManager().GetUser(
        static_cast<std::size_t>(0));
    ASSERT(user_id);

    const auto user_save_data_path = FileSys::SaveDataFactory::GetFullPath(
        {}, vfs_nand_dir, FileSys::SaveDataSpaceId::User, FileSys::SaveDataType::Account, 1,
        user_id->AsU128(), 0);

    const auto full_path = Common::FS::ConcatPathSafe(nand_dir, user_save_data_path);
    if (!Common::FS::CreateParentDirs(full_path)) {
        LOG_WARNING(Frontend, "Failed to create full path of the default user's save directory");
    }
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_playTimeManagerInit(JNIEnv* env, jobject obj) {
    // for some reason the full user directory isnt initialized in Android, so we need to create it
    const auto play_time_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::PlayTimeDir);
    if (!Common::FS::IsDir(play_time_dir) && !Common::FS::CreateDir(play_time_dir))
        LOG_WARNING(Frontend, "Failed to create play time directory");

    play_time_manager = std::make_unique<PlayTime::PlayTimeManager>();
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_playTimeManagerStart(JNIEnv* env, jobject obj) {
    if (play_time_manager) {
        play_time_manager->SetProgramId(EmulationSession::GetInstance().System().GetApplicationProcessProgramID());
        play_time_manager->Start();
    }
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_playTimeManagerStop(JNIEnv* env, jobject obj) {
    if (play_time_manager)
        play_time_manager->Stop();
}

jlong Java_org_yuzu_yuzu_1emu_NativeLibrary_playTimeManagerGetPlayTime(JNIEnv* env, jobject obj, jstring jprogramId) {
    if (play_time_manager) {
        u64 program_id = EmulationSession::GetProgramId(env, jprogramId);
        return play_time_manager->GetPlayTime(program_id);
    }
    return 0UL;
}

jlong Java_org_yuzu_yuzu_1emu_NativeLibrary_playTimeManagerGetCurrentTitleId(JNIEnv* env,
                                                                             jobject obj) {
    return EmulationSession::GetInstance().System().GetApplicationProcessProgramID();
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_playTimeManagerResetProgramPlayTime(JNIEnv* env, jobject obj,
                                                                jstring jprogramId) {
    if (play_time_manager) {
        u64 program_id = EmulationSession::GetProgramId(env, jprogramId);
        play_time_manager->ResetProgramPlayTime(program_id);
    }
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_playTimeManagerSetPlayTime(JNIEnv* env, jobject obj,
                                                                jstring jprogramId, jlong playTimeSeconds) {
    if (play_time_manager) {
        u64 program_id = EmulationSession::GetProgramId(env, jprogramId);
        play_time_manager->SetPlayTime(program_id, u64(playTimeSeconds));
    }
}

jstring Java_org_yuzu_yuzu_1emu_NativeLibrary_getAppletLaunchPath(JNIEnv* env, jclass clazz,
                                                                  jlong jid) {
    auto bis_system =
        EmulationSession::GetInstance().System().GetFileSystemController().GetSystemNANDContents();
    if (!bis_system) {
        return Common::Android::ToJString(env, "");
    }

    auto applet_nca =
        bis_system->GetEntry(static_cast<u64>(jid), FileSys::ContentRecordType::Program);
    if (!applet_nca) {
        return Common::Android::ToJString(env, "");
    }

    return Common::Android::ToJString(env, applet_nca->GetFullPath());
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_setCurrentAppletId(JNIEnv* env, jclass clazz,
                                                              jint jappletId) {
    EmulationSession::GetInstance().SetAppletId(jappletId);
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_setCabinetMode(JNIEnv* env, jclass clazz,
                                                          jint jcabinetMode) {
    EmulationSession::GetInstance().System().GetFrontendAppletHolder().SetCabinetMode(
        static_cast<Service::NFP::CabinetMode>(jcabinetMode));
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_reloadCheats(JNIEnv* env, jclass clazz) {
    if (!EmulationSession::GetInstance().IsRunning()) {
        return;
    }
    auto& system = EmulationSession::GetInstance().System();
    const u64 title_id = system.GetApplicationProcessProgramID();
    if (title_id == 0) {
        return;
    }
    const auto build_id = system.GetApplicationProcessBuildID();
    const auto patch_manager = FileSys::PatchManager(title_id, system.GetFileSystemController(), system.GetContentProvider());
    auto cheats = patch_manager.CreateCheatList(build_id);
    const size_t cheat_count = cheats.cheats.size();

    if (system.HasCheatEngine()) {
        system.ReloadCheatList(std::move(cheats));
    } else if (auto* const process = system.ApplicationProcess(); process != nullptr) {
        system.RegisterCheatList(*process, std::move(cheats), build_id, system.GetMainNsoBase(),
                                 system.GetMainNsoSize());
    }
    LOG_INFO(Frontend, "Reloaded {} cheats for title_id={:016X}", cheat_count, title_id);
}

bool isFirmwarePresent() {
    return FirmwareManager::CheckFirmwarePresence(EmulationSession::GetInstance().System());
}

jboolean Java_org_yuzu_yuzu_1emu_NativeLibrary_isFirmwareAvailable(JNIEnv* env, jclass clazz) {
    return isFirmwarePresent();
}

jstring Java_org_yuzu_yuzu_1emu_NativeLibrary_firmwareVersion(JNIEnv* env, jclass clazz) {
    const auto pair = FirmwareManager::GetFirmwareVersion(EmulationSession::GetInstance().System());
    const auto firmware_data = pair.first;
    const auto result = pair.second;

    if (result.IsError() || !isFirmwarePresent()) {
        return Common::Android::ToJString(env, "N/A");
    }

    const std::string display_version(firmware_data.display_version.data());
    const std::string display_title(firmware_data.display_title.data());

    LOG_INFO(Frontend, "Installed firmware: {}", display_title);

    return Common::Android::ToJString(env, display_version);
}

jboolean Java_org_yuzu_yuzu_1emu_NativeLibrary_gameRequiresFirmware(JNIEnv* env, jclass clazz, jstring jprogramId) {
    auto program_id = EmulationSession::GetProgramId(env, jprogramId);

    return FirmwareManager::GameRequiresFirmware(program_id);
}

jint Java_org_yuzu_yuzu_1emu_NativeLibrary_installKeys(JNIEnv* env, jclass clazz, jstring jpath, jstring jext) {
    const auto path = Common::Android::GetJString(env, jpath);
    const auto ext = Common::Android::GetJString(env, jext);

    return static_cast<int>(FirmwareManager::InstallKeys(path, ext));
}

jstring Java_org_yuzu_yuzu_1emu_NativeLibrary_getLosslessDllPath(JNIEnv* env, jclass clazz) {
#ifdef HAS_LSFG
    const auto path = VideoCore::FrameGen::GetLosslessDllPath();
    return Common::Android::ToJString(env, Common::FS::PathToUTF8String(path));
#else
    const auto path = Common::FS::GetEdenPath(Common::FS::EdenPath::LosslessDir) / "LosslessScaling.dll";
    return Common::Android::ToJString(env, Common::FS::PathToUTF8String(path));
#endif
}

jint Java_org_yuzu_yuzu_1emu_NativeLibrary_validateLosslessDll(JNIEnv* env, jclass clazz) {
#ifdef HAS_LSFG
    return static_cast<jint>(VideoCore::FrameGen::GetInstalledLosslessStatus());
#else
    return static_cast<jint>(VideoCore::FrameGen::LosslessStatus::NotInstalled);
#endif
}

jint Java_org_yuzu_yuzu_1emu_NativeLibrary_prepareLosslessDll(JNIEnv* env, jclass clazz) {
#ifdef HAS_LSFG
    return static_cast<jint>(VideoCore::FrameGen::BuildShaderCache());
#else
    return static_cast<jint>(VideoCore::FrameGen::LosslessStatus::NotInstalled);
#endif
}

jboolean Java_org_yuzu_yuzu_1emu_NativeLibrary_removeLosslessDll(JNIEnv* env, jclass clazz) {
#ifdef HAS_LSFG
    Settings::values.frame_gen.SetValue(false);
    return static_cast<jboolean>(VideoCore::FrameGen::RemoveInstalledLosslessDll());
#else
    return static_cast<jboolean>(false);
#endif
}

jobjectArray Java_org_yuzu_yuzu_1emu_NativeLibrary_getPatchesForFile(JNIEnv* env, jobject jobj,
                                                                     jstring jpath,
                                                                     jstring jprogramId) {
    const auto path = Common::Android::GetJString(env, jpath);
    const auto vFile =
        Core::GetGameFileFromPath(EmulationSession::GetInstance().System().GetFilesystem(), path);
    if (vFile == nullptr) {
        return nullptr;
    }

    auto& system = EmulationSession::GetInstance().System();
    auto program_id = EmulationSession::GetProgramId(env, jprogramId);
    const FileSys::PatchManager pm{program_id, system.GetFileSystemController(),
                                   system.GetContentProvider()};
    const auto loader = Loader::GetLoader(system, vFile);

    FileSys::VirtualFile update_raw;
    loader->ReadUpdateRaw(update_raw);

    auto patches = pm.GetPatches(update_raw);
    jobjectArray jpatchArray =
        env->NewObjectArray(patches.size(), Common::Android::GetPatchClass(), nullptr);
    int i = 0;
    for (const auto& patch : patches) {
        jobject jpatch = env->NewObject(
            Common::Android::GetPatchClass(), Common::Android::GetPatchConstructor(), patch.enabled,
            Common::Android::ToJString(env, patch.name),
            Common::Android::ToJString(env, patch.version), static_cast<jint>(patch.type),
            Common::Android::ToJString(env, std::to_string(patch.program_id)),
            Common::Android::ToJString(env, std::to_string(patch.title_id)),
            static_cast<jlong>(patch.numeric_version), static_cast<jint>(patch.source));
        env->SetObjectArrayElement(jpatchArray, i, jpatch);
        ++i;
    }
    return jpatchArray;
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_removeUpdate(JNIEnv* env, jobject jobj,
                                                        jstring jprogramId) {
    auto program_id = EmulationSession::GetProgramId(env, jprogramId);
    ContentManager::RemoveUpdate(EmulationSession::GetInstance().System().GetFileSystemController(),
                                 program_id);
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_removeDLC(JNIEnv* env, jobject jobj,
                                                     jstring jprogramId) {
    auto program_id = EmulationSession::GetProgramId(env, jprogramId);
    ContentManager::RemoveAllDLC(EmulationSession::GetInstance().System(), program_id);
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_removeMod(JNIEnv* env, jobject jobj, jstring jprogramId,
                                                     jstring jname) {
    auto program_id = EmulationSession::GetProgramId(env, jprogramId);
    ContentManager::RemoveMod(EmulationSession::GetInstance().System().GetFileSystemController(),
                              program_id, Common::Android::GetJString(env, jname));
}

jobjectArray Java_org_yuzu_yuzu_1emu_NativeLibrary_verifyInstalledContents(JNIEnv* env,
                                                                           jobject jobj,
                                                                           jobject jcallback) {
    auto jlambdaClass = env->GetObjectClass(jcallback);
    auto jlambdaInvokeMethod = env->GetMethodID(
        jlambdaClass, "invoke", "(Ljava/lang/Object;Ljava/lang/Object;)Ljava/lang/Object;");
    const auto callback = [env, jcallback, jlambdaInvokeMethod](size_t max, size_t progress) {
        auto jwasCancelled = env->CallObjectMethod(jcallback, jlambdaInvokeMethod,
                                                   Common::Android::ToJLong(env, static_cast<s64>(max)),
                                                   Common::Android::ToJLong(env, static_cast<s64>(progress)));
        return Common::Android::GetJBoolean(env, jwasCancelled);
    };

    auto& session = EmulationSession::GetInstance();
    std::vector<std::string> result = ContentManager::VerifyInstalledContents(
        session.System(), *session.GetContentProvider(), callback);
    jobjectArray jresult = env->NewObjectArray(result.size(), Common::Android::GetStringClass(),
                                               Common::Android::ToJString(env, ""));
    for (size_t i = 0; i < result.size(); ++i) {
        env->SetObjectArrayElement(jresult, i, Common::Android::ToJString(env, result[i]));
    }
    return jresult;
}

jint Java_org_yuzu_yuzu_1emu_NativeLibrary_verifyGameContents(JNIEnv* env, jobject jobj,
                                                              jstring jpath, jobject jcallback) {
    auto jlambdaClass = env->GetObjectClass(jcallback);
    auto jlambdaInvokeMethod = env->GetMethodID(
        jlambdaClass, "invoke", "(Ljava/lang/Object;Ljava/lang/Object;)Ljava/lang/Object;");
    const auto callback = [env, jcallback, jlambdaInvokeMethod](size_t max, size_t progress) {
        auto jwasCancelled = env->CallObjectMethod(jcallback, jlambdaInvokeMethod,
                                                   Common::Android::ToJLong(env, static_cast<s64>(max)),
                                                   Common::Android::ToJLong(env, static_cast<s64>(progress)));
        return Common::Android::GetJBoolean(env, jwasCancelled);
    };
    auto& session = EmulationSession::GetInstance();
    return static_cast<jint>(ContentManager::VerifyGameContents(
        session.System(), Common::Android::GetJString(env, jpath), callback));
}

jstring Java_org_yuzu_yuzu_1emu_NativeLibrary_getSavePath(JNIEnv* env, jobject jobj,
                                                          jstring jprogramId) {
    auto program_id = EmulationSession::GetProgramId(env, jprogramId);
    if (program_id == 0) {
        return Common::Android::ToJString(env, "");
    }

    auto& system = EmulationSession::GetInstance().System();

    Service::Account::ProfileManager manager;
    // TODO: Pass in a selected user once we get the relevant UI working
    const auto user_id = manager.GetUser(static_cast<std::size_t>(0));
    ASSERT(user_id);

    const auto saveDir = Common::FS::GetEdenPath(Common::FS::EdenPath::SaveDir);
    auto vfsSaveDir = system.GetFilesystem()->OpenDirectory(Common::FS::PathToUTF8String(saveDir),
                                                            FileSys::OpenMode::Read);

    const auto user_save_data_path = FileSys::SaveDataFactory::GetFullPath(
        {}, vfsSaveDir, FileSys::SaveDataSpaceId::User, FileSys::SaveDataType::Account, program_id,
        user_id->AsU128(), 0);
    return Common::Android::ToJString(env, user_save_data_path);
}

jstring Java_org_yuzu_yuzu_1emu_NativeLibrary_getDefaultProfileSaveDataRoot(JNIEnv* env,
                                                                            jobject jobj,
                                                                            jboolean jfuture) {
    Service::Account::ProfileManager manager;
    // TODO: Pass in a selected user once we get the relevant UI working
    const auto user_id = manager.GetUser(static_cast<std::size_t>(0));
    ASSERT(user_id);

    const auto user_save_data_root =
        FileSys::SaveDataFactory::GetUserGameSaveDataRoot(user_id->AsU128(), jfuture);
    return Common::Android::ToJString(env, user_save_data_root);
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_addFileToFilesystemProvider(JNIEnv* env, jobject jobj,
                                                                       jstring jpath) {
    EmulationSession::GetInstance().ConfigureFilesystemProvider(
        Common::Android::GetJString(env, jpath));
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_addGameFolderFileToFilesystemProvider(
    JNIEnv* env, jobject jobj, jstring jpath) {
    EmulationSession::GetInstance().ConfigureFilesystemProviderFromGameFolder(
        Common::Android::GetJString(env, jpath));
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_clearFilesystemProvider(JNIEnv* env, jobject jobj) {
    EmulationSession::GetInstance().GetContentProvider()->ClearAllEntries();
}

jboolean Java_org_yuzu_yuzu_1emu_NativeLibrary_areKeysPresent(JNIEnv* env, jobject jobj) {
    auto& system = EmulationSession::GetInstance().System();
    system.GetFileSystemController().CreateFactories(*system.GetFilesystem());
    return ContentManager::AreKeysPresent();
}

jint Java_org_yuzu_yuzu_1emu_NativeLibrary_getVirtualAmiiboState(JNIEnv* env, jobject jobj) {
    if (!EmulationSession::GetInstance().IsRunning()) {
        return static_cast<jint>(InputCommon::VirtualAmiibo::State::Disabled);
    }

    auto* virtual_amiibo =
        EmulationSession::GetInstance().GetInputSubsystem().GetVirtualAmiibo();
    if (virtual_amiibo == nullptr) {
        return static_cast<jint>(InputCommon::VirtualAmiibo::State::Disabled);
    }

    return static_cast<jint>(virtual_amiibo->GetCurrentState());
}

jint Java_org_yuzu_yuzu_1emu_NativeLibrary_loadAmiibo(JNIEnv* env, jobject jobj,
                                                      jbyteArray jdata) {
    if (!EmulationSession::GetInstance().IsRunning() || jdata == nullptr) {
        return static_cast<jint>(InputCommon::VirtualAmiibo::Info::WrongDeviceState);
    }

    auto* virtual_amiibo =
        EmulationSession::GetInstance().GetInputSubsystem().GetVirtualAmiibo();
    if (virtual_amiibo == nullptr) {
        return static_cast<jint>(InputCommon::VirtualAmiibo::Info::Unknown);
    }

    const jsize length = env->GetArrayLength(jdata);
    std::vector<u8> bytes(static_cast<std::size_t>(length));
    if (length > 0) {
        env->GetByteArrayRegion(jdata, 0, length,
                                reinterpret_cast<jbyte*>(bytes.data()));
    }

    const auto info =
        virtual_amiibo->LoadAmiibo(std::span<u8>(bytes.data(), bytes.size()));
    return static_cast<jint>(info);
}

jint Java_org_yuzu_yuzu_1emu_NativeLibrary_closeAmiibo(JNIEnv* env, jobject jobj) {
    if (!EmulationSession::GetInstance().IsRunning()) {
        return static_cast<jint>(InputCommon::VirtualAmiibo::Info::WrongDeviceState);
    }

    auto* virtual_amiibo =
        EmulationSession::GetInstance().GetInputSubsystem().GetVirtualAmiibo();
    if (virtual_amiibo == nullptr) {
        return static_cast<jint>(InputCommon::VirtualAmiibo::Info::Unknown);
    }

    const auto info = virtual_amiibo->CloseAmiibo();
    return static_cast<jint>(info);
}

JNIEXPORT void JNICALL
Java_org_yuzu_yuzu_1emu_NativeLibrary_initMultiplayer(
        JNIEnv* env, [[maybe_unused]] jobject obj) {
    if (multiplayer) {
        return;
    }

    announce_multiplayer_session = std::make_shared<Core::AnnounceMultiplayerSession>();

    multiplayer = std::make_unique<AndroidMultiplayer>(s_instance.System(), announce_multiplayer_session);
    multiplayer->NetworkInit();
}

JNIEXPORT jobjectArray JNICALL
Java_org_yuzu_yuzu_1emu_network_NetPlayManager_netPlayGetPublicRooms(
        JNIEnv *env, [[maybe_unused]] jobject obj) {
    return Common::Android::ToJStringArray(env, multiplayer->NetPlayGetPublicRooms());
}

JNIEXPORT jint JNICALL Java_org_yuzu_yuzu_1emu_network_NetPlayManager_netPlayCreateRoom(
        JNIEnv* env, [[maybe_unused]] jobject obj, jstring ipaddress, jint port,
        jstring username, jstring preferredGameName, jlong preferredGameId, jstring password,
        jstring room_name, jint max_players, jboolean isPublic) {
    return static_cast<jint>(
            multiplayer->NetPlayCreateRoom(Common::Android::GetJString(env, ipaddress), port,
                              Common::Android::GetJString(env, username), Common::Android::GetJString(env, preferredGameName),
                              preferredGameId,Common::Android::GetJString(env, password),
                              Common::Android::GetJString(env, room_name), max_players, isPublic));
}

JNIEXPORT jint JNICALL Java_org_yuzu_yuzu_1emu_network_NetPlayManager_netPlayJoinRoom(
        JNIEnv* env, [[maybe_unused]] jobject obj, jstring ipaddress, jint port,
        jstring username, jstring password) {
    return static_cast<jint>(
            multiplayer->NetPlayJoinRoom(Common::Android::GetJString(env, ipaddress), port,
                            Common::Android::GetJString(env, username), Common::Android::GetJString(env, password)));
}

JNIEXPORT jobjectArray JNICALL
Java_org_yuzu_yuzu_1emu_network_NetPlayManager_netPlayRoomInfo(
        JNIEnv* env, [[maybe_unused]] jobject obj) {
    return Common::Android::ToJStringArray(env, multiplayer->NetPlayRoomInfo());
}

JNIEXPORT jboolean JNICALL
Java_org_yuzu_yuzu_1emu_network_NetPlayManager_netPlayIsJoined(
        [[maybe_unused]] JNIEnv* env, [[maybe_unused]] jobject obj) {
    return multiplayer->NetPlayIsJoined();
}

JNIEXPORT jboolean JNICALL
Java_org_yuzu_yuzu_1emu_network_NetPlayManager_netPlayIsHostedRoom(
        [[maybe_unused]] JNIEnv* env, [[maybe_unused]] jobject obj) {
    return multiplayer->NetPlayIsHostedRoom();
}

JNIEXPORT void JNICALL
Java_org_yuzu_yuzu_1emu_network_NetPlayManager_netPlaySendMessage(
        JNIEnv* env, [[maybe_unused]] jobject obj, jstring msg) {
    multiplayer->NetPlaySendMessage(Common::Android::GetJString(env, msg));
}

JNIEXPORT void JNICALL Java_org_yuzu_yuzu_1emu_network_NetPlayManager_netPlayKickUser(
        JNIEnv* env, [[maybe_unused]] jobject obj, jstring username) {
    multiplayer->NetPlayKickUser(Common::Android::GetJString(env, username));
}

JNIEXPORT void JNICALL Java_org_yuzu_yuzu_1emu_network_NetPlayManager_netPlayLeaveRoom(
        [[maybe_unused]] JNIEnv* env, [[maybe_unused]] jobject obj) {
    multiplayer->NetPlayLeaveRoom();
}

JNIEXPORT jboolean JNICALL
Java_org_yuzu_yuzu_1emu_network_NetPlayManager_netPlayIsModerator(
        [[maybe_unused]] JNIEnv* env, [[maybe_unused]] jobject obj) {
    return multiplayer->NetPlayIsModerator();
}

JNIEXPORT jobjectArray JNICALL
Java_org_yuzu_yuzu_1emu_network_NetPlayManager_netPlayGetBanList(
        JNIEnv* env, [[maybe_unused]] jobject obj) {
    return Common::Android::ToJStringArray(env, multiplayer->NetPlayGetBanList());
}

JNIEXPORT void JNICALL Java_org_yuzu_yuzu_1emu_network_NetPlayManager_netPlayBanUser(
        JNIEnv* env, [[maybe_unused]] jobject obj, jstring username) {
    multiplayer->NetPlayBanUser(Common::Android::GetJString(env, username));
}

JNIEXPORT void JNICALL Java_org_yuzu_yuzu_1emu_network_NetPlayManager_netPlayUnbanUser(
        JNIEnv* env, [[maybe_unused]] jobject obj, jstring username) {
    multiplayer->NetPlayUnbanUser(Common::Android::GetJString(env, username));
}

JNIEXPORT void JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_updatePowerState(
        JNIEnv* env,
        jobject,
        jint percentage,
        jboolean isCharging,
        jboolean hasBattery) {

    g_battery_percentage.store(percentage, std::memory_order_relaxed);
    g_is_charging.store(isCharging, std::memory_order_relaxed);
    g_has_battery.store(hasBattery, std::memory_order_relaxed);
}

JNIEXPORT jboolean JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_isUpdateCheckerEnabled(
        JNIEnv* env,
        jobject obj) {
#ifdef ENABLE_UPDATE_CHECKER
    return JNI_TRUE;
#else
    return JNI_FALSE;
#endif
    }

JNIEXPORT jboolean JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_isNightlyBuild(
    JNIEnv* env,
    jobject obj) {
#ifdef NIGHTLY_BUILD
    return JNI_TRUE;
#else
    return JNI_FALSE;
#endif
}

#ifdef ENABLE_UPDATE_CHECKER


JNIEXPORT jobject JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_checkForUpdate(
        JNIEnv* env,
        jobject obj) {
    std::optional<Common::Net::Release> release = UpdateChecker::GetUpdate();
    if (!release) return nullptr;

    const std::string tag = release->tag;
    const std::string title = release->title;
    const std::string body = release->body;
    const std::string url = release->html_url;

    // Android *should* only ever define a single asset.
    // If not, something has gone wrong, but the Kotlin side can handle it.
    const auto assets = release->GetPlatformAssets();

    jclass updateResultClass = env->FindClass("org/yuzu/yuzu_emu/NativeLibrary$UpdateResult");
    if (!updateResultClass) {
        LOG_ERROR(Frontend, "Could not find UpdateResult class");
        return nullptr;
    }

    jmethodID updateResultCtor = env->GetMethodID(updateResultClass, "<init>", "()V");

    if (!updateResultCtor) {
        LOG_ERROR(Frontend, "Could not find UpdateResult ctor");
        env->DeleteLocalRef(updateResultClass);
        return nullptr;
    }

    jmethodID setTag = env->GetMethodID(updateResultClass, "setTag", "(Ljava/lang/String;)V");
    jmethodID setTitle = env->GetMethodID(updateResultClass, "setTitle", "(Ljava/lang/String;)V");
    jmethodID setBody = env->GetMethodID(updateResultClass, "setBody", "(Ljava/lang/String;)V");
    jmethodID setUrl = env->GetMethodID(updateResultClass, "setUrl", "(Ljava/lang/String;)V");
    jmethodID addAsset = env->GetMethodID(updateResultClass, "addAsset", "(Ljava/lang/String;)V");

    jobject updateResult = env->NewObject(updateResultClass, updateResultCtor);

    LOG_DEBUG(Frontend, "Tag: {}", tag);
    LOG_DEBUG(Frontend, "Title: {}", title);
    LOG_DEBUG(Frontend, "Body: {}", body);
    LOG_DEBUG(Frontend, "Url: {}", url);

    const auto jtag = Common::Android::ToJString(env, tag);
    const auto jtitle = Common::Android::ToJString(env, title);
    const auto jbody = Common::Android::ToJString(env, body);
    const auto jurl = Common::Android::ToJString(env, url);

    env->CallVoidMethod(updateResult, setTag, jtag);
    env->CallVoidMethod(updateResult, setTitle, jtitle);
    env->CallVoidMethod(updateResult, setBody, jbody);
    env->CallVoidMethod(updateResult, setUrl, jurl);

    for (const std::string& raw_asset : release->assets) {
        if (!raw_asset.empty()) {
            const auto jaurl = Common::Android::ToJString(env, raw_asset);
            env->CallVoidMethod(updateResult, addAsset, jaurl);
            env->DeleteLocalRef(jaurl);
        }
    }
    if (release->assets.empty()) {
        for (const Common::Net::Asset &a : assets) {
            const auto jaurl = Common::Android::ToJString(env, a.path);
            env->CallVoidMethod(updateResult, addAsset, jaurl);
            env->DeleteLocalRef(jaurl);
        }
    }

    env->DeleteLocalRef(jtag);
    env->DeleteLocalRef(jtitle);
    env->DeleteLocalRef(jbody);
    env->DeleteLocalRef(jurl);

    env->DeleteLocalRef(updateResultClass);

    return updateResult;
}

#endif

extern "C" JNIEXPORT jstring JNICALL
Java_org_yuzu_yuzu_1emu_NativeLibrary_getActiveVulkanDriverSummary(JNIEnv* env, [[maybe_unused]] jclass clazz) {
    std::string summary = Vulkan::GetActiveVulkanDriverSummary();
    return env->NewStringUTF(summary.c_str());
}

JNIEXPORT jstring JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_getBuildVersion(
        JNIEnv* env,
        [[maybe_unused]] jobject obj) {
    return env->NewStringUTF(Common::g_build_version);
}

JNIEXPORT jobjectArray JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_getAllUsers(
        JNIEnv* env,
        [[maybe_unused]] jobject obj) {
    auto& manager = EmulationSession::GetInstance().System().GetProfileManager();

    manager.ResetUserSaveFile();

    if (manager.GetUserCount() == 0) {
        manager.CreateNewUser(Common::UUID::MakeRandom(), "STORM");
        manager.WriteUserSaveFile();
    }

    const auto& users = manager.GetAllUsers();

    jclass string_class = env->FindClass("java/lang/String");
    if (!string_class) {
        return env->NewObjectArray(0, env->FindClass("java/lang/Object"), nullptr);
    }

    jsize valid_count = 0;
    for (const auto& user : users) {
        if (user.IsValid()) {
            valid_count++;
        }
    }

    jobjectArray result = env->NewObjectArray(valid_count, string_class, nullptr);
    if (!result) {
        return env->NewObjectArray(0, string_class, nullptr);
    }

    // fill array sequentially with only valid users
    jsize array_index = 0;
    for (const auto& user : users) {
        if (user.IsValid()) {
            jstring uuid_str = env->NewStringUTF(user.FormattedString().c_str());
            if (uuid_str) {
                env->SetObjectArrayElement(result, array_index++, uuid_str);
            }
        }
    }

    return result;
}

JNIEXPORT jstring JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_getUserUsername(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jstring juuid) {
    auto& manager = EmulationSession::GetInstance().System().GetProfileManager();
    const auto uuid_string = Common::Android::GetJString(env, juuid);
    const auto uuid = Common::UUID{uuid_string};

    Service::Account::ProfileBase profile{};
    if (!manager.GetProfileBase(uuid, profile)) {
        jstring result = env->NewStringUTF("");
        return result ? result : env->NewStringUTF("");
    }

    const auto text = Common::StringFromFixedZeroTerminatedBuffer(
        reinterpret_cast<const char*>(profile.username.data()), profile.username.size());
    jstring result = env->NewStringUTF(text.c_str());
    return result ? result : env->NewStringUTF("");
}

JNIEXPORT jlong JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_getUserCount(
        JNIEnv* env,
        [[maybe_unused]] jobject obj) {
    auto& manager = EmulationSession::GetInstance().System().GetProfileManager();
    return static_cast<jlong>(manager.GetUserCount());
}

JNIEXPORT jboolean JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_canCreateUser(
        JNIEnv* env,
        [[maybe_unused]] jobject obj) {
    auto& manager = EmulationSession::GetInstance().System().GetProfileManager();
    return manager.CanSystemRegisterUser();
}

JNIEXPORT jboolean JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_createUser(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jstring juuid,
        jstring jusername) {
    auto& manager = EmulationSession::GetInstance().System().GetProfileManager();
    const auto uuid_string = Common::Android::GetJString(env, juuid);
    const auto username = Common::Android::GetJString(env, jusername);
    const auto uuid = Common::UUID{uuid_string};

    const auto result = manager.CreateNewUser(uuid, username);
    if (result.IsSuccess()) {
        manager.WriteUserSaveFile();
        return true;
    }
    return false;
}

JNIEXPORT jboolean JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_updateUserUsername(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jstring juuid,
        jstring jusername) {
    auto& manager = EmulationSession::GetInstance().System().GetProfileManager();
    const auto uuid_string = Common::Android::GetJString(env, juuid);
    const auto username = Common::Android::GetJString(env, jusername);
    const auto uuid = Common::UUID{uuid_string};

    Service::Account::ProfileBase profile{};
    if (!manager.GetProfileBase(uuid, profile)) {
        return false;
    }

    std::fill(profile.username.begin(), profile.username.end(), '\0');
    std::copy(username.begin(), username.end(), profile.username.begin());

    if (manager.SetProfileBase(uuid, profile)) {
        manager.WriteUserSaveFile();
        return true;
    }
    return false;
}

JNIEXPORT jboolean JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_removeUser(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jstring juuid) {
    auto& manager = EmulationSession::GetInstance().System().GetProfileManager();
    const auto uuid_string = Common::Android::GetJString(env, juuid);
    const auto uuid = Common::UUID{uuid_string};

    const auto user_index = manager.GetUserIndex(uuid);
    if (!user_index) {
        return false;
    }

    if (Settings::values.current_user.GetValue() == static_cast<s32>(*user_index)) {
        Settings::values.current_user = 0;
    }

    if (manager.RemoveUser(uuid)) {
        manager.WriteUserSaveFile();
        manager.ResetUserSaveFile();
        return true;
    }
    return false;
}

JNIEXPORT jstring JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_getCurrentUser(
        JNIEnv* env,
        [[maybe_unused]] jobject obj) {
    auto& manager = EmulationSession::GetInstance().System().GetProfileManager();
    const auto user_id = manager.GetUser(Settings::values.current_user.GetValue());
    if (!user_id) {
        jstring result = env->NewStringUTF("");
        return result ? result : env->NewStringUTF("");
    }
    jstring result = env->NewStringUTF(user_id->FormattedString().c_str());
    return result ? result : env->NewStringUTF("");
}

JNIEXPORT jboolean JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_setCurrentUser(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jstring juuid) {
    auto& manager = EmulationSession::GetInstance().System().GetProfileManager();
    const auto uuid_string = Common::Android::GetJString(env, juuid);
    const auto uuid = Common::UUID{uuid_string};

    const auto index = manager.GetUserIndex(uuid);
    if (index) {
        Settings::values.current_user = static_cast<s32>(*index);
        return true;
    }
    return false;
}

JNIEXPORT jstring JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_getUserImagePath(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jstring juuid) {
    const auto uuid_string = Common::Android::GetJString(env, juuid);
    const auto uuid = Common::UUID{uuid_string};

    const auto path = Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) /
        fmt::format("system/save/8000000000000010/su/avators/{}.jpg", uuid.FormattedString());

    jstring result = Common::Android::ToJString(env, Common::FS::PathToUTF8String(path));
    return result ? result : env->NewStringUTF("");
}

JNIEXPORT jboolean JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_saveUserImage(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jstring juuid,
        jstring jimagePath) {
    const auto uuid_string = Common::Android::GetJString(env, juuid);
    if (uuid_string.empty() || uuid_string.size() > 64 ||
        uuid_string.find("..") != std::string::npos ||
        uuid_string.find('/') != std::string::npos ||
        uuid_string.find('\\') != std::string::npos) {
        return false;
    }
    for (const char ch : uuid_string) {
        const bool is_hex_or_hyphen =
            (ch >= '0' && ch <= '9') ||
            (ch >= 'a' && ch <= 'f') ||
            (ch >= 'A' && ch <= 'F') ||
            ch == '-';
        if (!is_hex_or_hyphen) {
            return false;
        }
    }
    const auto uuid = Common::UUID{uuid_string};
    if (uuid.IsInvalid()) {
        return false;
    }
    const auto image_source = Common::Android::GetJString(env, jimagePath);
    if (image_source.empty()) {
        return false;
    }

    const auto dest_path = Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) /
        fmt::format("system/save/8000000000000010/su/avators/{}.jpg", uuid.FormattedString());

    const auto dest_dir = dest_path.parent_path();
    if (!Common::FS::CreateDirs(dest_dir)) {
        return false;
    }

    try {
        std::filesystem::copy_file(image_source, dest_path,
            std::filesystem::copy_options::overwrite_existing);
        return true;
    } catch (const std::filesystem::filesystem_error& e) {
        LOG_ERROR(Common_Filesystem, "Failed to copy image file: {}", e.what());
        return false;
    }
}

JNIEXPORT void JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_reloadProfiles(
        JNIEnv* env,
        [[maybe_unused]] jobject obj) {
    auto& manager = EmulationSession::GetInstance().System().GetProfileManager();
    manager.ResetUserSaveFile();

    // create a default user if non exist
    if (manager.GetUserCount() == 0) {
        manager.CreateNewUser(Common::UUID::MakeRandom(), "STORM");
        manager.WriteUserSaveFile();
    }

    LOG_INFO(Service_ACC, "Profile manager reloaded, user count: {}", manager.GetUserCount());
}

//  for firmware avatar images
static std::vector<uint8_t> DecompressYaz0(const FileSys::VirtualFile& file) {
    if (!file) {
        return std::vector<uint8_t>();
    }

    uint32_t magic{};
    file->ReadObject(&magic, 0);
    if (magic != Common::MakeMagic('Y', 'a', 'z', '0')) {
        return std::vector<uint8_t>();
    }

    uint32_t decoded_length{};
    file->ReadObject(&decoded_length, 4);
    decoded_length = Common::swap32(decoded_length);

    std::size_t input_size = file->GetSize() - 16;
    std::vector<uint8_t> input(input_size);
    file->ReadBytes(input.data(), input_size, 16);

    uint32_t input_offset{};
    uint32_t output_offset{};
    std::vector<uint8_t> output(decoded_length);

    uint16_t mask{};
    uint8_t header{};

    while (output_offset < decoded_length) {
        if ((mask >>= 1) == 0) {
            if (input_offset >= input.size()) break;
            header = input[input_offset++];
            mask = 0x80;
        }

        if ((header & mask) != 0) {
            if (output_offset >= output.size() || input_offset >= input.size()) {
                break;
            }
            output[output_offset++] = input[input_offset++];
        } else {
            if (input_offset + 1 >= input.size()) break;
            uint8_t byte1 = input[input_offset++];
            uint8_t byte2 = input[input_offset++];

            uint32_t dist = ((byte1 & 0xF) << 8) | byte2;
            uint32_t position = output_offset - (dist + 1);

            uint32_t length = byte1 >> 4;
            if (length == 0) {
                if (input_offset >= input.size()) break;
                length = static_cast<uint32_t>(input[input_offset++]) + 0x12;
            } else {
                length += 2;
            }

            for (uint32_t i = 0; i < length && output_offset < decoded_length; ++i) {
                output[output_offset++] = output[position++];
            }
        }
    }

    return output;
}

static FileSys::VirtualDir GetFirmwareAvatarDirectory() {
    constexpr u64 AvatarImageDataId = 0x010000000000080AULL;

    auto* bis_system = EmulationSession::GetInstance().System().GetFileSystemController().GetSystemNANDContents();
    if (!bis_system) {
        return nullptr;
    }

    const auto nca = bis_system->GetEntry(AvatarImageDataId, FileSys::ContentRecordType::Data);
    if (!nca) {
        return nullptr;
    }

    const auto romfs = nca->GetRomFS();
    if (!romfs) {
        return nullptr;
    }

    const auto extracted = FileSys::ExtractRomFS(romfs);
    if (!extracted) {
        return nullptr;
    }

    return extracted->GetSubdirectory("chara");
}

JNIEXPORT jint JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_getFirmwareAvatarCount(
        JNIEnv* env,
        [[maybe_unused]] jobject obj) {
    const auto chara_dir = GetFirmwareAvatarDirectory();
    if (!chara_dir) {
        return 0;
    }

    int count = 0;
    for (const auto& item : chara_dir->GetFiles()) {
        if (item->GetExtension() == "szs") {
            count++;
        }
    }
    return count;
}

JNIEXPORT jbyteArray JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_getFirmwareAvatarImage(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jint index) {
    const auto chara_dir = GetFirmwareAvatarDirectory();
    if (!chara_dir) {
        return nullptr;
    }

    int current_index = 0;
    for (const auto& item : chara_dir->GetFiles()) {
        if (item->GetExtension() != "szs") {
            continue;
        }

        if (current_index == index) {
            auto image_data = DecompressYaz0(item);
            if (image_data.empty()) {
                return nullptr;
            }

            jbyteArray result = env->NewByteArray(image_data.size());
            if (result) {
                env->SetByteArrayRegion(result, 0, image_data.size(),
                    reinterpret_cast<const jbyte*>(image_data.data()));
            }
            return result;
        }
        current_index++;
    }

    return nullptr;
}

JNIEXPORT jbyteArray JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_getDefaultAccountBackupJpeg(
        JNIEnv* env,
        [[maybe_unused]] jobject obj) {
    jbyteArray result = env->NewByteArray(Core::Constants::ACCOUNT_BACKUP_JPEG.size());
    if (result) {
        env->SetByteArrayRegion(result, 0, Core::Constants::ACCOUNT_BACKUP_JPEG.size(),
            reinterpret_cast<const jbyte*>(Core::Constants::ACCOUNT_BACKUP_JPEG.data()));
    }
    return result;
}

JNIEXPORT void JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_setGameFixesEnabled(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jboolean enabled) {
    Core::GameFixDatabase::SetFixesEnabled(enabled);
}

JNIEXPORT jboolean JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_areGameFixesEnabled(
        JNIEnv* env,
        [[maybe_unused]] jobject obj) {
    return Core::GameFixDatabase::AreFixesEnabled();
}

JNIEXPORT jint JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_saveStateSlot(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jint slot,
        jstring screenshotPath) {
    if (!EmulationSession::GetInstance().IsRunning()) {
        return static_cast<jint>(Core::SaveStateResult::ErrorSystemNotRunning);
    }
    auto& system = EmulationSession::GetInstance().System();
    if (!system.IsPoweredOn()) {
        return static_cast<jint>(Core::SaveStateResult::ErrorSystemNotRunning);
    }
    const u64 title_id = system.GetApplicationProcessProgramID();
    if (title_id == 0) {
        return static_cast<jint>(Core::SaveStateResult::ErrorSystemNotRunning);
    }
    const auto save_mode = Settings::values.save_states_mode.GetValue();
    if (save_mode == Settings::SaveStatesMode::Off) {
        return static_cast<jint>(Core::SaveStateResult::ErrorDisabled);
    }
    if (save_mode == Settings::SaveStatesMode::VerifiedOnly && !Core::IsTitleSaveStateVerified(title_id)) {
        return static_cast<jint>(Core::SaveStateResult::ErrorUnsupportedGame);
    }
    const auto path = Core::GetSaveStatePath(title_id, static_cast<u32>(slot));
    const auto res = Core::CreateSaveState(system, path);
    if (res == Core::SaveStateResult::Success) {
        Core::WaitForPendingSaveStateFlush();
        if (screenshotPath != nullptr) {
            const char* s_str = env->GetStringUTFChars(screenshotPath, nullptr);
            if (s_str && strlen(s_str) > 0) {
                std::error_code ec;
                auto preview_path = path;
                preview_path.replace_extension(".png");
                if (std::filesystem::exists(s_str, ec) && std::filesystem::absolute(s_str) != std::filesystem::absolute(preview_path)) {
                    std::filesystem::copy_file(s_str, preview_path,
                                              std::filesystem::copy_options::overwrite_existing, ec);
                }
            }
            if (s_str) {
                env->ReleaseStringUTFChars(screenshotPath, s_str);
            }
        }
    }
    return static_cast<jint>(res);
}

JNIEXPORT jint JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_loadStateSlot(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jint slot) {
    if (!EmulationSession::GetInstance().IsRunning()) {
        return static_cast<jint>(Core::SaveStateResult::ErrorSystemNotRunning);
    }
    auto& system = EmulationSession::GetInstance().System();
    if (!system.IsPoweredOn()) {
        return static_cast<jint>(Core::SaveStateResult::ErrorSystemNotRunning);
    }
    const u64 title_id = system.GetApplicationProcessProgramID();
    if (title_id == 0) {
        return static_cast<jint>(Core::SaveStateResult::ErrorSystemNotRunning);
    }
    const auto save_mode = Settings::values.save_states_mode.GetValue();
    if (save_mode == Settings::SaveStatesMode::Off) {
        return static_cast<jint>(Core::SaveStateResult::ErrorDisabled);
    }
    if (save_mode == Settings::SaveStatesMode::VerifiedOnly && !Core::IsTitleSaveStateVerified(title_id)) {
        return static_cast<jint>(Core::SaveStateResult::ErrorUnsupportedGame);
    }
    const auto path = Core::GetSaveStatePath(title_id, static_cast<u32>(slot));
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return static_cast<jint>(Core::SaveStateResult::ErrorFileRead);
    }
    const auto res = Core::LoadSaveState(system, path);
    return static_cast<jint>(res);
}

JNIEXPORT jboolean JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_deleteSaveStateSlot(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jint slot) {
    u64 title_id = 0;
    if (EmulationSession::GetInstance().IsRunning()) {
        title_id = EmulationSession::GetInstance().System().GetApplicationProcessProgramID();
    }
    if (title_id == 0) {
        return JNI_FALSE;
    }
    const auto path = Core::GetSaveStatePath(title_id, static_cast<u32>(slot));
    std::error_code ec;
    std::filesystem::remove(path, ec);
    auto preview_path = path;
    preview_path.replace_extension(".png");
    std::filesystem::remove(preview_path, ec);
    return JNI_TRUE;
}

JNIEXPORT jobjectArray JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_getSaveStateSlotInfo(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jint slot) {
    jclass string_cls = env->FindClass("java/lang/String");
    jobjectArray result = env->NewObjectArray(5, string_cls, nullptr);

    u64 title_id = 0;
    if (EmulationSession::GetInstance().IsRunning()) {
        title_id = EmulationSession::GetInstance().System().GetApplicationProcessProgramID();
    }
    if (title_id == 0) {
        env->SetObjectArrayElement(result, 0, env->NewStringUTF("0"));
        env->SetObjectArrayElement(result, 1, env->NewStringUTF(""));
        env->SetObjectArrayElement(result, 2, env->NewStringUTF(""));
        env->SetObjectArrayElement(result, 3, env->NewStringUTF(""));
        env->SetObjectArrayElement(result, 4, env->NewStringUTF(""));
        return result;
    }

    const auto path = Core::GetSaveStatePath(title_id, static_cast<u32>(slot));
    auto preview_path = path;
    preview_path.replace_extension(".png");

    std::string path_str = Common::FS::PathToUTF8String(path);
    std::string preview_str = Common::FS::PathToUTF8String(preview_path);

    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        env->SetObjectArrayElement(result, 0, env->NewStringUTF("0"));
        env->SetObjectArrayElement(result, 1, env->NewStringUTF(""));
        env->SetObjectArrayElement(result, 2, env->NewStringUTF(""));
        env->SetObjectArrayElement(result, 3, env->NewStringUTF(path_str.c_str()));
        env->SetObjectArrayElement(result, 4, env->NewStringUTF(preview_str.c_str()));
        return result;
    }

    Core::SaveStateHeader header;
    std::string time_str = "";
    if (Core::GetSaveStateInfo(path, header) && header.timestamp > 0) {
        std::time_t t = static_cast<std::time_t>(header.timestamp);
        std::tm tm{};
#ifdef _WIN32
        localtime_s(&tm, &t);
#else
        localtime_r(&t, &tm);
#endif
        char buf[64];
        std::strftime(buf, sizeof(buf), "%d.%m.%Y %H:%M", &tm);
        time_str = buf;
    } else {
        auto ftime = std::filesystem::last_write_time(path, ec);
        auto sctp = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
            ftime - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
        std::time_t t = std::chrono::system_clock::to_time_t(sctp);
        std::tm tm{};
#ifdef _WIN32
        localtime_s(&tm, &t);
#else
        localtime_r(&t, &tm);
#endif
        char buf[64];
        std::strftime(buf, sizeof(buf), "%d.%m.%Y %H:%M", &tm);
        time_str = buf;
    }

    auto sz = std::filesystem::file_size(path, ec);
    double mb = static_cast<double>(sz) / (1024.0 * 1024.0);
    char sz_buf[32];
    std::snprintf(sz_buf, sizeof(sz_buf), "%.1f МБ", mb);

    env->SetObjectArrayElement(result, 0, env->NewStringUTF("1"));
    env->SetObjectArrayElement(result, 1, env->NewStringUTF(time_str.c_str()));
    env->SetObjectArrayElement(result, 2, env->NewStringUTF(sz_buf));
    env->SetObjectArrayElement(result, 3, env->NewStringUTF(path_str.c_str()));
    env->SetObjectArrayElement(result, 4, env->NewStringUTF(preview_str.c_str()));
    return result;
}

JNIEXPORT void JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_setDepth3DTilt(
    JNIEnv* env, jobject obj, jfloat tilt_x, jfloat tilt_y) {
    Settings::values.depth_3d_tilt_x.store(std::clamp(static_cast<f32>(tilt_x), -1.0f, 1.0f),
                                           std::memory_order_relaxed);
    Settings::values.depth_3d_tilt_y.store(std::clamp(static_cast<f32>(tilt_y), -1.0f, 1.0f),
                                           std::memory_order_relaxed);
}

JNIEXPORT jlongArray JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_getBottleneckTelemetry(
    JNIEnv* env, jobject obj) {
    const auto snap = Core::PerfBottleneck::Instance().TakeIntervalSnapshot();
    const jlong vals[7] = {
        static_cast<jlong>(snap.cpu_us),
        static_cast<jlong>(snap.gpu_wait_us),
        static_cast<jlong>(snap.shader_compile_us),
        static_cast<jlong>(snap.readback_us),
        static_cast<jlong>(snap.vram_used_mb),
        static_cast<jlong>(snap.vram_budget_mb),
        static_cast<jlong>(snap.kind),
    };
    jlongArray arr = env->NewLongArray(7);
    if (arr != nullptr) {
        env->SetLongArrayRegion(arr, 0, 7, vals);
    }
    return arr;
}

JNIEXPORT jstring JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_exportNxspack(
    JNIEnv* env, jclass clazz, jstring jprogramId, jstring jpath) {
    const auto program_id = EmulationSession::GetProgramId(env, jprogramId);
    const auto path = Common::Android::GetJString(env, jpath);
    const auto res = Vulkan::Nxspack::ExportNxspack(
        program_id, std::filesystem::path{Common::FS::ToU8String(path)});
    return Common::Android::ToJString(
        env, fmt::format("{}|{}", res.ok ? 1 : 0, res.message));
}

JNIEXPORT jstring JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_importNxspack(
    JNIEnv* env, jclass clazz, jstring jprogramId, jstring jpath, jboolean jmerge) {
    const auto program_id = EmulationSession::GetProgramId(env, jprogramId);
    const auto path = Common::Android::GetJString(env, jpath);
    const auto res = Vulkan::Nxspack::ImportNxspack(
        program_id, std::filesystem::path{Common::FS::ToU8String(path)}, jmerge != JNI_FALSE);
    return Common::Android::ToJString(
        env, fmt::format("{}|{}", res.ok ? 1 : 0, res.message));
}

} // extern "C"
