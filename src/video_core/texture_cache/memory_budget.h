// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include "common/common_types.h"
#include "common/literals.h"

namespace VideoCommon {
struct TextureCacheMemoryThresholds {
    u64 expected, critical, minimum;
};

constexpr TextureCacheMemoryThresholds ClampTextureCacheThresholds(
    TextureCacheMemoryThresholds limits, bool budget_driven, u64 legacy_ceiling) {
    using namespace Common::Literals;
    if (!budget_driven) {
        limits.critical = (std::min<u64>)(limits.critical, legacy_ceiling);
    }
    limits.expected =
        (std::min<u64>)(limits.expected, limits.critical - (std::min<u64>)(limits.critical, u64{768_MiB}));
    limits.minimum =
        (std::min<u64>)(limits.minimum, limits.expected - (std::min<u64>)(limits.expected, u64{1_GiB}));
    return limits;
}

constexpr TextureCacheMemoryThresholds ComputeSwitch2TextureThresholds(
    u64 avail, u64 device_local_memory, bool is_android) noexcept {
    using namespace Common::Literals;
    const u64 phys = device_local_memory > 0 ? device_local_memory
                                             : (avail > 0 ? avail : (is_android ? u64{4_GiB} : u64{8_GiB}));
    const u64 eff_avail = avail > 0 ? (std::min<u64>)(avail, phys) : phys;
    if (is_android) {
        u64 expected = 0;
        u64 critical = 0;
        if (phys >= u64{6_GiB}) {
            expected = std::clamp<u64>((eff_avail * 50ULL) / 100ULL, u64{1536_MiB}, u64{4_GiB});
            critical = std::clamp<u64>((eff_avail * 70ULL) / 100ULL, u64{2048_MiB}, u64{6_GiB});
        } else {
            expected = std::clamp<u64>((eff_avail * 45ULL) / 100ULL, u64{1024_MiB}, u64{2048_MiB});
            critical = std::clamp<u64>((eff_avail * 65ULL) / 100ULL, u64{1536_MiB}, u64{3072_MiB});
        }
        const u64 cap_85 = (phys * 85ULL) / 100ULL;
        const u64 cap_90 = (phys * 90ULL) / 100ULL;
        expected = (std::min<u64>)(expected, cap_85);
        critical = (std::max<u64>)((std::min<u64>)(critical, cap_90), expected);
        return {expected, critical, expected / 2ULL};
    }
    const u64 cap_85 = (phys * 85ULL) / 100ULL;
    const u64 cap_92 = (phys * 92ULL) / 100ULL;
    const u64 headroom = eff_avail > u64{256_MiB} ? (eff_avail - u64{256_MiB})
                                                : ((eff_avail * 80ULL) / 100ULL);
    const u64 expected_cap = (std::min<u64>)(headroom, cap_85);
    u64 expected = (std::min<u64>)((eff_avail * 75ULL) / 100ULL, expected_cap);
    u64 critical = (std::min<u64>)((eff_avail * 90ULL) / 100ULL, cap_92);
    critical = (std::max<u64>)(critical, (std::min<u64>)(expected + u64{256_MiB}, cap_92));
    if (expected > critical) {
        expected = critical;
    }
    const u64 minimum = (expected * 3ULL) / 4ULL;
    return {expected, critical, minimum};
}

constexpr TextureCacheMemoryThresholds ComputeSwitch2BufferThresholds(
    u64 device_local_memory, bool is_android) noexcept {
    using namespace Common::Literals;
    const u64 phys = device_local_memory > 0 ? device_local_memory
                                             : (is_android ? u64{4_GiB} : u64{8_GiB});
    if (is_android) {
        const u64 expected = std::clamp<u64>((phys * 10ULL) / 100ULL, u64{256_MiB}, u64{1536_MiB});
        const u64 critical = std::clamp<u64>((phys * 18ULL) / 100ULL, u64{512_MiB}, u64{2560_MiB});
        return {expected, critical, expected / 2ULL};
    }
    const u64 expected = std::clamp<u64>((phys * 15ULL) / 100ULL, u64{512_MiB}, u64{3_GiB});
    const u64 critical = std::clamp<u64>((phys * 25ULL) / 100ULL, u64{1_GiB}, u64{5_GiB});
    return {expected, critical, expected / 2ULL};
}
} // namespace VideoCommon
