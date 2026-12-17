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
    using RTFormat = Tegra::RenderTargetFormat;
    switch (tic.format) {
    case Tegra::Texture::TextureFormat::A2B10G10R10:
        return RTFormat::A2B10G10R10_UNORM;
    case Tegra::Texture::TextureFormat::A8B8G8R8:
        return (tic.r_type == Tegra::Texture::ComponentType::UNORM && tic.srgb_conversion)
                   ? RTFormat::A8B8G8R8_SRGB
                   : RTFormat::A8B8G8R8_UNORM;
    case Tegra::Texture::TextureFormat::X8B8G8R8:
        return RTFormat::A8B8G8R8_UNORM;
    case Tegra::Texture::TextureFormat::B10G11R11:
        return RTFormat::B10G11R11_FLOAT;
    case Tegra::Texture::TextureFormat::R16G16B16A16:
        return RTFormat::R16G16B16A16_FLOAT;
    default:
        return std::nullopt;
    }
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

[[nodiscard]] inline std::optional<Tegra::Texture::TICEntry> ReadTicFromCbuf(
    Tegra::MemoryManager& memory_manager, GPUVAddr cbuf_address, u32 cbuf_size, GPUVAddr tic_base,
    u32 tic_limit, u32 offset) {
    if (cbuf_address == 0 || offset + sizeof(u32) > cbuf_size ||
        !memory_manager.IsFullyMappedRange(cbuf_address + offset, sizeof(u32))) {
        return std::nullopt;
    }
    const u32 raw = memory_manager.Read<u32>(cbuf_address + offset);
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

[[nodiscard]] inline bool DetectSrgbDecodePass(Tegra::MemoryManager& memory_manager,
                                               GPUVAddr program) {
    if (program == 0) {
        return false;
    }
    bool threshold = false;
    bool exponent = false;
    std::array<u32, 0x400> block{};
    for (u64 offset = 0; offset < 0x20000 && !(threshold && exponent); offset += sizeof(block)) {
        if (!memory_manager.IsFullyMappedRange(program + offset, sizeof(block))) {
            break;
        }
        memory_manager.ReadBlock(program + offset, block.data(), sizeof(block));
        for (size_t word = 0; word < block.size(); word += 4) {
            const u32 opcode = block[word] & 0xfffU;
            threshold |= opcode == 0x434U && block[word + 1] == 0x292d292dU;
            exponent |= opcode == 0x832U && block[word + 1] == 0x40cc40ccU;
        }
    }
    return threshold && exponent;
}

[[nodiscard]] inline bool DiscoverPair(
    Tegra::MemoryManager& memory_manager, GPUVAddr cbuf_address, u32 cbuf_size, GPUVAddr tic_base,
    u32 tic_limit, bool require_same_format, std::optional<Tegra::Texture::TICEntry>& out_in,
    std::optional<Tegra::Texture::TICEntry>& out_out, bool& out_temporal_slot) {
    out_in.reset();
    out_out.reset();
    out_temporal_slot = false;

    const auto read_img = [&](u32 offset) {
        return ReadTicFromCbuf(memory_manager, cbuf_address, cbuf_size, tic_base, tic_limit, offset);
    };
    const auto is_valid_pair = [&](const std::optional<Tegra::Texture::TICEntry>& in,
                                   const std::optional<Tegra::Texture::TICEntry>& out) {
        if (!in || !out || in->Address() == out->Address()) {
            return false;
        }
        if (require_same_format && in->format != out->format) {
            return false;
        }
        return Tegra::Engines::IsNativeUpscaleFormat(in->format) &&
               Tegra::Engines::IsNativeUpscaleFormat(out->format) && IsPlain2DBlockLinear(*in) &&
               IsPlain2DBlockLinear(*out) && HasCompatibleAspectAndScale(*in, *out);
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
            return true;
        }
    }

    const u32 scan_limit = (std::min)(cbuf_size, 0x120U);
    u64 best_out_area = 0;
    u64 best_in_area = 0;
    for (u32 src_off = 0x80U; src_off + sizeof(u32) <= scan_limit; src_off += sizeof(u32)) {
        const auto cand_in = read_img(src_off);
        if (!cand_in || !IsPlain2DBlockLinear(*cand_in) ||
            !Tegra::Engines::IsNativeUpscaleFormat(cand_in->format)) {
            continue;
        }
        for (u32 dst_off = 0x80U; dst_off + sizeof(u32) <= scan_limit; dst_off += sizeof(u32)) {
            if (dst_off == src_off) {
                continue;
            }
            const auto cand_out = read_img(dst_off);
            if (!is_valid_pair(cand_in, cand_out)) {
                continue;
            }
            const u64 out_area = u64{cand_out->Width()} * cand_out->Height();
            const u64 in_area = u64{cand_in->Width()} * cand_in->Height();
            if (out_area > best_out_area || (out_area == best_out_area && in_area > best_in_area)) {
                best_out_area = out_area;
                best_in_area = in_area;
                out_in = cand_in;
                out_out = cand_out;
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
