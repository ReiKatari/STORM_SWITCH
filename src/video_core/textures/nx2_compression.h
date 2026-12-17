// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <mutex>
#include <optional>
#include <span>
#include <ankerl/unordered_dense.h>

#include "common/common_types.h"
#include "video_core/pte_kind.h"
#include "video_core/surface.h"

namespace Tegra::Texture::Nx2Compression {

enum class CompressionKind : u8 {
    None = 0,
    ColorLossless = 1,
    DepthLossless = 2,
    StencilLossless = 3,
    DepthStencilLossless = 4,
};

[[nodiscard]] constexpr CompressionKind ClassifyPteKind(Tegra::PTEKind kind) noexcept {
    const u8 raw = static_cast<u8>(kind);
    if (raw >= 0x02 && raw <= 0x10) {
        return CompressionKind::DepthLossless;
    }
    if ((raw >= 0x12 && raw <= 0x25) || (raw >= 0x2e && raw <= 0x45)) {
        return CompressionKind::DepthStencilLossless;
    }
    if (raw == 0x2b) {
        return CompressionKind::StencilLossless;
    }
    if ((raw >= 0x47 && raw <= 0x5a) || (raw >= 0x63 && raw <= 0x7a)) {
        return CompressionKind::DepthStencilLossless;
    }
    if (raw >= 0x7c && raw <= 0x8a) {
        return CompressionKind::DepthLossless;
    }
    if ((raw >= 0x8f && raw <= 0xa6) || (raw >= 0xab && raw <= 0xc2) ||
        (raw >= 0xc4 && raw <= 0xc8) || (raw >= 0xce && raw <= 0xd7)) {
        return CompressionKind::DepthStencilLossless;
    }
    if (raw == 0xcc || raw == 0xcd || (raw >= 0xd8 && raw <= 0xfb)) {
        return CompressionKind::ColorLossless;
    }
    return CompressionKind::None;
}

[[nodiscard]] constexpr bool IsCompressedKind(Tegra::PTEKind kind) noexcept {
    return ClassifyPteKind(kind) != CompressionKind::None;
}

[[nodiscard]] constexpr bool IsColorCompressedKind(Tegra::PTEKind kind) noexcept {
    return ClassifyPteKind(kind) == CompressionKind::ColorLossless;
}

[[nodiscard]] constexpr bool IsDepthStencilCompressedKind(Tegra::PTEKind kind) noexcept {
    const CompressionKind cls = ClassifyPteKind(kind);
    return cls == CompressionKind::DepthLossless || cls == CompressionKind::StencilLossless ||
           cls == CompressionKind::DepthStencilLossless;
}

struct ZbcClearTag {
    CompressionKind kind{CompressionKind::None};
    Tegra::PTEKind pte_kind{Tegra::PTEKind::INVALID};
    bool reg_compression_enabled{false};
    bool has_color_clear{false};
    bool has_depth_clear{false};
    bool has_stencil_clear{false};
    bool guest_decompressed{false};
    std::array<f32, 4> clear_color{};
    f32 clear_depth{1.0f};
    u32 clear_stencil{0};
    u64 clear_tick{0};
};

class Nx2CompressionTracker {
public:
    static constexpr size_t MAX_TRACKED_SURFACES = 4096;

    CompressionKind TrackRenderTarget(GPUVAddr gpu_addr, Tegra::PTEKind kind, bool reg_enabled,
                                      bool is_depth) {
        if (gpu_addr == 0) {
            return CompressionKind::None;
        }
        CompressionKind cls = ClassifyPteKind(kind);
        if (cls == CompressionKind::None && reg_enabled) {
            cls = is_depth ? CompressionKind::DepthStencilLossless : CompressionKind::ColorLossless;
        }
        if (cls == CompressionKind::None) {
            return CompressionKind::None;
        }
        std::scoped_lock lk{mutex};
        if (surfaces.size() >= MAX_TRACKED_SURFACES && !surfaces.contains(gpu_addr)) {
            EvictOldestLocked();
        }
        ZbcClearTag& tag = surfaces[gpu_addr];
        tag.kind = cls;
        tag.pte_kind = kind;
        tag.reg_compression_enabled = tag.reg_compression_enabled || reg_enabled;
        tag.guest_decompressed = false;
        return cls;
    }

    void RecordColorClear(GPUVAddr gpu_addr, const std::array<f32, 4>& color, u64 tick) {
        if (gpu_addr == 0) {
            return;
        }
        std::scoped_lock lk{mutex};
        auto it = surfaces.find(gpu_addr);
        if (it == surfaces.end()) {
            return;
        }
        it->second.has_color_clear = true;
        it->second.guest_decompressed = false;
        it->second.clear_color = color;
        it->second.clear_tick = tick;
    }

    void RecordDepthStencilClear(GPUVAddr gpu_addr, bool has_depth, f32 depth, bool has_stencil,
                                 u32 stencil, u64 tick) {
        if (gpu_addr == 0 || (!has_depth && !has_stencil)) {
            return;
        }
        std::scoped_lock lk{mutex};
        auto it = surfaces.find(gpu_addr);
        if (it == surfaces.end()) {
            return;
        }
        if (has_depth) {
            it->second.has_depth_clear = true;
            it->second.clear_depth = depth;
        }
        if (has_stencil) {
            it->second.has_stencil_clear = true;
            it->second.clear_stencil = stencil;
        }
        it->second.guest_decompressed = false;
        it->second.clear_tick = tick;
    }

    void MarkGuestDecompressed(GPUVAddr gpu_addr) {
        if (gpu_addr == 0) {
            return;
        }
        std::scoped_lock lk{mutex};
        if (auto it = surfaces.find(gpu_addr); it != surfaces.end()) {
            it->second.guest_decompressed = true;
        }
    }

    [[nodiscard]] bool IsCompressedSurface(GPUVAddr gpu_addr) const {
        if (gpu_addr == 0) {
            return false;
        }
        std::scoped_lock lk{mutex};
        return surfaces.contains(gpu_addr);
    }

    [[nodiscard]] std::optional<ZbcClearTag> Find(GPUVAddr gpu_addr) const {
        if (gpu_addr == 0) {
            return std::nullopt;
        }
        std::scoped_lock lk{mutex};
        if (const auto it = surfaces.find(gpu_addr); it != surfaces.end()) {
            return it->second;
        }
        return std::nullopt;
    }

    void Erase(GPUVAddr gpu_addr) {
        if (gpu_addr == 0) {
            return;
        }
        std::scoped_lock lk{mutex};
        surfaces.erase(gpu_addr);
    }

    void Clear() {
        std::scoped_lock lk{mutex};
        surfaces.clear();
    }

    [[nodiscard]] static bool FillZbcColor(const ZbcClearTag& tag,
                                           VideoCore::Surface::PixelFormat format,
                                           std::span<u8> linear_dst) noexcept {
        using VideoCore::Surface::PixelFormat;
        if (!tag.has_color_clear || linear_dst.empty()) {
            return false;
        }
        const auto to_unorm8 = [](f32 v) noexcept -> u8 {
            const f32 c = std::clamp(v, 0.0f, 1.0f);
            return static_cast<u8>(std::lround(c * 255.0f));
        };
        if (format == PixelFormat::A8B8G8R8_UNORM || format == PixelFormat::A8B8G8R8_SRGB ||
            format == PixelFormat::B8G8R8A8_UNORM || format == PixelFormat::B8G8R8A8_SRGB) {
            if ((linear_dst.size() % 4) != 0) {
                return false;
            }
            const bool bgra =
                format == PixelFormat::B8G8R8A8_UNORM || format == PixelFormat::B8G8R8A8_SRGB;
            const u8 r = to_unorm8(tag.clear_color[0]);
            const u8 g = to_unorm8(tag.clear_color[1]);
            const u8 b = to_unorm8(tag.clear_color[2]);
            const u8 a = to_unorm8(tag.clear_color[3]);
            const u32 packed = bgra ? (u32{b} | (u32{g} << 8) | (u32{r} << 16) | (u32{a} << 24))
                                    : (u32{r} | (u32{g} << 8) | (u32{b} << 16) | (u32{a} << 24));
            for (size_t off = 0; off < linear_dst.size(); off += 4) {
                std::memcpy(linear_dst.data() + off, &packed, sizeof(packed));
            }
            return true;
        }
        if (format == PixelFormat::R32_FLOAT && (linear_dst.size() % 4) == 0) {
            for (size_t off = 0; off < linear_dst.size(); off += 4) {
                std::memcpy(linear_dst.data() + off, &tag.clear_color[0], sizeof(f32));
            }
            return true;
        }
        return false;
    }

private:
    void EvictOldestLocked() {
        if (surfaces.empty()) {
            return;
        }
        auto oldest = surfaces.begin();
        for (auto it = surfaces.begin(); it != surfaces.end(); ++it) {
            if (it->second.clear_tick < oldest->second.clear_tick) {
                oldest = it;
            }
        }
        surfaces.erase(oldest);
    }

    mutable std::mutex mutex;
    ankerl::unordered_dense::map<GPUVAddr, ZbcClearTag> surfaces;
};

[[nodiscard]] inline Nx2CompressionTracker& GlobalTracker() noexcept {
    static Nx2CompressionTracker tracker;
    return tracker;
}

} // namespace Tegra::Texture::Nx2Compression
