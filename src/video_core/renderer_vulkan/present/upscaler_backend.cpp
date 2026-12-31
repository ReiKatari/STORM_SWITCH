// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "video_core/renderer_vulkan/present/upscaler_backend.h"

#include <atomic>
#include <filesystem>

#include "common/settings.h"
#include "video_core/vulkan_common/vulkan_device.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace Vulkan {
namespace {

bool ProbeTrustedLibrary(const char* name) noexcept {
#ifdef _WIN32
    wchar_t exe_path[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        std::filesystem::path candidate = std::filesystem::path(exe_path).parent_path() / name;
        if (HMODULE mod = LoadLibraryExW(candidate.c_str(), nullptr,
                                         LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
                                             LOAD_LIBRARY_SEARCH_SYSTEM32)) {
            FreeLibrary(mod);
            return true;
        }
    }
    wchar_t wname[128]{};
    if (MultiByteToWideChar(CP_UTF8, 0, name, -1, wname, 128) > 0) {
        if (HMODULE mod = LoadLibraryExW(wname, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
            FreeLibrary(mod);
            return true;
        }
    }
    return false;
#else
    if (void* handle = dlopen(name, RTLD_LAZY | RTLD_LOCAL)) {
        dlclose(handle);
        return true;
    }
    return false;
#endif
}

} // namespace

bool UpscalerBackend::IsDlssRuntimeAvailable() noexcept {
    static const bool available =
#ifdef _WIN32
        ProbeTrustedLibrary("nvngx_dlss.dll");
#else
        ProbeTrustedLibrary("libnvidia-ngx.so.1") || ProbeTrustedLibrary("libnvidia-ngx.so");
#endif
    return available;
}

bool UpscalerBackend::IsXeSSRuntimeAvailable() noexcept {
    static const bool available =
#ifdef _WIN32
        ProbeTrustedLibrary("libxess.dll");
#else
        ProbeTrustedLibrary("libxess.so.1") || ProbeTrustedLibrary("libxess.so");
#endif
    return available;
}

ActiveUpscalerKind UpscalerBackend::SelectBackend(const Device& device) noexcept {
    const auto pref = Settings::values.upscaler_backend.GetValue();
    if (pref == Settings::UpscalerBackend::Fsr31) {
        return ActiveUpscalerKind::Fsr31DepthMv;
    }
    if (pref == Settings::UpscalerBackend::Dlss && device.IsNvidia() && IsDlssRuntimeAvailable()) {
        return ActiveUpscalerKind::Dlss;
    }
    if (pref == Settings::UpscalerBackend::XeSS && IsXeSSRuntimeAvailable()) {
        return ActiveUpscalerKind::XeSS;
    }
    if (pref == Settings::UpscalerBackend::Auto) {
        if (device.IsNvidia() && IsDlssRuntimeAvailable()) {
            return ActiveUpscalerKind::Dlss;
        }
        if (IsXeSSRuntimeAvailable() && !device.IsMali()) {
            return ActiveUpscalerKind::XeSS;
        }
    }
    return ActiveUpscalerKind::Fsr31DepthMv;
}

UpscalerTemporalTuning UpscalerBackend::GetTemporalTuning(
    const Device& device, Settings::Fsr2QualityMode quality_mode, bool enhanced_fsr31) noexcept {
    const ActiveUpscalerKind kind = SelectBackend(device);
    UpscalerTemporalTuning tuning{};
    tuning.active_kind = kind;
    tuning.temporal_alpha = enhanced_fsr31 ? 0.50f : 0.35f;
    tuning.variance_gamma = enhanced_fsr31 ? 1.05f : 1.25f;
    tuning.sharpness_boost = 0.0f;
    tuning.depth_edge_threshold = 0.020f;
    tuning.hud_depth_guard = 1.0f;

    if (kind == ActiveUpscalerKind::Dlss) {
        tuning.temporal_alpha = 0.62f;
        tuning.variance_gamma = 1.00f;
        tuning.sharpness_boost = 0.08f;
        tuning.depth_edge_threshold = 0.015f;
    } else if (kind == ActiveUpscalerKind::XeSS) {
        tuning.temporal_alpha = 0.56f;
        tuning.variance_gamma = 1.02f;
        tuning.sharpness_boost = 0.05f;
        tuning.depth_edge_threshold = 0.018f;
    }
    if (quality_mode == Settings::Fsr2QualityMode::Performance ||
        quality_mode == Settings::Fsr2QualityMode::UltraPerformance) {
        tuning.depth_edge_threshold *= 0.80f;
        tuning.sharpness_boost += 0.06f;
    }
    return tuning;
}

const char* UpscalerBackend::KindName(ActiveUpscalerKind kind) noexcept {
    switch (kind) {
    case ActiveUpscalerKind::Dlss:
        return "DLSS";
    case ActiveUpscalerKind::XeSS:
        return "XeSS";
    case ActiveUpscalerKind::Fsr31DepthMv:
    default:
        return "FSR 3.1 (Depth MV)";
    }
}

} // namespace Vulkan
