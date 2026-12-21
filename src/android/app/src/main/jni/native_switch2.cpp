// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <unistd.h>

#include <jni.h>

#include "common/android/android_common.h"
#include "common/android/id_cache.h"
#include "common/dynamic_library.h"
#include "common/logging.h"
#include "common/settings.h"
#include "common/string_util.h"
#include "native.h"
#include "video_core/vulkan_common/vulkan_instance.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace AndroidSwitch2 {
namespace {

struct ProcMemInfo {
    u64 mem_total_bytes{0};
    u64 mem_available_bytes{0};
    u64 swap_free_bytes{0};
    bool valid{false};
};

ProcMemInfo ReadProcMemInfo() {
    ProcMemInfo info{};
    std::ifstream meminfo("/proc/meminfo");
    if (!meminfo.is_open()) {
        return info;
    }
    std::string line;
    while (std::getline(meminfo, line)) {
        std::istringstream iss(line);
        std::string key;
        u64 value_kb = 0;
        if (!(iss >> key >> value_kb)) {
            continue;
        }
        const u64 bytes = value_kb * 1024ULL;
        if (key == "MemTotal:") {
            info.mem_total_bytes = bytes;
            info.valid = true;
        } else if (key == "MemAvailable:") {
            info.mem_available_bytes = bytes;
            info.valid = true;
        } else if (key == "SwapFree:") {
            info.swap_free_bytes = bytes;
        }
    }
    return info;
}

} // namespace

void ClampAndroidGuestMemoryLayout(u64 host_ram_bytes) {
    constexpr u64 GiB = 1024ULL * 1024ULL * 1024ULL;
    const auto proc = ReadProcMemInfo();
    const u64 total_ram = host_ram_bytes > 0 ? host_ram_bytes : proc.mem_total_bytes;
    if (total_ram == 0) {
        return;
    }

    const u64 avail = proc.mem_available_bytes;
    const u64 avail_plus_swap = avail + proc.swap_free_bytes;
    const auto current = Settings::values.memory_layout_mode.GetValue();
    auto target = current;

    if (total_ram <= 4ULL * GiB && current != Settings::MemoryLayout::Memory_4Gb) {
        target = Settings::MemoryLayout::Memory_4Gb;
    } else if (total_ram < (6ULL * GiB + 400ULL * 1024ULL * 1024ULL) &&
               (current == Settings::MemoryLayout::Memory_8Gb ||
                current == Settings::MemoryLayout::Memory_10Gb ||
                current == Settings::MemoryLayout::Memory_12Gb)) {
        target = Settings::MemoryLayout::Memory_6Gb;
    } else if (current == Settings::MemoryLayout::Memory_12Gb) {
        const bool has_12gb_headroom =
            total_ram >= 14ULL * GiB &&
            (!proc.valid || avail >= (9ULL * GiB) || avail_plus_swap >= (12ULL * GiB));
        if (!has_12gb_headroom) {
            const bool has_10gb_headroom =
                total_ram >= 13ULL * GiB &&
                (!proc.valid || avail >= (7ULL * GiB + 512ULL * 1024ULL * 1024ULL) ||
                 avail_plus_swap >= (10ULL * GiB));
            target = has_10gb_headroom ? Settings::MemoryLayout::Memory_10Gb
                                       : Settings::MemoryLayout::Memory_8Gb;
        }
    } else if (current == Settings::MemoryLayout::Memory_10Gb) {
        const bool has_10gb_headroom =
            total_ram >= 13ULL * GiB &&
            (!proc.valid || avail >= (7ULL * GiB + 512ULL * 1024ULL * 1024ULL) ||
             avail_plus_swap >= (10ULL * GiB));
        if (!has_10gb_headroom) {
            target = Settings::MemoryLayout::Memory_8Gb;
        }
    }

    if (target != current) {
        Settings::values.memory_layout_mode.SetValue(target);
        LOG_INFO(Frontend,
                 "Clamped Android memory_layout_mode from {} to {} (total={} MB, avail={} MB, swapFree={} MB)",
                 static_cast<int>(current), static_cast<int>(target),
                 total_ram / (1024ULL * 1024ULL), avail / (1024ULL * 1024ULL),
                 proc.swap_free_bytes / (1024ULL * 1024ULL));
    }
}

bool SupportsVulkanSparseResidency() {
    static bool supported = false;
    static std::once_flag once;
    std::call_once(once, []() {
        try {
            Common::DynamicLibrary library;
            if (!library.Open("libvulkan.so") && !library.Open("libvulkan.so.1")) {
                return;
            }
            Vulkan::vk::InstanceDispatch dld;
            const auto instance = Vulkan::CreateInstance(library, dld, VK_API_VERSION_1_1);
            const auto physical_devices = instance.EnumeratePhysicalDevices();
            if (physical_devices.empty()) {
                return;
            }
            const Vulkan::vk::PhysicalDevice physical_device(physical_devices[0], dld);
            const auto features = physical_device.GetFeatures();
            supported = (features.sparseBinding == VK_TRUE) &&
                        (features.sparseResidencyImage2D == VK_TRUE);
        } catch (const std::exception& e) {
            LOG_WARNING(Frontend, "Failed to probe Vulkan sparse residency support: {}", e.what());
        } catch (...) {
            LOG_WARNING(Frontend, "Failed to probe Vulkan sparse residency support");
        }
    });
    return supported;
}

} // namespace AndroidSwitch2

extern "C" {

jboolean Java_org_yuzu_yuzu_1emu_NativeLibrary_isSwitch2Program(JNIEnv* env, jobject jobj,
                                                                jstring j_program_id,
                                                                jstring j_path) {
    const u64 program_id = EmulationSession::GetProgramId(env, j_program_id);
    if (Common::IsSwitch2TitleId(program_id)) {
        return JNI_TRUE;
    }
    if (j_path != nullptr) {
        const std::string path = Common::Android::GetJString(env, j_path);
        if (!path.empty()) {
            const u8 flags = AndroidSwitch2::GetCachedPlatformFlags(path);
            if ((flags & (AndroidSwitch2::PlatformFlagNativeSwitch2 |
                          AndroidSwitch2::PlatformFlagSwitch2EditionUpgrade)) != 0) {
                return JNI_TRUE;
            }
            if (Common::ToLower(path).ends_with(".nup")) {
                return JNI_TRUE;
            }
        }
    }
    return JNI_FALSE;
}

jboolean Java_org_yuzu_yuzu_1emu_NativeLibrary_supportsVulkanSparseResidency(JNIEnv* env,
                                                                             jobject jobj) {
    return static_cast<jboolean>(AndroidSwitch2::SupportsVulkanSparseResidency());
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_runWithMetadata(JNIEnv* env, jobject jobj,
                                                           jstring j_path, jint j_program_index,
                                                           jboolean j_frontend_initiated,
                                                           jstring j_program_id,
                                                           jstring j_title) {
    const std::string path = Common::Android::GetJString(env, j_path);
    const u64 cached_pid = EmulationSession::GetProgramId(env, j_program_id);
    const std::string cached_title =
        j_title != nullptr ? Common::Android::GetJString(env, j_title) : std::string{};

    const Core::SystemResultStatus result = EmulationSession::RunEmulationWithMetadata(
        path, static_cast<std::size_t>(std::max(0, static_cast<int>(j_program_index))),
        static_cast<bool>(j_frontend_initiated), cached_pid, cached_title);
    if (result != Core::SystemResultStatus::Success) {
        env->CallStaticVoidMethod(Common::Android::GetNativeLibraryClass(),
                                  Common::Android::GetExitEmulationActivity(),
                                  static_cast<int>(result));
    }
}

} // extern "C"
