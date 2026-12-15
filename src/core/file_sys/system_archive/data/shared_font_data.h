// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <span>

#include "common/common_types.h"

namespace FileSys::SystemArchive::SharedFontData {

struct CompressedFontBlob {
    std::span<const u8> zstd_data;
    std::size_t uncompressed_size;
};

// K-12: Deduplicated ZSTD-compressed shared font resources unpacked on demand.
// Standard, Korean, and Chinese Simplified share the exact same fallback TTF payload.
[[nodiscard]] CompressedFontBlob FontStandardCompressed() noexcept;
[[nodiscard]] CompressedFontBlob FontChineseTraditionalCompressed() noexcept;
[[nodiscard]] CompressedFontBlob FontExtendedChineseSimplifiedCompressed() noexcept;
[[nodiscard]] CompressedFontBlob FontNintendoExtendedCompressed() noexcept;

} // namespace FileSys::SystemArchive::SharedFontData
