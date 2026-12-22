// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "common/common_types.h"
#include "common/compat_registry.h"
#include "common/settings.h"
#include "shader_recompiler/runtime_info.h"
#include "video_core/engines/fermi_2d.h"
#include "video_core/engines/native_upscale.h"
#include "video_core/memory_manager.h"
#include "video_core/rasterizer_interface.h"
#include "video_core/textures/texture.h"

namespace VideoCore::Nx2Upscaler {

enum class Mode : u8 {
    Auto,
    Temporal,
    Spatial,
    Disabled,
};

struct UpscaleDescriptor {
    Tegra::Texture::TICEntry color_in{};
    Tegra::Texture::TICEntry color_out{};
    std::optional<Tegra::Texture::TICEntry> depth;
    std::optional<Tegra::Texture::TICEntry> motion_vectors;
    std::array<f32, 2> jitter{0.0f, 0.0f};
    std::array<f32, 2> motion_scale{1.0f, 1.0f};
    bool has_jitter{false};
    bool reset_history{false};
    bool decodes_srgb{false};
    std::optional<Tegra::Engines::NativeUpscaleRegions> regions;
};

struct DispatchResult {
    bool succeeded{false};
    bool used_temporal{false};
};

[[nodiscard]] inline Mode ResolveMode(const Shader::ShaderCompatFlags& compat_flags) noexcept {
    if (const char* dlss_opt = Settings::GetDebugOverride("EDEN_NX2_DLSS_REPLACEMENT")) {
        const std::string_view opt{dlss_opt};
        if (opt == "0" || opt == "off") {
            return Mode::Disabled;
        }
        if (opt == "spatial" || opt == "performance") {
            return Mode::Spatial;
        }
        if (opt == "temporal" || opt == "fsr" || opt == "dlss" || opt == "quality" ||
            opt == "balanced") {
            return Mode::Temporal;
        }
    }
    if (const char* temporal_opt = Settings::GetDebugOverride("EDEN_NX2_TEMPORAL_UPSCALE")) {
        if (std::string_view{temporal_opt} == "0") {
            return Mode::Spatial;
        }
    }
    if (compat_flags.reject_native_tensor_ops) {
        return Mode::Auto;
    }
    return Mode::Auto;
}

[[nodiscard]] inline std::optional<Tegra::RenderTargetFormat> BlitFormatForTic(
    const Tegra::Texture::TICEntry& tic) noexcept {
    using ComponentType = Tegra::Texture::ComponentType;
    using RTFormat = Tegra::RenderTargetFormat;
    const bool rgb_unorm = tic.r_type == ComponentType::UNORM &&
                           tic.g_type == ComponentType::UNORM &&
                           tic.b_type == ComponentType::UNORM;
    const bool rgb_float = tic.r_type == ComponentType::FLOAT &&
                           tic.g_type == ComponentType::FLOAT &&
                           tic.b_type == ComponentType::FLOAT;
    switch (tic.format) {
    case Tegra::Texture::TextureFormat::A2B10G10R10:
        return rgb_unorm ? std::optional{RTFormat::A2B10G10R10_UNORM} : std::nullopt;
    case Tegra::Texture::TextureFormat::A8B8G8R8:
        if (!rgb_unorm) {
            return std::nullopt;
        }
        return tic.srgb_conversion ? RTFormat::A8B8G8R8_SRGB : RTFormat::A8B8G8R8_UNORM;
    case Tegra::Texture::TextureFormat::X8B8G8R8:
        return rgb_unorm ? std::optional{RTFormat::A8B8G8R8_UNORM} : std::nullopt;
    case Tegra::Texture::TextureFormat::B10G11R11:
        return rgb_float ? std::optional{RTFormat::B10G11R11_FLOAT} : std::nullopt;
    case Tegra::Texture::TextureFormat::R16G16B16A16:
        return rgb_float ? std::optional{RTFormat::R16G16B16A16_FLOAT} : std::nullopt;
    default:
        return std::nullopt;
    }
}

[[nodiscard]] inline bool HasColorRgbSwizzle(const Tegra::Texture::TICEntry& tic) noexcept {
    using Tegra::Texture::SwizzleSource;
    const auto is_channel = [](SwizzleSource s) noexcept {
        return s == SwizzleSource::R || s == SwizzleSource::G || s == SwizzleSource::B ||
               s == SwizzleSource::A;
    };
    const SwizzleSource x = tic.x_source;
    const SwizzleSource y = tic.y_source;
    const SwizzleSource z = tic.z_source;
    if (!is_channel(x) || !is_channel(y) || !is_channel(z)) {
        return false;
    }
    return !(x == y && y == z);
}

[[nodiscard]] inline std::optional<Tegra::Engines::Fermi2D::Surface> ToFermiSurface(
    const Tegra::Texture::TICEntry& tic,
    std::optional<Tegra::RenderTargetFormat> format_override = std::nullopt) noexcept {
    const auto fmt = format_override ? format_override : BlitFormatForTic(tic);
    if (!fmt || tic.Address() == 0 || (!tic.IsBlockLinear() && !tic.IsPitchLinear())) {
        return std::nullopt;
    }
    Tegra::Engines::Fermi2D::Surface result{};
    result.format = *fmt;
    if (tic.IsPitchLinear()) {
        result.linear = Tegra::Engines::Fermi2D::MemoryLayout::Pitch;
        result.pitch = tic.Pitch();
    } else {
        result.linear = Tegra::Engines::Fermi2D::MemoryLayout::BlockLinear;
        result.block_width.Assign(tic.block_width);
        result.block_height.Assign(tic.block_height);
        result.block_depth.Assign(tic.block_depth);
    }
    result.depth = 1;
    result.layer = (tic.texture_type == Tegra::Texture::TextureType::Texture2DArray &&
                    tic.BaseLayer() < tic.Depth())
                       ? tic.BaseLayer()
                       : 0U;
    result.width = tic.Width();
    result.height = tic.Height();
    result.addr_upper = static_cast<u32>(tic.Address() >> 32);
    result.addr_lower = static_cast<u32>(tic.Address());
    return result;
}

[[nodiscard]] inline bool IsPlain2DBlockLinear(const Tegra::Texture::TICEntry& tic) noexcept {
    using namespace Tegra::Texture;
    const bool valid_type = tic.texture_type == TextureType::Texture2D ||
                            tic.texture_type == TextureType::Texture2DNoMipmap ||
                            (tic.texture_type == TextureType::Texture2DArray && tic.Depth() == 1);
    return valid_type && (tic.IsBlockLinear() || tic.IsPitchLinear()) && tic.Depth() == 1 &&
           tic.Address() != 0;
}

[[nodiscard]] inline bool HasCompatibleAspectAndScale(const Tegra::Texture::TICEntry& in,
                                                      const Tegra::Texture::TICEntry& out,
                                                      u32 min_width = 320,
                                                      u32 min_height = 180) noexcept {
    if (in.Width() < min_width || in.Height() < min_height || out.Width() < in.Width() ||
        out.Height() < in.Height()) {
        return false;
    }
    const double lhs = static_cast<double>(in.Width()) * static_cast<double>(out.Height());
    const double rhs = static_cast<double>(out.Width()) * static_cast<double>(in.Height());
    return std::abs(lhs - rhs) <= 0.05 * rhs;
}

[[nodiscard]] inline std::optional<Tegra::Texture::TICEntry> ReadTicFromRaw(
    Tegra::MemoryManager& memory_manager, GPUVAddr tic_base, u32 tic_limit, u32 raw) {
    if (raw == 0) {
        return std::nullopt;
    }
    const u32 raw_index = raw & 0xfffffU;
    const auto read_entry = [&](u32 idx) -> std::optional<Tegra::Texture::TICEntry> {
        const GPUVAddr tic_addr = tic_base + u64{idx} * sizeof(Tegra::Texture::TICEntry);
        if (idx > tic_limit ||
            !memory_manager.IsFullyMappedRange(tic_addr, sizeof(Tegra::Texture::TICEntry))) {
            return std::nullopt;
        }
        Tegra::Texture::TICEntry entry{};
        memory_manager.ReadBlockUnsafe(tic_addr, &entry, sizeof(entry));
        return entry;
    };

    const u32 tic_index = Tegra::Texture::TextureHeaderIndex(raw_index, tic_limit, true);
    auto entry = read_entry(tic_index);
    if ((!entry || entry->Address() == 0) && raw_index >= 32U) {
        const u32 stride_index = raw_index / 32U;
        if (stride_index != tic_index) {
            if (auto stride_entry = read_entry(stride_index);
                stride_entry && stride_entry->Address() != 0) {
                return stride_entry;
            }
        }
    }
    return entry;
}

[[nodiscard]] inline std::optional<Tegra::Texture::TICEntry> ReadTicFromCbuf(
    Tegra::MemoryManager& memory_manager, GPUVAddr cbuf_address, u32 cbuf_size, GPUVAddr tic_base,
    u32 tic_limit, u32 offset) {
    if (cbuf_address == 0 || offset + sizeof(u32) > cbuf_size ||
        !memory_manager.IsFullyMappedRange(cbuf_address + offset, sizeof(u32))) {
        return std::nullopt;
    }
    const u32 raw = memory_manager.Read<u32>(cbuf_address + offset);
    return ReadTicFromRaw(memory_manager, tic_base, tic_limit, raw);
}

[[nodiscard]] inline bool DetectSrgbDecodePass(Tegra::MemoryManager& memory_manager,
                                               GPUVAddr program) {
    if (program == 0) {
        return false;
    }
    bool threshold_fp16 = false;
    bool exponent_fp16 = false;
    std::array<u32, 0x400> block{};
    for (u64 offset = 0; offset < 0x20000 && !(threshold_fp16 && exponent_fp16);
         offset += sizeof(block)) {
        if (!memory_manager.IsFullyMappedRange(program + offset, sizeof(block))) {
            break;
        }
        memory_manager.ReadBlock(program + offset, block.data(), sizeof(block));
        for (size_t word = 0; word < block.size(); word += 4) {
            const u32 opcode = block[word] & 0xfffU;
            threshold_fp16 |= opcode == 0x434U && block[word + 1] == 0x292d292dU;
            exponent_fp16 |= opcode == 0x832U && block[word + 1] == 0x40cc40ccU;
        }
    }
    return threshold_fp16 && exponent_fp16;
}

[[nodiscard]] inline bool DiscoverPair(
    Tegra::MemoryManager& memory_manager, GPUVAddr cbuf_address, u32 cbuf_size, GPUVAddr tic_base,
    u32 tic_limit, bool require_same_format, std::optional<Tegra::Texture::TICEntry>& out_in,
    std::optional<Tegra::Texture::TICEntry>& out_out, bool& out_temporal_slot,
    bool* out_used_known_slot = nullptr, bool allow_blind_scan = true) {
    out_in.reset();
    out_out.reset();
    out_temporal_slot = false;
    if (out_used_known_slot) {
        *out_used_known_slot = false;
    }

    const auto read_img = [&](u32 offset) {
        return ReadTicFromCbuf(memory_manager, cbuf_address, cbuf_size, tic_base, tic_limit, offset);
    };
    const auto is_valid_pair = [&](const std::optional<Tegra::Texture::TICEntry>& in,
                                   const std::optional<Tegra::Texture::TICEntry>& out) {
        if (!in || !out || in->Address() == out->Address()) {
            return false;
        }
        if (require_same_format && (in->format != out->format || in->r_type != out->r_type)) {
            return false;
        }
        return BlitFormatForTic(*in).has_value() && BlitFormatForTic(*out).has_value() &&
               HasColorRgbSwizzle(*in) && IsPlain2DBlockLinear(*in) && IsPlain2DBlockLinear(*out) &&
               HasCompatibleAspectAndScale(*in, *out);
    };

    static constexpr std::array<std::pair<u32, u32>, 3> kKnownSlots{{
        {0x60U, 0x70U},
        {0x90U, 0xa0U},
        {0x328U, 0x348U},
    }};
    for (size_t i = 0; i < kKnownSlots.size(); ++i) {
        const auto cand_in = read_img(kKnownSlots[i].first);
        const auto cand_out = read_img(kKnownSlots[i].second);
        if (is_valid_pair(cand_in, cand_out)) {
            out_in = cand_in;
            out_out = cand_out;
            out_temporal_slot = (i == 2);
            if (out_used_known_slot) {
                *out_used_known_slot = true;
            }
            return true;
        }
    }

    if (!allow_blind_scan) {
        return false;
    }

    // Pre-collect unique valid 2D color TICs across cbuf0 [0x80, min(cbuf_size, 0x120)) once
    // so blind fallback cannot alias unrelated hidden-layer pointers outside known slots.
    const u32 scan_start = 0x80U;
    const u32 scan_end = (std::min<u32>)(cbuf_size, 0x120U) & ~3U;
    if (cbuf_address == 0 || scan_end <= scan_start) {
        return false;
    }
    const u32 scan_limit = scan_end - scan_start;
    std::vector<u32> cbuf_words(scan_limit / sizeof(u32), 0U);
    if (memory_manager.IsFullyMappedRange(cbuf_address + scan_start, scan_limit)) {
        memory_manager.ReadBlockUnsafe(cbuf_address + scan_start, cbuf_words.data(), scan_limit);
    } else {
        for (u32 off = 0; off + sizeof(u32) <= scan_limit; off += sizeof(u32)) {
            if (memory_manager.IsFullyMappedRange(cbuf_address + scan_start + off, sizeof(u32))) {
                cbuf_words[off / sizeof(u32)] =
                    memory_manager.Read<u32>(cbuf_address + scan_start + off);
            }
        }
    }

    struct Candidate {
        u32 offset;
        Tegra::Texture::TICEntry tic;
        bool has_rgb_swizzle;
    };
    std::vector<Candidate> candidates;
    candidates.reserve(16);
    std::vector<u32> seen_raws;
    seen_raws.reserve(32);
    for (size_t i = 0; i < cbuf_words.size(); ++i) {
        const u32 raw = cbuf_words[i];
        // Skip zero entries and constants whose low 20-bit TIC id is zero (e.g. floats like 1.0f)
        // during the heuristic scan so unrelated constants do not alias TIC slot 0.
        if (raw == 0 || (raw & 0xfffffU) == 0) {
            continue;
        }
        if (std::find(seen_raws.begin(), seen_raws.end(), raw) != seen_raws.end()) {
            continue;
        }
        seen_raws.push_back(raw);
        const auto tic = ReadTicFromRaw(memory_manager, tic_base, tic_limit, raw);
        if (!tic || !IsPlain2DBlockLinear(*tic) || !BlitFormatForTic(*tic) ||
            tic->Width() < 320U || tic->Height() < 180U) {
            continue;
        }
        candidates.push_back(
            {static_cast<u32>(scan_start + i * sizeof(u32)), *tic, HasColorRgbSwizzle(*tic)});
    }

    bool best_valid = false;
    bool best_strict_upscale = false;
    bool best_same_fmt_type = false;
    bool best_both_rgb_swizzle = false;
    u64 best_out_area = 0;
    u64 best_in_area = 0;
    for (size_t src_i = 0; src_i < candidates.size(); ++src_i) {
        const auto& cand_in = candidates[src_i];
        if (!cand_in.has_rgb_swizzle) {
            continue;
        }
        for (size_t dst_i = 0; dst_i < candidates.size(); ++dst_i) {
            if (dst_i == src_i) {
                continue;
            }
            const auto& cand_out = candidates[dst_i];
            if (cand_in.tic.Address() == cand_out.tic.Address()) {
                continue;
            }
            if (require_same_format && (cand_in.tic.format != cand_out.tic.format ||
                                        cand_in.tic.r_type != cand_out.tic.r_type)) {
                continue;
            }
            if (!HasCompatibleAspectAndScale(cand_in.tic, cand_out.tic)) {
                continue;
            }
            const u64 out_area = u64{cand_out.tic.Width()} * cand_out.tic.Height();
            const u64 in_area = u64{cand_in.tic.Width()} * cand_in.tic.Height();
            if (out_area <= in_area) {
                continue;
            }
            const bool strict_upscale = true;
            const bool same_fmt_type = cand_in.tic.format == cand_out.tic.format &&
                                       cand_in.tic.r_type == cand_out.tic.r_type;
            const bool both_rgb_swizzle = cand_in.has_rgb_swizzle && cand_out.has_rgb_swizzle;
            const bool better =
                !best_valid ||
                (strict_upscale != best_strict_upscale
                     ? strict_upscale
                     : (same_fmt_type != best_same_fmt_type
                            ? same_fmt_type
                            : (both_rgb_swizzle != best_both_rgb_swizzle
                                   ? both_rgb_swizzle
                                   : (out_area != best_out_area ? out_area > best_out_area
                                                                : in_area > best_in_area))));
            if (better) {
                best_valid = true;
                best_strict_upscale = strict_upscale;
                best_same_fmt_type = same_fmt_type;
                best_both_rgb_swizzle = both_rgb_swizzle;
                best_out_area = out_area;
                best_in_area = in_area;
                out_in = cand_in.tic;
                out_out = cand_out.tic;
            }
        }
    }
    return out_in.has_value() && out_out.has_value();
}

[[nodiscard]] inline DispatchResult DispatchUpscale(VideoCore::RasterizerInterface& rasterizer,
                                                    const UpscaleDescriptor& desc, Mode mode,
                                                    bool use_history = true) {
    if (mode == Mode::Disabled) {
        return {};
    }
    const auto source = ToFermiSurface(desc.color_in);
    const auto dest = ToFermiSurface(desc.color_out);
    if (!source || !dest) {
        return {};
    }

    if (mode != Mode::Spatial) {
        if (desc.motion_vectors) {
            if (const auto motion = ToFermiSurface(*desc.motion_vectors,
                                                   Tegra::RenderTargetFormat::R16G16_FLOAT)) {
                if (rasterizer.AccelerateTemporalUpscale(*source, *dest, *motion, desc.jitter,
                                                         desc.motion_scale,
                                                         use_history && !desc.reset_history)) {
                    return {true, true};
                }
            }
        } else if (desc.has_jitter && !use_history) {
            if (rasterizer.AccelerateTemporalUpscale(*source, *dest, *source, desc.jitter,
                                                     {0.0f, 0.0f}, false)) {
                return {true, true};
            }
        }
    }

    const Tegra::Engines::Fermi2D::Config config{
        .operation = desc.decodes_srgb ? Tegra::Engines::Fermi2D::Operation::SrcCopySrgbToLinear
                                       : Tegra::Engines::Fermi2D::Operation::SrcCopy,
        .filter = Tegra::Engines::Fermi2D::Filter::Bilinear,
        .must_accelerate = true,
        .dst_x0 = static_cast<s32>(desc.regions ? desc.regions->destination[0] : 0U),
        .dst_y0 = static_cast<s32>(desc.regions ? desc.regions->destination[1] : 0U),
        .dst_x1 = static_cast<s32>(desc.regions ? desc.regions->destination[2] : desc.color_out.Width()),
        .dst_y1 = static_cast<s32>(desc.regions ? desc.regions->destination[3] : desc.color_out.Height()),
        .src_x0 = static_cast<s32>(desc.regions ? desc.regions->source[0] : 0U),
        .src_y0 = static_cast<s32>(desc.regions ? desc.regions->source[1] : 0U),
        .src_x1 = static_cast<s32>(desc.regions ? desc.regions->source[2] : desc.color_in.Width()),
        .src_y1 = static_cast<s32>(desc.regions ? desc.regions->source[3] : desc.color_in.Height()),
    };
    return {rasterizer.AccelerateSurfaceCopy(*source, *dest, config), false};
}

} // namespace VideoCore::Nx2Upscaler
