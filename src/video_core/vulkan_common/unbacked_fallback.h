// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>

#include "common/common_types.h"

namespace Vulkan {

constexpr u64 MaxBackedImageTexels = u64{1} << 28;
constexpr u64 MaxBackedImageBytes = u64{1} << 30;

constexpr bool IsTooLargeToBack(u64 texels, u64 bytes) {
    return texels > MaxBackedImageTexels && bytes > MaxBackedImageBytes;
}

enum class LargeImagePlan : u8 {
    Back,
    Admit,
    Reject,
};

struct LargeImageAdmission {
    u64 texels{};
    u64 bytes{};
    u64 max_allocation_size{};
    u64 free_bytes{};
    bool unified_memory{};
    bool sparse_residency{};
};

constexpr u64 LargeImageFreeShare = 4;

constexpr LargeImagePlan AdmitLargeImage(const LargeImageAdmission& admission) {
    if (!IsTooLargeToBack(admission.texels, admission.bytes)) {
        return LargeImagePlan::Back;
    }
    if (!admission.unified_memory || admission.sparse_residency ||
        admission.max_allocation_size == 0 || admission.bytes > admission.max_allocation_size ||
        admission.bytes > admission.free_bytes / LargeImageFreeShare) {
        return LargeImagePlan::Reject;
    }
    return LargeImagePlan::Admit;
}

} // namespace Vulkan
