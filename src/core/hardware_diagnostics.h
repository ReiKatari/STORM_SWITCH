// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "common/common_types.h"

namespace Core {

enum class HardwarePresetKind : u32 {
    LowEnd4GB = 0,
    Balanced = 1,
    HighEndDesktop = 2,
};

struct HardwareDiagnosticReport {
    std::string gpu_name;
    u32 vendor_id{};
    u32 vulkan_api_version{};
    u64 total_ram_mb{};
    u32 cpu_threads{};
    bool has_prod_keys{false};
    bool has_title_keys{false};
    bool has_firmware{false};
    u32 firmware_nca_count{0};
    HardwarePresetKind recommended_preset{HardwarePresetKind::Balanced};
    std::string recommended_driver_family;
    std::vector<std::string> warnings;
};

[[nodiscard]] const char* HardwarePresetName(HardwarePresetKind kind) noexcept;

[[nodiscard]] HardwareDiagnosticReport RunHardwareDiagnostics(std::string_view gpu_name = {},
                                                              u32 vendor_id = 0,
                                                              u32 vulkan_api_version = 0);

void ApplyRecommendedPreset(const HardwareDiagnosticReport& report);

} // namespace Core
