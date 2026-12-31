// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <span>
#include <vector>

#include "common/common_types.h"

namespace Core {

/// Instant Save States / Warm Resume codec using 64-bit word-wise XOR delta encoding
/// over a persistent keyframe (<title_id>_base.sesb) compressed with multi-threaded Zstd.
class SaveStateDelta {
public:
    static bool Encode(u64 title_id, const std::filesystem::path& state_path,
                       std::span<const u8> raw_payload, std::vector<u8>& out_compressed,
                       bool& out_is_delta, u64& out_base_hash);

    static bool Decode(u64 title_id, const std::filesystem::path& state_path,
                       std::span<const u8> compressed, size_t expected_raw_size,
                       bool is_delta, u64 expected_base_hash, std::vector<u8>& out_raw);

    static void ClearBaseline(u64 title_id) noexcept;
};

} // namespace Core
