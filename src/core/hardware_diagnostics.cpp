// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/hardware_diagnostics.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <system_error>
#include <thread>

#include "common/fs/path_util.h"
#include "common/memory_detect.h"
#include "common/settings.h"
#include "common/settings_enums.h"

namespace Core {
namespace {

std::string ToLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

std::string DetectDriverFamily(std::string_view gpu_name, u32 vendor_id) {
    const std::string lower = ToLowerAscii(gpu_name);
    if (vendor_id == 0x5143U || lower.find("adreno") != std::string::npos ||
        lower.find("qualcomm") != std::string::npos || lower.find("turnip") != std::string::npos) {
        return "Turnip Mesa (Adreno)";
    }
    if (vendor_id == 0x13B5U || lower.find("mali") != std::string::npos ||
        lower.find("immortalis") != std::string::npos ||
        lower.find("xclipse") != std::string::npos ||
        lower.find("powervr") != std::string::npos) {
        return "System Vulkan (Mali/Xclipse)";
    }
    return "Native Desktop Vulkan (NVIDIA/AMD/Intel)";
}

} // namespace

const char* HardwarePresetName(HardwarePresetKind kind) noexcept {
    switch (kind) {
    case HardwarePresetKind::LowEnd4GB:
        return "Low-End 4GB / Mali Optimal";
    case HardwarePresetKind::HighEndDesktop:
        return "High-End Desktop Quality";
    case HardwarePresetKind::Balanced:
    default:
        return "Balanced Performance";
    }
}

HardwareDiagnosticReport RunHardwareDiagnostics(std::string_view gpu_name, u32 vendor_id,
                                                u32 vulkan_api_version) {
    HardwareDiagnosticReport report{};
    report.gpu_name = gpu_name.empty() ? std::string("Unknown GPU") : std::string(gpu_name);
    report.vendor_id = vendor_id;
    report.vulkan_api_version = vulkan_api_version;

    const u64 ram_bytes = Common::GetMemInfo().TotalPhysicalMemory;
    report.total_ram_mb = ram_bytes / (1024ULL * 1024ULL);
    report.cpu_threads = (std::max<u32>)(std::thread::hardware_concurrency(), 1U);

    const auto keys_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::KeysDir);
    std::error_code ec;
    report.has_prod_keys =
        std::filesystem::is_regular_file(keys_dir / "prod.keys", ec) && !ec &&
        std::filesystem::file_size(keys_dir / "prod.keys", ec) > 0;
    ec.clear();
    report.has_title_keys =
        std::filesystem::is_regular_file(keys_dir / "title.keys", ec) && !ec &&
        std::filesystem::file_size(keys_dir / "title.keys", ec) > 0;

    const auto fw_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) / "system" /
                        "Contents" / "registered";
    ec.clear();
    if (std::filesystem::is_directory(fw_dir, ec) && !ec) {
        for (const auto& entry : std::filesystem::directory_iterator(fw_dir, ec)) {
            if (ec) {
                break;
            }
            const auto name = entry.path().filename().string();
            if (name.ends_with(".nca") || entry.is_directory(ec)) {
                ++report.firmware_nca_count;
            }
        }
    }
    report.has_firmware = report.firmware_nca_count >= 50U;

    const std::string lower_gpu = ToLowerAscii(report.gpu_name);
    const bool is_mali_like =
        vendor_id == 0x13B5U || lower_gpu.find("mali") != std::string::npos ||
        lower_gpu.find("powervr") != std::string::npos;
    if ((report.total_ram_mb > 0 && report.total_ram_mb <= 4608ULL) || is_mali_like) {
        report.recommended_preset = HardwarePresetKind::LowEnd4GB;
    } else if (report.total_ram_mb >= 12288ULL && report.cpu_threads >= 8U &&
               (vendor_id == 0x10DEU || vendor_id == 0x1002U || vendor_id == 0x8086U ||
                lower_gpu.find("rtx") != std::string::npos ||
                lower_gpu.find("radeon") != std::string::npos ||
                lower_gpu.find("arc") != std::string::npos)) {
        report.recommended_preset = HardwarePresetKind::HighEndDesktop;
    } else {
        report.recommended_preset = HardwarePresetKind::Balanced;
    }

    report.recommended_driver_family = DetectDriverFamily(report.gpu_name, vendor_id);

    if (!report.has_prod_keys) {
        report.warnings.push_back("Missing prod.keys - import keys before launching encrypted games.");
    }
    if (!report.has_firmware) {
        report.warnings.push_back(
            "System firmware missing or incomplete - install firmware for system fonts and Mii.");
    }
    if (report.total_ram_mb > 0 && report.total_ram_mb <= 4608ULL) {
        report.warnings.push_back(
            "Low system RAM detected (<= 4.5 GiB) - enabling ZRAM-friendly paging and 0.5x PostFX guard.");
    }
    if (vendor_id == 0x5143U || lower_gpu.find("adreno") != std::string::npos) {
        report.warnings.push_back(
            "Adreno GPU detected - Turnip Mesa Vulkan driver is recommended for best compatibility.");
    }
    if (vulkan_api_version != 0 && vulkan_api_version < 0x00402000U) {
        report.warnings.push_back(
            "Vulkan API < 1.2 detected - update GPU driver for pipeline library and VRS support.");
    }
    return report;
}

void ApplyRecommendedPreset(const HardwareDiagnosticReport& report) {
    Settings::values.use_asynchronous_shaders.SetValue(true);
    Settings::values.use_disk_shader_cache.SetValue(true);
    Settings::values.use_disk_transcode_cache.SetValue(true);
    Settings::values.use_ncz_async_readahead.SetValue(true);
    Settings::values.use_mmap_pipeline_cache.SetValue(true);
    Settings::values.use_delta_save_states.SetValue(true);
    Settings::values.dynamic_fps_cap_ladder.SetValue(Settings::DynamicFpsLadderMode::Auto);

    switch (report.recommended_preset) {
    case HardwarePresetKind::LowEnd4GB:
        Settings::values.resolution_setup.SetValue(Settings::ResolutionSetup::Res3_4X);
        Settings::values.use_cold_ram_lz4_paging.SetValue(true);
        Settings::values.lowend_halfres_shadow_postfx.SetValue(Settings::LowEndPassGuardMode::On);
        Settings::values.lite_shader_tier.SetValue(Settings::LiteShaderTierMode::Auto);
        Settings::values.adaptive_vrs_mode.SetValue(Settings::AdaptiveVrsMode::Performance);
        Settings::values.astc_recompression.SetValue(Settings::AstcRecompression::Bc3);
        Settings::values.dynamic_performance_scaler.SetValue(true);
        break;
    case HardwarePresetKind::HighEndDesktop:
        Settings::values.resolution_setup.SetValue(Settings::ResolutionSetup::Res2X);
        Settings::values.use_cold_ram_lz4_paging.SetValue(false);
        Settings::values.lowend_halfres_shadow_postfx.SetValue(Settings::LowEndPassGuardMode::Off);
        Settings::values.lite_shader_tier.SetValue(Settings::LiteShaderTierMode::Off);
        Settings::values.adaptive_vrs_mode.SetValue(Settings::AdaptiveVrsMode::Quality);
        Settings::values.astc_recompression.SetValue(Settings::AstcRecompression::Uncompressed);
        Settings::values.use_indirect_draw_batching.SetValue(true);
        Settings::values.enable_wave64_fp16_storage.SetValue(true);
        break;
    case HardwarePresetKind::Balanced:
    default:
        Settings::values.resolution_setup.SetValue(Settings::ResolutionSetup::Res1X);
        Settings::values.use_cold_ram_lz4_paging.SetValue(true);
        Settings::values.lowend_halfres_shadow_postfx.SetValue(Settings::LowEndPassGuardMode::Auto);
        Settings::values.lite_shader_tier.SetValue(Settings::LiteShaderTierMode::Auto);
        Settings::values.adaptive_vrs_mode.SetValue(Settings::AdaptiveVrsMode::Auto);
        Settings::values.astc_recompression.SetValue(Settings::AstcRecompression::Bc1);
        Settings::values.dynamic_performance_scaler.SetValue(true);
        break;
    }
}

} // namespace Core
