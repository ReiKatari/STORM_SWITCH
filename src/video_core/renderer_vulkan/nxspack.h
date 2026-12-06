// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <filesystem>
#include <string>

#include "common/common_types.h"

namespace Vulkan::Nxspack {

struct TransferResult {
    bool ok{false};
    std::size_t imported_entries{0};
    std::size_t skipped_entries{0};
    std::string message;
};

[[nodiscard]] std::filesystem::path GetTitleVulkanCachePath(u64 title_id);
[[nodiscard]] TransferResult ExportNxspack(u64 title_id, const std::filesystem::path& out_path);
[[nodiscard]] TransferResult ImportNxspack(u64 title_id, const std::filesystem::path& in_path,
                                           bool merge);

} // namespace Vulkan::Nxspack
