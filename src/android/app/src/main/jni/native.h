// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <sys/types.h>
#include <android/native_window_jni.h>
#include "common/android/applets/software_keyboard.h"
#include "core/core.h"
#include "core/file_sys/registered_cache.h"
#include "core/hle/service/acc/profile_manager.h"
#include "core/perf_stats.h"
#include "frontend_common/content_manager.h"
#include "jni/emu_window/emu_window.h"
#include "video_core/rasterizer_interface.h"

#pragma once

namespace Loader {
class AppLoader;
}

class EmulationSession final {
public:
    explicit EmulationSession();
    ~EmulationSession() = default;

    static EmulationSession& GetInstance();
    const Core::System& System() const;
    Core::System& System();
    FileSys::ManualContentProvider* GetContentProvider();
    InputCommon::InputSubsystem& GetInputSubsystem();

    const EmuWindow_Android& Window() const;
    EmuWindow_Android& Window();
    ANativeWindow* NativeWindow() const;
    void SetNativeWindow(ANativeWindow* native_window);
    void SurfaceChanged();
    void OnSurfaceChanged(ANativeWindow* surface, u32 width = 0, u32 height = 0);

    void InitializeGpuDriver(const std::string& hook_lib_dir, const std::string& custom_driver_dir,
                             const std::string& custom_driver_name,
                             const std::string& file_redirect_dir);

    bool IsRunning() const;
    bool IsPaused() const;
    bool IsShuttingDown() const {
        return m_shutting_down.load(std::memory_order_acquire);
    }
    std::recursive_mutex& GetHidLifecycleMutex() {
        return m_hid_lifecycle_mutex;
    }
    void PauseEmulation();
    void UnPauseEmulation();
    void HaltEmulation();
    void RunEmulation();
    void ShutdownEmulation();

    const Core::PerfStatsResults& PerfStats();
    int ShadersBuilding();
    void ConfigureFilesystemProvider(const std::string& filepath);
    void ConfigureFilesystemProviderWithFile(const FileSys::VirtualFile& file,
                                             Loader::AppLoader* preloaded_loader,
                                             const std::string& filepath);
    void ConfigureFilesystemProviderFromGameFolder(const std::string& filepath);
    void InitializeSystem(bool reload);
    void SetAppletId(int applet_id);
    Core::SystemResultStatus InitializeEmulation(const std::string& filepath,
                                                 const std::size_t program_index,
                                                 const bool frontend_initiated,
                                                 u64 cached_program_id = 0,
                                                 std::string cached_title = {});

    Common::Android::SoftwareKeyboard::AndroidKeyboard* SoftwareKeyboard();

    static void OnEmulationStarted();

    static u64 GetProgramId(JNIEnv* env, jstring jprogramId);
    static Core::SystemResultStatus RunEmulationWithMetadata(const std::string& filepath,
                                                             std::size_t program_index,
                                                             bool frontend_initiated,
                                                             u64 cached_program_id = 0,
                                                             std::string cached_title = {});

private:
    static void LoadDiskCacheProgress(VideoCore::LoadCallbackStage stage, int progress, int max);
    static void OnEmulationStopped(Core::SystemResultStatus result);
    static void ChangeProgram(std::size_t program_index);

private:
    // Window management
    std::unique_ptr<EmuWindow_Android> m_window;
    ANativeWindow* m_native_window{};
    u32 m_surface_width{0};
    u32 m_surface_height{0};

    // Declare InputSubsystem before Core::System so System/HIDCore tears down before InputSubsystem on destruction
    InputCommon::InputSubsystem m_input_subsystem;
    Core::System m_system;
    Core::PerfStatsResults m_perf_stats{};
    int m_shaders_building{0};
    std::shared_ptr<FileSys::VfsFilesystem> m_vfs;
    Core::SystemResultStatus m_load_result{Core::SystemResultStatus::ErrorNotInitialized};
    std::atomic<bool> m_is_running = false;
    std::atomic<bool> m_is_paused = false;
    std::atomic<bool> m_shutting_down = false;
    Common::Android::SoftwareKeyboard::AndroidKeyboard* m_software_keyboard{};
    std::unique_ptr<FileSys::ManualContentProvider> m_manual_provider;
    int m_applet_id{1};

    // GPU driver parameters
    std::shared_ptr<Common::DynamicLibrary> m_vulkan_library;

    // Synchronization
    std::condition_variable_any m_cv;
    mutable std::mutex m_mutex;
    mutable std::recursive_mutex m_hid_lifecycle_mutex;

    // Program index for next boot
    std::atomic<s32> m_next_program_index = -1;
};

namespace AndroidRuntimeTids {
pid_t GetEmulationTid();
pid_t GetRenderTid();
} // namespace AndroidRuntimeTids

namespace AndroidSwitch2 {
constexpr u8 PlatformFlagNone = 0;
constexpr u8 PlatformFlagNativeSwitch2 = 1 << 0;
constexpr u8 PlatformFlagSwitch2EditionUpgrade = 1 << 1;

u8 GetCachedPlatformFlags(const std::string& raw_path);
void ClampAndroidGuestMemoryLayout(u64 host_ram_bytes);
bool SupportsVulkanSparseResidency();
} // namespace AndroidSwitch2
