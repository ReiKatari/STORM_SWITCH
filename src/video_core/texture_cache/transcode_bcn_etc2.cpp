// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "video_core/texture_cache/transcode_bcn_etc2.h"
#include "video_core/texture_cache/disk_transcode_cache.h"
#include "common/settings.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>

#if defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#define STORM_TRANSCODE_NEON 1
#elif defined(__AVX2__)
#include <immintrin.h>
#define STORM_TRANSCODE_AVX2 1
#elif defined(__SSE2__) || (defined(_MSC_VER) && defined(_M_X64))
#include <emmintrin.h>
#define STORM_TRANSCODE_SSE2 1
#endif

#include "common/alignment.h"
#include "common/div_ceil.h"
#include "common/logging.h"
#include "common/thread_worker.h"
#include "video_core/textures/workers.h"

namespace VideoCommon {

namespace {

using VideoCore::Surface::PixelFormat;

std::atomic<bool> g_hw_etc2_bcn_transcode{false};

// ETC2/EAC pixels are column-major (k = x*4 + y); BCn pixels are row-major (r = y*4 + x).
constexpr std::array<u8, 16> kEtcToBcIdx = {
    0, 4, 8, 12, 1, 5, 9, 13, 2, 6, 10, 14, 3, 7, 11, 15,
};

// Khronos OpenGL ES 3.0 / Vulkan EAC 16x8 modifier table.
constexpr s8 kEacModTable[16][8] = {
    {-3, -6, -9, -15, 2, 5, 8, 14},   // 0
    {-3, -7, -10, -13, 2, 6, 9, 12},  // 1
    {-2, -5, -8, -13, 1, 4, 7, 12},   // 2
    {-2, -4, -6, -13, 1, 3, 5, 12},   // 3
    {-3, -6, -8, -12, 2, 5, 7, 11},   // 4
    {-3, -7, -9, -11, 2, 6, 8, 10},   // 5
    {-4, -7, -8, -11, 3, 6, 7, 10},   // 6
    {-3, -5, -8, -11, 2, 4, 7, 10},   // 7
    {-2, -6, -8, -10, 1, 5, 7, 9},    // 8
    {-2, -5, -8, -10, 1, 4, 7, 9},    // 9
    {-2, -4, -8, -10, 1, 3, 7, 9},    // 10
    {-2, -5, -7, -10, 1, 4, 6, 9},    // 11
    {-3, -4, -7, -10, 2, 3, 6, 9},    // 12
    {-1, -2, -3, -10, 0, 1, 2, 9},    // 13
    {-4, -6, -8, -9, 3, 5, 7, 8},     // 14
    {-3, -5, -7, -9, 2, 4, 6, 8},     // 15
};

// Candidate EAC tables spanning wide linear, medium linear, outlier, and dense linear ranges.
constexpr std::array<u8, 4> kCandidateEacTables = {0, 5, 13, 15};

// Khronos ETC1/ETC2 intensity modifier table (cw 0..7): {small, large}.
constexpr s16 kEtcModTable[8][2] = {
    {2, 8},   {5, 17},  {9, 29},   {13, 42},
    {18, 60}, {24, 80}, {33, 106}, {47, 183},
};

// Khronos ETC2 T-mode distance table.
constexpr s16 kEtc2DistTable[8] = {3, 6, 11, 16, 23, 32, 41, 64};

// Subblock pixel lists in ETC column-major index order (k = x*4 + y).
constexpr u8 kFlip0Sub0[8] = {0, 1, 2, 3, 4, 5, 6, 7};
constexpr u8 kFlip0Sub1[8] = {8, 9, 10, 11, 12, 13, 14, 15};
constexpr u8 kFlip1Sub0[8] = {0, 1, 4, 5, 8, 9, 12, 13};
constexpr u8 kFlip1Sub1[8] = {2, 3, 6, 7, 10, 11, 14, 15};

[[nodiscard]] inline u16 LoadLE16(const u8* p) noexcept {
    return static_cast<u16>(static_cast<u16>(p[0]) | (static_cast<u16>(p[1]) << 8U));
}

[[nodiscard]] inline u32 LoadLE32(const u8* p) noexcept {
    return static_cast<u32>(p[0]) | (static_cast<u32>(p[1]) << 8U) |
           (static_cast<u32>(p[2]) << 16U) | (static_cast<u32>(p[3]) << 24U);
}

[[nodiscard]] inline u64 LoadLE48(const u8* p) noexcept {
    return static_cast<u64>(p[0]) | (static_cast<u64>(p[1]) << 8U) |
           (static_cast<u64>(p[2]) << 16U) | (static_cast<u64>(p[3]) << 24U) |
           (static_cast<u64>(p[4]) << 32U) | (static_cast<u64>(p[5]) << 40U);
}

inline void StoreBE64(u8* dst, u64 v) noexcept {
    dst[0] = static_cast<u8>((v >> 56U) & 0xFFU);
    dst[1] = static_cast<u8>((v >> 48U) & 0xFFU);
    dst[2] = static_cast<u8>((v >> 40U) & 0xFFU);
    dst[3] = static_cast<u8>((v >> 32U) & 0xFFU);
    dst[4] = static_cast<u8>((v >> 24U) & 0xFFU);
    dst[5] = static_cast<u8>((v >> 16U) & 0xFFU);
    dst[6] = static_cast<u8>((v >> 8U) & 0xFFU);
    dst[7] = static_cast<u8>(v & 0xFFU);
}

[[nodiscard]] inline s32 Clamp255(s32 v) noexcept {
    return v < 0 ? 0 : (v > 255 ? 255 : v);
}

[[nodiscard]] inline u8 Expand5To8(u32 v) noexcept {
    return static_cast<u8>((v << 3U) | (v >> 2U));
}

[[nodiscard]] inline u8 Expand4To8(u32 v) noexcept {
    return static_cast<u8>((v << 4U) | v);
}

[[nodiscard]] inline u32 Quantize8To5(s32 v) noexcept {
    return static_cast<u32>(std::clamp((v * 31 + 127) / 255, 0, 31));
}

[[nodiscard]] inline u32 Quantize8To4(s32 v) noexcept {
    return static_cast<u32>(std::clamp((v * 15 + 127) / 255, 0, 15));
}

[[nodiscard]] inline u32 ColorDistSq(s32 r0, s32 g0, s32 b0, s32 r1, s32 g1, s32 b1) noexcept {
    const s32 dr = r0 - r1;
    const s32 dg = g0 - g1;
    const s32 db = b0 - b1;
    return static_cast<u32>(dr * dr + dg * dg + db * db);
}

// ============================================================================
// BC4_UNORM / BC4_SNORM -> EAC_R11_UNORM / EAC_R11_SNORM (8 bytes -> 8 bytes)
// ============================================================================

void TranscodeBc4UnormToEacR11(const u8* src, u8* dst) noexcept {
    const u32 e0 = src[0];
    const u32 e1 = src[1];
    const u64 bits = LoadLE48(src + 2);

    // Fast path: uniform solid block.
    if (e0 == e1 && (bits == 0ULL || e0 == 0U || e0 == 255U)) {
        const u64 header = (static_cast<u64>(e0) << 56U) | (13ULL << 48U);
        // Table 13 index 4 has modifier 0 -> base*8 + 4.
        constexpr u64 all_idx4 = 0x924924924924ULL;
        StoreBE64(dst, header | all_idx4);
        return;
    }

    // Build BC4 8-entry palette in 11-bit target space [0, 2047].
    std::array<s32, 8> pal11{};
    auto to11 = [](u32 v8) noexcept -> s32 {
        return static_cast<s32>((v8 << 3U) | (v8 >> 5U));
    };
    pal11[0] = to11(e0);
    pal11[1] = to11(e1);
    if (e0 > e1) {
        pal11[2] = to11((6U * e0 + 1U * e1 + 3U) / 7U);
        pal11[3] = to11((5U * e0 + 2U * e1 + 3U) / 7U);
        pal11[4] = to11((4U * e0 + 3U * e1 + 3U) / 7U);
        pal11[5] = to11((3U * e0 + 4U * e1 + 3U) / 7U);
        pal11[6] = to11((2U * e0 + 5U * e1 + 3U) / 7U);
        pal11[7] = to11((1U * e0 + 6U * e1 + 3U) / 7U);
    } else {
        pal11[2] = to11((4U * e0 + 1U * e1 + 2U) / 5U);
        pal11[3] = to11((3U * e0 + 2U * e1 + 2U) / 5U);
        pal11[4] = to11((2U * e0 + 3U * e1 + 2U) / 5U);
        pal11[5] = to11((1U * e0 + 4U * e1 + 2U) / 5U);
        pal11[6] = 0;
        pal11[7] = 2047;
    }

    std::array<u8, 8> hist{};
    std::array<u8, 16> bc_idx{};
    s32 min11 = 2047;
    s32 max11 = 0;
    for (u32 r = 0; r < 16U; ++r) {
        const u8 idx = static_cast<u8>((bits >> (r * 3U)) & 7U);
        bc_idx[r] = idx;
        ++hist[idx];
        const s32 v = pal11[idx];
        min11 = (std::min)(min11, v);
        max11 = (std::max)(max11, v);
    }

    if (min11 == max11) {
        const u32 base = static_cast<u32>(std::clamp((min11 - 4 + 4) >> 3, 0, 255));
        const u64 header = (static_cast<u64>(base) << 56U) | (13ULL << 48U);
        constexpr u64 all_idx4 = 0x924924924924ULL;
        StoreBE64(dst, header | all_idx4);
        return;
    }

    const s32 span11 = max11 - min11;
    u64 best_err = (std::numeric_limits<u64>::max)();
    u32 best_base = 0;
    u32 best_mult = 0;
    u32 best_tbl = 15;
    std::array<u8, 8> best_lut{};

    for (const u8 tbl : kCandidateEacTables) {
        const s32 t_span = static_cast<s32>(kEacModTable[tbl][7]) - static_cast<s32>(kEacModTable[tbl][3]);
        const s32 mult = (span11 <= t_span) ? 0 : std::clamp((span11 + t_span * 4) / (t_span * 8), 1, 15);
        const s32 step = (mult == 0) ? 1 : (mult * 8);
        // Every EAC table satisfies mod[3] + mod[7] == -1, so midpoint shifts by +step/2.
        const s32 base = std::clamp(((min11 + max11 + step - 8) + 8) / 16, 0, 255);
        const s32 base11 = base * 8 + 4;

        std::array<s32, 8> eac11{};
        for (u32 j = 0; j < 8U; ++j) {
            eac11[j] = std::clamp(base11 + static_cast<s32>(kEacModTable[tbl][j]) * step, 0, 2047);
        }

        u64 err = 0;
        std::array<u8, 8> lut{};
        for (u32 p = 0; p < 8U; ++p) {
            if (hist[p] == 0U) {
                continue;
            }
            const s32 target = pal11[p];
            s32 min_d = 100000;
            u8 best_j = 0;
            for (u32 j = 0; j < 8U; ++j) {
                const s32 d = std::abs(target - eac11[j]);
                if (d < min_d) {
                    min_d = d;
                    best_j = static_cast<u8>(j);
                }
            }
            lut[p] = best_j;
            err += static_cast<u64>(hist[p]) * static_cast<u64>(min_d) * static_cast<u64>(min_d);
            if (err >= best_err) {
                break;
            }
        }
        if (err < best_err) {
            best_err = err;
            best_base = static_cast<u32>(base);
            best_mult = static_cast<u32>(mult);
            best_tbl = tbl;
            best_lut = lut;
            if (err == 0ULL) {
                break;
            }
        }
    }

    u64 out = (static_cast<u64>(best_base) << 56U) | (static_cast<u64>(best_mult) << 52U) |
              (static_cast<u64>(best_tbl) << 48U);
    for (u32 k = 0; k < 16U; ++k) {
        const u64 idx = best_lut[bc_idx[kEtcToBcIdx[k]]];
        out |= idx << ((15U - k) * 3U);
    }
    StoreBE64(dst, out);
}

void TranscodeBc4SnormToEacR11(const u8* src, u8* dst) noexcept {
    auto clamp_s8 = [](s32 v) noexcept -> s32 { return v < -127 ? -127 : (v > 127 ? 127 : v); };
    const s32 e0 = clamp_s8(static_cast<s8>(src[0]));
    const s32 e1 = clamp_s8(static_cast<s8>(src[1]));
    const u64 bits = LoadLE48(src + 2);

    auto to11s = [](s32 v8) noexcept -> s32 {
        return (v8 * 1023 + (v8 >= 0 ? 63 : -63)) / 127;
    };

    std::array<s32, 8> pal11{};
    pal11[0] = to11s(e0);
    pal11[1] = to11s(e1);
    if (e0 > e1) {
        pal11[2] = to11s((6 * e0 + 1 * e1) / 7);
        pal11[3] = to11s((5 * e0 + 2 * e1) / 7);
        pal11[4] = to11s((4 * e0 + 3 * e1) / 7);
        pal11[5] = to11s((3 * e0 + 4 * e1) / 7);
        pal11[6] = to11s((2 * e0 + 5 * e1) / 7);
        pal11[7] = to11s((1 * e0 + 6 * e1) / 7);
    } else {
        pal11[2] = to11s((4 * e0 + 1 * e1) / 5);
        pal11[3] = to11s((3 * e0 + 2 * e1) / 5);
        pal11[4] = to11s((2 * e0 + 3 * e1) / 5);
        pal11[5] = to11s((1 * e0 + 4 * e1) / 5);
        pal11[6] = -1023;
        pal11[7] = 1023;
    }

    std::array<u8, 8> hist{};
    std::array<u8, 16> bc_idx{};
    s32 min11 = 1023;
    s32 max11 = -1023;
    for (u32 r = 0; r < 16U; ++r) {
        const u8 idx = static_cast<u8>((bits >> (r * 3U)) & 7U);
        bc_idx[r] = idx;
        ++hist[idx];
        const s32 v = pal11[idx];
        min11 = (std::min)(min11, v);
        max11 = (std::max)(max11, v);
    }

    if (min11 == max11) {
        const s32 base_s = std::clamp((min11 + (min11 >= 0 ? 4 : -4)) / 8, -127, 127);
        const u8 base_u = static_cast<u8>(static_cast<s8>(base_s));
        const u64 header = (static_cast<u64>(base_u) << 56U) | (13ULL << 48U);
        constexpr u64 all_idx4 = 0x924924924924ULL;
        StoreBE64(dst, header | all_idx4);
        return;
    }

    const s32 span11 = max11 - min11;
    u64 best_err = (std::numeric_limits<u64>::max)();
    s32 best_base = 0;
    u32 best_mult = 0;
    u32 best_tbl = 15;
    std::array<u8, 8> best_lut{};

    for (const u8 tbl : kCandidateEacTables) {
        const s32 t_span = static_cast<s32>(kEacModTable[tbl][7]) - static_cast<s32>(kEacModTable[tbl][3]);
        const s32 mult = (span11 <= t_span) ? 0 : std::clamp((span11 + t_span * 4) / (t_span * 8), 1, 15);
        const s32 step = (mult == 0) ? 1 : (mult * 8);
        const s32 mid = min11 + max11 + step;
        const s32 base = std::clamp((mid + (mid >= 0 ? 8 : -8)) / 16, -127, 127);
        const s32 base11 = base * 8;

        std::array<s32, 8> eac11{};
        for (u32 j = 0; j < 8U; ++j) {
            eac11[j] = std::clamp(base11 + static_cast<s32>(kEacModTable[tbl][j]) * step, -1023, 1023);
        }

        u64 err = 0;
        std::array<u8, 8> lut{};
        for (u32 p = 0; p < 8U; ++p) {
            if (hist[p] == 0U) {
                continue;
            }
            const s32 target = pal11[p];
            s32 min_d = 100000;
            u8 best_j = 0;
            for (u32 j = 0; j < 8U; ++j) {
                const s32 d = std::abs(target - eac11[j]);
                if (d < min_d) {
                    min_d = d;
                    best_j = static_cast<u8>(j);
                }
            }
            lut[p] = best_j;
            err += static_cast<u64>(hist[p]) * static_cast<u64>(min_d) * static_cast<u64>(min_d);
            if (err >= best_err) {
                break;
            }
        }
        if (err < best_err) {
            best_err = err;
            best_base = base;
            best_mult = static_cast<u32>(mult);
            best_tbl = tbl;
            best_lut = lut;
            if (err == 0ULL) {
                break;
            }
        }
    }

    const u8 base_u = static_cast<u8>(static_cast<s8>(best_base));
    u64 out = (static_cast<u64>(base_u) << 56U) | (static_cast<u64>(best_mult) << 52U) |
              (static_cast<u64>(best_tbl) << 48U);
    for (u32 k = 0; k < 16U; ++k) {
        const u64 idx = best_lut[bc_idx[kEtcToBcIdx[k]]];
        out |= idx << ((15U - k) * 3U);
    }
    StoreBE64(dst, out);
}

// ============================================================================
// EAC 8-bit Alpha encoder for ETC2_R8G8B8A8 (from BC2 explicit 4-bit or BC3)
// ============================================================================

void EncodeEacAlpha8(const u8 alphas_bc[16], u8* dst) noexcept {
    u8 min_a = 255;
    u8 max_a = 0;
#if defined(STORM_TRANSCODE_NEON) && (defined(__aarch64__) || defined(_M_ARM64))
    const uint8x16_t va = vld1q_u8(alphas_bc);
    min_a = vminvq_u8(va);
    max_a = vmaxvq_u8(va);
#elif defined(STORM_TRANSCODE_AVX2) || defined(STORM_TRANSCODE_SSE2)
    __m128i vmin = _mm_loadu_si128(reinterpret_cast<const __m128i*>(alphas_bc));
    __m128i vmax = vmin;
    vmin = _mm_min_epu8(vmin, _mm_srli_si128(vmin, 8));
    vmax = _mm_max_epu8(vmax, _mm_srli_si128(vmax, 8));
    vmin = _mm_min_epu8(vmin, _mm_srli_si128(vmin, 4));
    vmax = _mm_max_epu8(vmax, _mm_srli_si128(vmax, 4));
    vmin = _mm_min_epu8(vmin, _mm_srli_si128(vmin, 2));
    vmax = _mm_max_epu8(vmax, _mm_srli_si128(vmax, 2));
    vmin = _mm_min_epu8(vmin, _mm_srli_si128(vmin, 1));
    vmax = _mm_max_epu8(vmax, _mm_srli_si128(vmax, 1));
    min_a = static_cast<u8>(_mm_cvtsi128_si32(vmin) & 0xFF);
    max_a = static_cast<u8>(_mm_cvtsi128_si32(vmax) & 0xFF);
#else
    for (u32 i = 0; i < 16U; ++i) {
        min_a = (std::min)(min_a, alphas_bc[i]);
        max_a = (std::max)(max_a, alphas_bc[i]);
    }
#endif
    if (min_a == max_a) {
        // Constant alpha: mult = 0 -> hardware decodes clamp(base + 0) = base.
        StoreBE64(dst, static_cast<u64>(min_a) << 56U);
        return;
    }

    const s32 span = static_cast<s32>(max_a) - static_cast<s32>(min_a);
    u32 best_err = (std::numeric_limits<u32>::max)();
    u32 best_base = 0;
    u32 best_mult = 1;
    u32 best_tbl = 15;
    std::array<u8, 16> best_idx_bc{};

    for (const u8 tbl : kCandidateEacTables) {
        const s32 t_span = static_cast<s32>(kEacModTable[tbl][7]) - static_cast<s32>(kEacModTable[tbl][3]);
        const s32 mult = std::clamp((span + t_span / 2) / t_span, 1, 15);
        const s32 base = std::clamp((static_cast<s32>(min_a) + static_cast<s32>(max_a) + mult) / 2, 0, 255);

        std::array<s32, 8> eac8{};
        for (u32 j = 0; j < 8U; ++j) {
            eac8[j] = Clamp255(base + static_cast<s32>(kEacModTable[tbl][j]) * mult);
        }

        u32 err = 0;
        std::array<u8, 16> idx_bc{};
        for (u32 r = 0; r < 16U; ++r) {
            const s32 target = alphas_bc[r];
            s32 min_d = 1000;
            u8 best_j = 0;
            for (u32 j = 0; j < 8U; ++j) {
                const s32 d = std::abs(target - eac8[j]);
                if (d < min_d) {
                    min_d = d;
                    best_j = static_cast<u8>(j);
                }
            }
            idx_bc[r] = best_j;
            err += static_cast<u32>(min_d * min_d);
            if (err >= best_err) {
                break;
            }
        }
        if (err < best_err) {
            best_err = err;
            best_base = static_cast<u32>(base);
            best_mult = static_cast<u32>(mult);
            best_tbl = tbl;
            best_idx_bc = idx_bc;
            if (err == 0U) {
                break;
            }
        }
    }

    u64 out = (static_cast<u64>(best_base) << 56U) | (static_cast<u64>(best_mult) << 52U) |
              (static_cast<u64>(best_tbl) << 48U);
    for (u32 k = 0; k < 16U; ++k) {
        const u64 idx = best_idx_bc[kEtcToBcIdx[k]];
        out |= idx << ((15U - k) * 3U);
    }
    StoreBE64(dst, out);
}

void TranscodeBc3AlphaToEacAlpha8(const u8* src, u8* dst) noexcept {
    const u32 e0 = src[0];
    const u32 e1 = src[1];
    const u64 bits = LoadLE48(src + 2);
    if (e0 == e1 && (bits == 0ULL || e0 == 0U || e0 == 255U)) {
        StoreBE64(dst, static_cast<u64>(e0) << 56U);
        return;
    }

    std::array<u8, 8> pal{};
    pal[0] = static_cast<u8>(e0);
    pal[1] = static_cast<u8>(e1);
    if (e0 > e1) {
        pal[2] = static_cast<u8>((6U * e0 + 1U * e1 + 3U) / 7U);
        pal[3] = static_cast<u8>((5U * e0 + 2U * e1 + 3U) / 7U);
        pal[4] = static_cast<u8>((4U * e0 + 3U * e1 + 3U) / 7U);
        pal[5] = static_cast<u8>((3U * e0 + 4U * e1 + 3U) / 7U);
        pal[6] = static_cast<u8>((2U * e0 + 5U * e1 + 3U) / 7U);
        pal[7] = static_cast<u8>((1U * e0 + 6U * e1 + 3U) / 7U);
    } else {
        pal[2] = static_cast<u8>((4U * e0 + 1U * e1 + 2U) / 5U);
        pal[3] = static_cast<u8>((3U * e0 + 2U * e1 + 2U) / 5U);
        pal[4] = static_cast<u8>((2U * e0 + 3U * e1 + 2U) / 5U);
        pal[5] = static_cast<u8>((1U * e0 + 4U * e1 + 2U) / 5U);
        pal[6] = 0U;
        pal[7] = 255U;
    }

    u8 alphas[16];
    for (u32 r = 0; r < 16U; ++r) {
        alphas[r] = pal[(bits >> (r * 3U)) & 7U];
    }
    EncodeEacAlpha8(alphas, dst);
}

void TranscodeBc2AlphaToEacAlpha8(const u8* src, u8* dst) noexcept {
    u8 alphas[16];
    for (u32 i = 0; i < 8U; ++i) {
        const u8 b = src[i];
        alphas[i * 2U] = static_cast<u8>((b & 0x0FU) * 17U);
        alphas[i * 2U + 1U] = static_cast<u8>((b >> 4U) * 17U);
    }
    EncodeEacAlpha8(alphas, dst);
}

// ============================================================================
// BC1 color block decoding + ETC2_RGB8 / ETC2_RGB8A1 high-PSNR encoder
// ============================================================================

struct DecodedBc1Block {
    std::array<u8, 16> r{};
    std::array<u8, 16> g{};
    std::array<u8, 16> b{};
    u16 opaque_mask{0xFFFFU}; // bit k (column-major) = 1 if opaque, 0 if transparent
    u8 c0_rgb[3]{};
    u8 c1_rgb[3]{};
    bool has_transparency{false};
};

void DecodeBc1ColorBlock(const u8* src, bool allow_punchthrough, DecodedBc1Block& out) noexcept {
    const u16 c0 = LoadLE16(src);
    const u16 c1 = LoadLE16(src + 2);
    const u32 idx_bits = LoadLE32(src + 4);

    const u32 r0 = ((c0 >> 11U) & 31U);
    const u32 g0 = ((c0 >> 5U) & 63U);
    const u32 b0 = (c0 & 31U);
    const u32 r1 = ((c1 >> 11U) & 31U);
    const u32 g1 = ((c1 >> 5U) & 63U);
    const u32 b1 = (c1 & 31U);

    std::array<std::array<u8, 3>, 4> pal{};
    pal[0] = {static_cast<u8>((r0 << 3U) | (r0 >> 2U)),
              static_cast<u8>((g0 << 2U) | (g0 >> 4U)),
              static_cast<u8>((b0 << 3U) | (b0 >> 2U))};
    pal[1] = {static_cast<u8>((r1 << 3U) | (r1 >> 2U)),
              static_cast<u8>((g1 << 2U) | (g1 >> 4U)),
              static_cast<u8>((b1 << 3U) | (b1 >> 2U))};
    out.c0_rgb[0] = pal[0][0];
    out.c0_rgb[1] = pal[0][1];
    out.c0_rgb[2] = pal[0][2];
    out.c1_rgb[0] = pal[1][0];
    out.c1_rgb[1] = pal[1][1];
    out.c1_rgb[2] = pal[1][2];

    const bool three_color_mode = allow_punchthrough && (c0 <= c1);
    if (!three_color_mode) {
        pal[2] = {static_cast<u8>((2U * pal[0][0] + pal[1][0] + 1U) / 3U),
                  static_cast<u8>((2U * pal[0][1] + pal[1][1] + 1U) / 3U),
                  static_cast<u8>((2U * pal[0][2] + pal[1][2] + 1U) / 3U)};
        pal[3] = {static_cast<u8>((pal[0][0] + 2U * pal[1][0] + 1U) / 3U),
                  static_cast<u8>((pal[0][1] + 2U * pal[1][1] + 1U) / 3U),
                  static_cast<u8>((pal[0][2] + 2U * pal[1][2] + 1U) / 3U)};
    } else {
        pal[2] = {static_cast<u8>((pal[0][0] + pal[1][0]) >> 1U),
                  static_cast<u8>((pal[0][1] + pal[1][1]) >> 1U),
                  static_cast<u8>((pal[0][2] + pal[1][2]) >> 1U)};
        pal[3] = {0, 0, 0};
    }

    u16 op_mask = 0xFFFFU;
    bool has_trans = false;
    // Decode directly into ETC column-major order (k = x*4 + y) so all downstream loops are linear!
    for (u32 k = 0; k < 16U; ++k) {
        const u32 r_idx = kEtcToBcIdx[k];
        const u32 code = (idx_bits >> (r_idx * 2U)) & 3U;
        out.r[k] = pal[code][0];
        out.g[k] = pal[code][1];
        out.b[k] = pal[code][2];
        if (three_color_mode && code == 3U) {
            op_mask &= static_cast<u16>(~(1U << k));
            has_trans = true;
        }
    }
    out.opaque_mask = op_mask;
    out.has_transparency = has_trans;
}

struct SubblockResult {
    u32 cw{0};
    u32 error{0};
    u32 msb_bits{0};
    u32 lsb_bits{0};
};

// Finds optimal ETC modifier codeword (0..7) and pixel selector bits for an 8-pixel subblock.
SubblockResult FitSubblock(const DecodedBc1Block& blk, const u8 pixels[8], s32 br, s32 bg, s32 bb,
                           bool punchthrough_mode) noexcept {
    SubblockResult best{};
    best.error = (std::numeric_limits<u32>::max)();

    for (u32 cw = 0; cw < 8U; ++cw) {
        s32 mods[4];
        if (!punchthrough_mode) {
            // Standard ETC opaque: (0,0)=+small, (0,1)=+large, (1,0)=-small, (1,1)=-large
            mods[0] = kEtcModTable[cw][0];
            mods[1] = kEtcModTable[cw][1];
            mods[2] = -kEtcModTable[cw][0];
            mods[3] = -kEtcModTable[cw][1];
        } else {
            // Punchthrough ETC2 Table C.12: (0,0)=0, (0,1)=+large, (1,0)=transparent, (1,1)=-large
            mods[0] = 0;
            mods[1] = kEtcModTable[cw][1];
            mods[2] = 0;
            mods[3] = -kEtcModTable[cw][1];
        }

        s32 cr[4], cg[4], cb[4];
        for (u32 m = 0; m < 4U; ++m) {
            cr[m] = Clamp255(br + mods[m]);
            cg[m] = Clamp255(bg + mods[m]);
            cb[m] = Clamp255(bb + mods[m]);
        }

        u32 err = 0;
        u32 msb = 0;
        u32 lsb = 0;
        for (u32 i = 0; i < 8U; ++i) {
            const u32 k = pixels[i];
            if (punchthrough_mode && ((blk.opaque_mask >> k) & 1U) == 0U) {
                // Transparent pixel MUST use (msb=1, lsb=0).
                msb |= (1U << k);
                continue;
            }
            const s32 pr = blk.r[k];
            const s32 pg = blk.g[k];
            const s32 pb = blk.b[k];

            u32 d0 = ColorDistSq(pr, pg, pb, cr[0], cg[0], cb[0]);
            u32 d1 = ColorDistSq(pr, pg, pb, cr[1], cg[1], cb[1]);
            u32 d3 = ColorDistSq(pr, pg, pb, cr[3], cg[3], cb[3]);
            u32 best_m = 0;
            u32 best_d = d0;
            if (d1 < best_d) {
                best_d = d1;
                best_m = 1;
            }
            if (!punchthrough_mode) {
                const u32 d2 = ColorDistSq(pr, pg, pb, cr[2], cg[2], cb[2]);
                if (d2 < best_d) {
                    best_d = d2;
                    best_m = 2;
                }
            }
            if (d3 < best_d) {
                best_d = d3;
                best_m = 3;
            }
            err += best_d;
            if (err >= best.error) {
                break;
            }
            if ((best_m & 2U) != 0U) {
                msb |= (1U << k);
            }
            if ((best_m & 1U) != 0U) {
                lsb |= (1U << k);
            }
        }

        if (err < best.error) {
            best.error = err;
            best.cw = cw;
            best.msb_bits = msb;
            best.lsb_bits = lsb;
            if (err == 0U) {
                break;
            }
        }
    }
    return best;
}

void SubblockMean(const DecodedBc1Block& blk, const u8 pixels[8], bool punchthrough_mode,
                  s32& out_r, s32& out_g, s32& out_b) noexcept {
    s32 sr = 0, sg = 0, sb = 0, cnt = 0;
    for (u32 i = 0; i < 8U; ++i) {
        const u32 k = pixels[i];
        if (punchthrough_mode && ((blk.opaque_mask >> k) & 1U) == 0U) {
            continue;
        }
        sr += blk.r[k];
        sg += blk.g[k];
        sb += blk.b[k];
        ++cnt;
    }
    if (cnt == 0) {
        out_r = out_g = out_b = 0;
        return;
    }
    out_r = (sr + cnt / 2) / cnt;
    out_g = (sg + cnt / 2) / cnt;
    out_b = (sb + cnt / 2) / cnt;
}

// Encodes ETC2 T-mode block using the BC1 endpoint pair (sharp 2-tone edges, UI text, alpha cutout).
u32 EncodeTModeCandidate(const DecodedBc1Block& blk, bool opaque_bit, u64& out_block) noexcept {
    const u32 r1_4 = Quantize8To4(blk.c0_rgb[0]);
    const u32 g1_4 = Quantize8To4(blk.c0_rgb[1]);
    const u32 b1_4 = Quantize8To4(blk.c0_rgb[2]);
    const u32 r2_4 = Quantize8To4(blk.c1_rgb[0]);
    const u32 g2_4 = Quantize8To4(blk.c1_rgb[1]);
    const u32 b2_4 = Quantize8To4(blk.c1_rgb[2]);

    const s32 p0r = Expand4To8(r1_4), p0g = Expand4To8(g1_4), p0b = Expand4To8(b1_4);
    const s32 c2r = Expand4To8(r2_4), c2g = Expand4To8(g2_4), c2b = Expand4To8(b2_4);

    u32 best_err = (std::numeric_limits<u32>::max)();
    u32 best_dist = 0;
    u32 best_lo = 0;

    const bool punchthrough = !opaque_bit;
    for (u32 d_idx = 0; d_idx < 8U; ++d_idx) {
        const s32 dist = kEtc2DistTable[d_idx];
        const s32 cr[4] = {p0r, Clamp255(c2r + dist), c2r, Clamp255(c2r - dist)};
        const s32 cg[4] = {p0g, Clamp255(c2g + dist), c2g, Clamp255(c2g - dist)};
        const s32 cb[4] = {p0b, Clamp255(c2b + dist), c2b, Clamp255(c2b - dist)};

        u32 err = 0;
        u32 msb = 0;
        u32 lsb = 0;
        for (u32 k = 0; k < 16U; ++k) {
            if (punchthrough && ((blk.opaque_mask >> k) & 1U) == 0U) {
                msb |= (1U << k); // index 2 = transparent
                continue;
            }
            const s32 pr = blk.r[k], pg = blk.g[k], pb = blk.b[k];
            u32 d0 = ColorDistSq(pr, pg, pb, cr[0], cg[0], cb[0]);
            u32 d1 = ColorDistSq(pr, pg, pb, cr[1], cg[1], cb[1]);
            u32 d3 = ColorDistSq(pr, pg, pb, cr[3], cg[3], cb[3]);
            u32 best_m = 0;
            u32 best_d = d0;
            if (d1 < best_d) {
                best_d = d1;
                best_m = 1;
            }
            if (!punchthrough) {
                const u32 d2 = ColorDistSq(pr, pg, pb, cr[2], cg[2], cb[2]);
                if (d2 < best_d) {
                    best_d = d2;
                    best_m = 2;
                }
            }
            if (d3 < best_d) {
                best_d = d3;
                best_m = 3;
            }
            err += best_d;
            if (err >= best_err) {
                break;
            }
            if ((best_m & 2U) != 0U) {
                msb |= (1U << k);
            }
            if ((best_m & 1U) != 0U) {
                lsb |= (1U << k);
            }
        }
        if (err < best_err) {
            best_err = err;
            best_dist = d_idx;
            best_lo = (msb << 16U) | lsb;
            if (err == 0U) {
                break;
            }
        }
    }

    const u32 r1a = (r1_4 >> 2U) & 3U;
    const u32 r1b = r1_4 & 3U;
    // Guaranteed R + dR overflow for every (r1a, r1b) pair in [0..3] x [0..3].
    const u32 top3 = (r1a + r1b < 4U) ? 0U : 7U;
    const u32 sign_bit = (r1a + r1b < 4U) ? 1U : 0U;
    const u32 da = (best_dist >> 1U) & 3U;
    const u32 db = best_dist & 1U;
    const u32 hi = (top3 << 29U) | (r1a << 27U) | (sign_bit << 26U) | (r1b << 24U) |
                   (g1_4 << 20U) | (b1_4 << 16U) | (r2_4 << 12U) | (g2_4 << 8U) |
                   (b2_4 << 4U) | (da << 2U) | ((opaque_bit ? 1U : 0U) << 1U) | db;
    out_block = (static_cast<u64>(hi) << 32U) | static_cast<u64>(best_lo);
    return best_err;
}

void EncodeEtc2ColorBlock(const DecodedBc1Block& blk, bool is_rgb8a1, u8* dst) noexcept {
    const bool punchthrough = is_rgb8a1 && blk.has_transparency;
    const bool bit33_opaque_or_diff = !punchthrough;

    u32 best_err = (std::numeric_limits<u32>::max)();
    u64 best_block = 0;

    // 1. Differential mode (vertical flip=0 and horizontal flip=1) + Individual mode (RGB8 only).
    for (u32 flip = 0; flip < 2U; ++flip) {
        const u8* sub0 = flip == 0U ? kFlip0Sub0 : kFlip1Sub0;
        const u8* sub1 = flip == 0U ? kFlip0Sub1 : kFlip1Sub1;

        s32 m0r, m0g, m0b, m1r, m1g, m1b;
        SubblockMean(blk, sub0, punchthrough, m0r, m0g, m0b);
        SubblockMean(blk, sub1, punchthrough, m1r, m1g, m1b);

        const u32 r1_5 = Quantize8To5(m0r);
        const u32 g1_5 = Quantize8To5(m0g);
        const u32 b1_5 = Quantize8To5(m0b);
        const u32 r2_5_raw = Quantize8To5(m1r);
        const u32 g2_5_raw = Quantize8To5(m1g);
        const u32 b2_5_raw = Quantize8To5(m1b);

        const s32 dr = std::clamp(static_cast<s32>(r2_5_raw) - static_cast<s32>(r1_5), -4, 3);
        const s32 dg = std::clamp(static_cast<s32>(g2_5_raw) - static_cast<s32>(g1_5), -4, 3);
        const s32 db = std::clamp(static_cast<s32>(b2_5_raw) - static_cast<s32>(b1_5), -4, 3);

        // Ensure R1+dR, G1+dG, B1+dB remain strictly inside [0, 31] so we don't trigger T/H/Planar.
        const s32 r2_5 = std::clamp(static_cast<s32>(r1_5) + dr, 0, 31);
        const s32 g2_5 = std::clamp(static_cast<s32>(g1_5) + dg, 0, 31);
        const s32 b2_5 = std::clamp(static_cast<s32>(b1_5) + db, 0, 31);
        const s32 dr_safe = r2_5 - static_cast<s32>(r1_5);
        const s32 dg_safe = g2_5 - static_cast<s32>(g1_5);
        const s32 db_safe = b2_5 - static_cast<s32>(b1_5);

        const SubblockResult res0 = FitSubblock(
            blk, sub0, Expand5To8(r1_5), Expand5To8(g1_5), Expand5To8(b1_5), punchthrough);
        const SubblockResult res1 = FitSubblock(
            blk, sub1, Expand5To8(static_cast<u32>(r2_5)), Expand5To8(static_cast<u32>(g2_5)),
            Expand5To8(static_cast<u32>(b2_5)), punchthrough);

        const u32 diff_err = res0.error + res1.error;
        if (diff_err < best_err) {
            best_err = diff_err;
            const u32 hi = (r1_5 << 27U) | ((static_cast<u32>(dr_safe) & 7U) << 24U) |
                           (g1_5 << 19U) | ((static_cast<u32>(dg_safe) & 7U) << 16U) |
                           (b1_5 << 11U) | ((static_cast<u32>(db_safe) & 7U) << 8U) |
                           (res0.cw << 5U) | (res1.cw << 2U) |
                           ((bit33_opaque_or_diff ? 1U : 0U) << 1U) | flip;
            const u32 lo = ((res0.msb_bits | res1.msb_bits) << 16U) |
                           (res0.lsb_bits | res1.lsb_bits);
            best_block = (static_cast<u64>(hi) << 32U) | static_cast<u64>(lo);
        }

        // ETC1 Individual mode (diff=0) is valid in ETC2_RGB8 (BC2/BC3) when subblocks diverge
        // beyond the 3-bit signed differential range [-4, +3].
        if (!is_rgb8a1 && (r2_5 != static_cast<s32>(r2_5_raw) ||
                           g2_5 != static_cast<s32>(g2_5_raw) ||
                           b2_5 != static_cast<s32>(b2_5_raw))) {
            const u32 r1_4 = Quantize8To4(m0r);
            const u32 g1_4 = Quantize8To4(m0g);
            const u32 b1_4 = Quantize8To4(m0b);
            const u32 r2_4 = Quantize8To4(m1r);
            const u32 g2_4 = Quantize8To4(m1g);
            const u32 b2_4 = Quantize8To4(m1b);
            const SubblockResult i0 = FitSubblock(
                blk, sub0, Expand4To8(r1_4), Expand4To8(g1_4), Expand4To8(b1_4), false);
            const SubblockResult i1 = FitSubblock(
                blk, sub1, Expand4To8(r2_4), Expand4To8(g2_4), Expand4To8(b2_4), false);
            const u32 ind_err = i0.error + i1.error;
            if (ind_err < best_err) {
                best_err = ind_err;
                const u32 hi = (r1_4 << 28U) | (r2_4 << 24U) | (g1_4 << 20U) | (g2_4 << 16U) |
                               (b1_4 << 12U) | (b2_4 << 8U) | (i0.cw << 5U) | (i1.cw << 2U) | flip;
                const u32 lo = ((i0.msb_bits | i1.msb_bits) << 16U) | (i0.lsb_bits | i1.lsb_bits);
                best_block = (static_cast<u64>(hi) << 32U) | static_cast<u64>(lo);
            }
        }
    }

    // 2. Try ETC2 T-mode if differential error is noticeable (crisp 2-color edges & UI text).
    if (best_err > 128U) {
        u64 t_block = 0;
        const u32 t_err = EncodeTModeCandidate(blk, bit33_opaque_or_diff, t_block);
        if (t_err < best_err) {
            best_block = t_block;
        }
    }

    StoreBE64(dst, best_block);
}

void TranscodeBc1Block(const u8* src, u8* dst) noexcept {
    DecodedBc1Block blk;
    DecodeBc1ColorBlock(src, true, blk);
    EncodeEtc2ColorBlock(blk, true, dst);
}

void TranscodeBc2Block(const u8* src, u8* dst) noexcept {
    TranscodeBc2AlphaToEacAlpha8(src, dst);
    DecodedBc1Block blk;
    DecodeBc1ColorBlock(src + 8, false, blk);
    EncodeEtc2ColorBlock(blk, false, dst + 8);
}

void TranscodeBc3Block(const u8* src, u8* dst) noexcept {
    TranscodeBc3AlphaToEacAlpha8(src, dst);
    DecodedBc1Block blk;
    DecodeBc1ColorBlock(src + 8, false, blk);
    EncodeEtc2ColorBlock(blk, false, dst + 8);
}

void TranscodeBc5UnormBlock(const u8* src, u8* dst) noexcept {
    TranscodeBc4UnormToEacR11(src, dst);
    TranscodeBc4UnormToEacR11(src + 8, dst + 8);
}

void TranscodeBc5SnormBlock(const u8* src, u8* dst) noexcept {
    TranscodeBc4SnormToEacR11(src, dst);
    TranscodeBc4SnormToEacR11(src + 8, dst + 8);
}

constexpr u32 BcnBlockBytes(PixelFormat format) noexcept {
    switch (format) {
    case PixelFormat::BC1_RGBA_UNORM:
    case PixelFormat::BC1_RGBA_SRGB:
    case PixelFormat::BC4_UNORM:
    case PixelFormat::BC4_SNORM:
        return 8U;
    default:
        return 16U;
    }
}

using BlockFn = void (*)(const u8*, u8*) noexcept;

BlockFn SelectBlockTranscoder(PixelFormat format) noexcept {
    switch (format) {
    case PixelFormat::BC1_RGBA_UNORM:
    case PixelFormat::BC1_RGBA_SRGB:
        return &TranscodeBc1Block;
    case PixelFormat::BC2_UNORM:
    case PixelFormat::BC2_SRGB:
        return &TranscodeBc2Block;
    case PixelFormat::BC3_UNORM:
    case PixelFormat::BC3_SRGB:
        return &TranscodeBc3Block;
    case PixelFormat::BC4_UNORM:
        return &TranscodeBc4UnormToEacR11;
    case PixelFormat::BC4_SNORM:
        return &TranscodeBc4SnormToEacR11;
    case PixelFormat::BC5_UNORM:
        return &TranscodeBc5UnormBlock;
    case PixelFormat::BC5_SNORM:
        return &TranscodeBc5SnormBlock;
    default:
        return nullptr;
    }
}

} // Anonymous namespace

void SetHardwareEtc2BcnTranscodeEnabled(bool enabled) noexcept {
    g_hw_etc2_bcn_transcode.store(enabled, std::memory_order_relaxed);
}

bool IsHardwareEtc2BcnTranscodeEnabled() noexcept {
    return g_hw_etc2_bcn_transcode.load(std::memory_order_relaxed);
}

bool CanTranscodeBcnToEtc2(PixelFormat format) noexcept {
    switch (format) {
    case PixelFormat::BC1_RGBA_UNORM:
    case PixelFormat::BC1_RGBA_SRGB:
    case PixelFormat::BC2_UNORM:
    case PixelFormat::BC2_SRGB:
    case PixelFormat::BC3_UNORM:
    case PixelFormat::BC3_SRGB:
    case PixelFormat::BC4_UNORM:
    case PixelFormat::BC4_SNORM:
    case PixelFormat::BC5_UNORM:
    case PixelFormat::BC5_SNORM:
        return true;
    default:
        return false;
    }
}

bool ShouldTranscodeBcnToEtc2(const ImageInfo& info) noexcept {
    if (info.type != ImageType::e2D) {
        return false;
    }
    return IsHardwareEtc2BcnTranscodeEnabled() && CanTranscodeBcnToEtc2(info.format);
}

void TranscodeBcnToEtc2(std::span<const u8> input, std::span<u8> output, BufferImageCopy& copy,
                        PixelFormat pixel_format) {
    const BlockFn block_fn = SelectBlockTranscoder(pixel_format);
    if (block_fn == nullptr || input.empty() || output.empty()) {
        return;
    }
    const u32 width = copy.image_extent.width;
    const u32 height = copy.image_extent.height;
    const u32 depth = copy.image_extent.depth;
    const u32 layers = static_cast<u32>((std::max)(copy.image_subresource.num_layers, 1));
    if (width == 0U || height == 0U || depth == 0U) {
        return;
    }

    const u32 block_bytes = BcnBlockBytes(pixel_format);
    const size_t blocks_x = Common::DivCeil(width, 4U);
    const size_t blocks_y = Common::DivCeil(height, 4U);
    const size_t total_block_rows = static_cast<size_t>(layers) * static_cast<size_t>(depth) * blocks_y;
    const size_t src_row_stride =
        (copy.buffer_row_length > 0U ? Common::DivCeil(copy.buffer_row_length, 4U) : blocks_x) *
        block_bytes;
    const size_t dst_row_stride = blocks_x * block_bytes;

    const auto run_rows = [src_base = input.data(), src_size = input.size(),
                           dst_base = output.data(), dst_size = output.size(), blocks_x,
                           block_bytes, src_row_stride, dst_row_stride,
                           block_fn](size_t row_begin, size_t row_end) noexcept {
        for (size_t row = row_begin; row < row_end; ++row) {
            const size_t src_off = row * src_row_stride;
            const size_t dst_off = row * dst_row_stride;
            if (src_off >= src_size || dst_off >= dst_size) {
                break;
            }
            const size_t avail_src_blocks = (src_size - src_off) / block_bytes;
            const size_t avail_dst_blocks = (dst_size - dst_off) / block_bytes;
            const size_t count = (std::min)({blocks_x, avail_src_blocks, avail_dst_blocks});
            const u8* s = src_base + src_off;
            u8* d = dst_base + dst_off;
            for (size_t bx = 0; bx < count; ++bx) {
                block_fn(s, d);
                s += block_bytes;
                d += block_bytes;
            }
        }
    };

    // Parallel stripe transcode for textures >= 256x256 (or >= 4096 blocks total).
    const size_t total_blocks = total_block_rows * blocks_x;
    auto& workers = Tegra::Texture::GetThreadWorkers();
    const size_t active_workers = workers.MaxActiveWorkers();
    if (width >= 256U && height >= 256U && total_blocks >= 4096ULL && active_workers > 1ULL &&
        total_block_rows >= 8ULL) {
        const size_t num_stripes = (std::min<size_t>)(active_workers, (std::min<size_t>)(4ULL, total_block_rows / 4ULL));
        const size_t rows_per_stripe = (total_block_rows + num_stripes - 1ULL) / num_stripes;
        std::atomic<size_t> remaining{num_stripes - 1ULL};
        for (size_t s = 1; s < num_stripes; ++s) {
            const size_t r0 = s * rows_per_stripe;
            const size_t r1 = (std::min)(r0 + rows_per_stripe, total_block_rows);
            workers.QueueWork(
                [run_rows, r0, r1, &remaining] {
                    run_rows(r0, r1);
                    remaining.fetch_sub(1ULL, std::memory_order_release);
                },
                Common::ThreadWorker::Priority::High);
        }
        run_rows(0, (std::min)(rows_per_stripe, total_block_rows));
        while (remaining.load(std::memory_order_acquire) > 0ULL) {
            if (!workers.RunOneTask(Common::ThreadWorker::Priority::High)) {
                std::this_thread::yield();
            }
        }
        return;
    }

    run_rows(0, total_block_rows);
}

void TranscodeBcnToEtc2Image(std::span<const u8> input, const ImageInfo& info,
                             std::span<u8> output, std::span<BufferImageCopy> copies) {
    const u32 block_bytes = BcnBlockBytes(info.format);
    size_t total_out_bytes = 0;
    for (const BufferImageCopy& copy : copies) {
        const u32 level = static_cast<u32>(copy.image_subresource.base_level);
        const u32 mip_w = (std::max<u32>)(info.size.width >> level, 1U);
        const u32 mip_h = (std::max<u32>)(info.size.height >> level, 1U);
        const u32 mip_d = (std::max<u32>)(info.size.depth >> level, 1U);
        const size_t layers = static_cast<size_t>((std::max)(copy.image_subresource.num_layers, 1));
        total_out_bytes += Common::DivCeil(mip_w, 4U) * Common::DivCeil(mip_h, 4U) *
                           static_cast<size_t>(mip_d) * layers * static_cast<size_t>(block_bytes);
    }
    const u64 title_id = Settings::GetCurrentProgramID();
    const u32 copy_sig = copies.empty()
                             ? 0U
                             : static_cast<u32>((copies[0].image_subresource.base_level & 0xFFU) |
                                                ((copies[0].buffer_offset & 0xFFFFFFU) << 8));
    const u64 disk_key = (total_out_bytes > 0 && total_out_bytes <= output.size())
                             ? DiskTranscodeCache::Instance().ComputeKey(
                                   title_id, static_cast<u32>(info.format) ^ copy_sig,
                                   info.size.width, info.size.height,
                                   static_cast<u32>(info.resources.layers) ^
                                       (static_cast<u32>(copies.size()) << 16),
                                   input)
                             : 0ULL;
    const bool disk_hit =
        disk_key != 0ULL &&
        DiskTranscodeCache::Instance().TryLoad(title_id, disk_key,
                                               output.subspan(0, total_out_bytes));
    size_t output_offset = 0;

    for (BufferImageCopy& copy : copies) {
        const u32 level = static_cast<u32>(copy.image_subresource.base_level);
        const Extent3D mip_size{
            .width = (std::max<u32>)(info.size.width >> level, 1U),
            .height = (std::max<u32>)(info.size.height >> level, 1U),
            .depth = (std::max<u32>)(info.size.depth >> level, 1U),
        };
        const size_t blocks_x = Common::DivCeil(mip_size.width, 4U);
        const size_t blocks_y = Common::DivCeil(mip_size.height, 4U);
        const size_t layers = static_cast<size_t>((std::max)(copy.image_subresource.num_layers, 1));
        const size_t out_bytes = blocks_x * blocks_y * static_cast<size_t>(mip_size.depth) *
                                 layers * static_cast<size_t>(block_bytes);

        const size_t in_off = copy.buffer_offset;
        copy.buffer_offset = output_offset;
        copy.buffer_size = out_bytes;

        if (!disk_hit) {
            if (in_off < input.size() && output_offset <= output.size() &&
                out_bytes <= output.size() - output_offset) {
                TranscodeBcnToEtc2(input.subspan(in_off), output.subspan(output_offset, out_bytes),
                                   copy, info.format);
            } else if (output_offset < output.size()) {
                const size_t zero_len = (std::min)(out_bytes, output.size() - output_offset);
                std::memset(output.data() + output_offset, 0, zero_len);
            }
        }

        output_offset += out_bytes;
        copy.buffer_row_length = Common::AlignUp(mip_size.width, 4U);
        copy.buffer_image_height = Common::AlignUp(mip_size.height, 4U);
    }
    if (!disk_hit && disk_key != 0ULL && output_offset > 0 && output_offset <= output.size()) {
        DiskTranscodeCache::Instance().StoreAsync(title_id, disk_key,
                                                  output.subspan(0, output_offset));
    }
}

} // namespace VideoCommon
