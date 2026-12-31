// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "common/common_types.h"

namespace FrontendCommon {

enum class ModCompatStatus : u32 {
    Compatible = 0,
    VersionMismatch = 1,
    BuildIdMismatch = 2,
    Unknown = 3,
};

struct ModCompatReport {
    ModCompatStatus status{ModCompatStatus::Unknown};
    std::string mod_name;
    std::string detected_mod_version;
    std::string installed_game_version;
    std::string detected_build_id;
    std::string installed_build_id;
    std::string warning_text;
};

struct RollbackSnapshotInfo {
    std::string label;
    std::string timestamp;
    std::filesystem::path path;
};

[[nodiscard]] ModCompatReport CheckModCompatibility(const std::filesystem::path& mod_dir,
                                                    std::string_view installed_game_version,
                                                    std::string_view installed_build_id = {});

[[nodiscard]] bool CreateRollbackSnapshot(u64 title_id, std::string_view label,
                                          std::filesystem::path* out_path = nullptr);
[[nodiscard]] std::vector<RollbackSnapshotInfo> ListRollbackSnapshots(u64 title_id);
[[nodiscard]] bool RestoreRollbackSnapshot(u64 title_id,
                                           const std::filesystem::path& snapshot_dir);

} // namespace FrontendCommon
