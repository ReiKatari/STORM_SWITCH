// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifdef __ANDROID__
#include <malloc.h>
#endif

#include <jni.h>

#include "common/logging.h"
#include "common/settings.h"
#include "common/thermal_governor.h"
#include "jni/native.h"
#include "video_core/gpu.h"
#include "video_core/renderer_base.h"
#include "video_core/renderer_vulkan/vk_rasterizer.h"

namespace {

std::atomic<int> s_android_thermal_level{0};

void ApplyAndroidThermalLevel(int level) {
    const int clamped = std::clamp(level, 0, 3);
    s_android_thermal_level.store(clamped, std::memory_order_release);
    Common::ThermalGovernor::Instance().SetExternalThermalLevel(
        static_cast<Common::ThermalLevel>(clamped));
    // NOTE: Never mutate Settings::values.resolution_setup or call Settings::UpdateRescalingInfo()
    // mid-game! Changing resolution_setup while a game is running causes viewport mismatch/crop.
    Settings::values.eco_thermal_mode.SetValue(clamped >= 2);
    Settings::values.eco_frame_pacing.SetValue(clamped >= 1);
    if (clamped >= 1) {
        Settings::values.smart_shader_throttle.SetValue(true);
    }
    LOG_INFO(Frontend, "Thermal Governor: level={} (eco_thermal={}, eco_pacing={})",
             clamped, clamped >= 2, clamped >= 1);
}

void FlushMemoryCachesImpl(int trim_level) {
    auto& session = EmulationSession::GetInstance();
    auto& system = session.System();
    if (system.IsPoweredOn() && !session.IsShuttingDown()) {
        system.GPU().Renderer().RequestMemoryFlush();
        // When paused, no guest frame Composite() runs; trigger immediate pause-safe GPU cache trim.
        if (session.IsPaused() &&
            Settings::values.renderer_backend.GetValue() == Settings::RendererBackend::Vulkan) {
            system.GPU().RunOnGpuThread([&system]() {
                if (EmulationSession::GetInstance().IsShuttingDown() || !system.IsPoweredOn()) {
                    return;
                }
                if (auto* rasterizer = system.GPU().Renderer().ReadRasterizer(); rasterizer != nullptr) {
                    static_cast<Vulkan::RasterizerVulkan*>(rasterizer)->FlushMemoryCaches();
                }
            });
        }
    }
#ifdef __ANDROID__
#ifdef M_PURGE_ALL
    if (trim_level >= 60) {
        mallopt(M_PURGE_ALL, 0);
    } else
#endif
#ifdef M_PURGE
    if (trim_level >= 15) {
        mallopt(M_PURGE, 0);
    }
#else
    (void)trim_level;
#endif
#else
    (void)trim_level;
#endif
}

} // namespace

extern "C" {

JNIEXPORT void JNICALL
Java_org_yuzu_yuzu_1emu_NativeLibrary_setThermalThrottle(JNIEnv* env, jclass clazz, jboolean throttle) {
    ApplyAndroidThermalLevel(static_cast<bool>(throttle) ? 2 : 0);
}

JNIEXPORT void JNICALL
Java_org_yuzu_yuzu_1emu_NativeLibrary_setThermalLevel(JNIEnv* env, jclass clazz, jint level) {
    ApplyAndroidThermalLevel(static_cast<int>(level));
}

JNIEXPORT jintArray JNICALL
Java_org_yuzu_yuzu_1emu_NativeLibrary_getEmulationTids(JNIEnv* env, jclass clazz) {
    std::vector<jint> tids;
    auto push_unique = [&](pid_t tid) {
        if (tid <= 0 || tids.size() >= 16) {
            return;
        }
        const jint v = static_cast<jint>(tid);
        if (std::find(tids.begin(), tids.end(), v) == tids.end()) {
            tids.push_back(v);
        }
    };
    push_unique(AndroidRuntimeTids::GetEmulationTid());
    push_unique(AndroidRuntimeTids::GetRenderTid());

    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator("/proc/self/task", ec)) {
        if (ec || tids.size() >= 16) {
            break;
        }
        const std::string tid_str = entry.path().filename().string();
        if (tid_str.empty() || !std::all_of(tid_str.begin(), tid_str.end(),
                                            [](unsigned char c) { return std::isdigit(c) != 0; })) {
            continue;
        }
        std::ifstream comm_file(entry.path() / "comm");
        std::string comm;
        if (!comm_file.is_open() || !std::getline(comm_file, comm)) {
            continue;
        }
        if (comm.rfind("CPUCore_", 0) == 0 || comm == "CPUThread" || comm == "GPU" ||
            comm == "VulkanWorker" || comm == "VulkanPresent") {
            const long parsed = std::strtol(tid_str.c_str(), nullptr, 10);
            if (parsed > 0) {
                push_unique(static_cast<pid_t>(parsed));
            }
        }
    }

    jintArray result = env->NewIntArray(static_cast<jsize>(tids.size()));
    if (result && !tids.empty()) {
        env->SetIntArrayRegion(result, 0, static_cast<jsize>(tids.size()), tids.data());
    }
    return result;
}

JNIEXPORT void JNICALL
Java_org_yuzu_yuzu_1emu_NativeLibrary_flushMemoryCaches(JNIEnv* env, jobject jobj) {
    FlushMemoryCachesImpl(80);
}

JNIEXPORT void JNICALL
Java_org_yuzu_yuzu_1emu_NativeLibrary_flushMemoryCachesWithLevel(JNIEnv* env, jobject jobj, jint level) {
    FlushMemoryCachesImpl(static_cast<int>(level));
}

} // extern "C"
