// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "common/common_types.h"
#include "core/hardware_diagnostics.h"

namespace Core {

struct BugBundleInput {
    u64 title_id{0};
    std::string game_version;
    HardwareDiagnosticReport hardware{};
    std::vector<std::string> mod_compat_warnings;
};

class BugBundleExporter {
public:
    [[nodiscard]] static std::string SanitizeText(std::string_view raw);
    [[nodiscard]] static bool ExportBugBundle(const BugBundleInput& input,
                                              const std::filesystem::path& out_path);
};

} // namespace Core
