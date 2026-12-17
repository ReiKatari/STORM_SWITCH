// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <atomic>
#include <mutex>
#include <set>
#include "common/assert.h"
#include "common/logging.h"
#include "common/settings.h"
#include "video_core/engines/fermi_2d.h"
#include "video_core/engines/sw_blitter/blitter.h"
#include "video_core/memory_manager.h"
#include "video_core/rasterizer_interface.h"
#include "video_core/surface.h"
#include "video_core/textures/decoders.h"

using VideoCore::Surface::BytesPerBlock;
using VideoCore::Surface::PixelFormatFromRenderTargetFormat;

namespace Tegra::Engines {

using namespace Texture;

Fermi2D::Fermi2D(MemoryManager& memory_manager_) : memory_manager{memory_manager_} {
    sw_blitter = std::make_unique<Blitter::SoftwareBlitEngine>(memory_manager);
    // Nvidia's OpenGL driver seems to assume these values
    regs.src.depth = 1;
    regs.dst.depth = 1;

    execution_mask.reset();
    execution_mask[FERMI2D_REG_INDEX(pixels_from_memory.src_y0) + 1] = true;
}

Fermi2D::~Fermi2D() = default;

void Fermi2D::BindRasterizer(VideoCore::RasterizerInterface* rasterizer_) {
    rasterizer = rasterizer_;
}

void Fermi2D::CallMethod(Core::System& system, u32 method, u32 method_argument, bool is_last_call) {
    if (method >= Regs::NUM_REGS) {
        return;
    }
    regs.reg_array[method] = method_argument;

    if (method == FERMI2D_REG_INDEX(pixels_from_memory.src_y0) + 1) {
        Blit();
    }
}

void Fermi2D::CallMultiMethod(Core::System& system, u32 method, const u32* base_start, u32 amount, u32 methods_pending) {
    for (u32 i = 0; i < amount; ++i) {
        CallMethod(system, method, base_start[i], methods_pending - i <= 1);
    }
}

void Fermi2D::ConsumeSinkImpl(Core::System& system) {
    for (auto [method, value] : method_sink) {
        if (method < Regs::NUM_REGS) {
            regs.reg_array[method] = value;
        }
    }
    method_sink.clear();
}

void Fermi2D::Blit() {
    LOG_DEBUG(HW_GPU, "called. source address={:#x}, destination address={:#x}", regs.src.Address(), regs.dst.Address());

    if (regs.operation != Operation::SrcCopy) {
        static std::mutex op_mutex;
        static std::set<u32> logged_ops;
        bool should_log = false;
        {
            const std::scoped_lock lock{op_mutex};
            should_log = logged_ops.size() < 32 &&
                         logged_ops.emplace(static_cast<u32>(regs.operation)).second;
        }
        if (should_log) {
            LOG_WARNING(HW_GPU, "Fermi2D Blit: Operation is not copy ({:#x})",
                        static_cast<u32>(regs.operation));
        }
    }
    if (regs.src.layer != 0) {
        LOG_DEBUG(HW_GPU, "Fermi2D Blit: Source layer ({})", regs.src.layer);
    }
    if (regs.dst.layer != 0) {
        LOG_DEBUG(HW_GPU, "Fermi2D Blit: Destination layer ({})", regs.dst.layer);
    }
    if (regs.src.depth != 1 && regs.src.depth != 0) {
        static std::atomic<bool> warned_depth{false};
        if (!warned_depth.exchange(true, std::memory_order_relaxed)) {
            LOG_DEBUG(HW_GPU, "Fermi2D Blit: Source depth (depth={})", regs.src.depth);
        }
    }
    if (regs.clip_enable != 0) {
        static std::atomic<bool> warned_clip{false};
        if (!warned_clip.exchange(true, std::memory_order_relaxed)) {
            LOG_WARNING(HW_GPU, "Fermi2D Blit: Clipped blit enabled");
        }
    }

    const auto& args = regs.pixels_from_memory;
    constexpr s64 null_derivative = 1ULL << 32;
    Surface src = regs.src;
    const auto src_pixel_format = VideoCore::Surface::TryPixelFormatFromRenderTargetFormat(src.format);
    const auto dst_pixel_format = VideoCore::Surface::TryPixelFormatFromRenderTargetFormat(regs.dst.format);
    const bool skip_undecodable = src.format == Tegra::RenderTargetFormat::NONE ||
                                  regs.dst.format == Tegra::RenderTargetFormat::NONE ||
                                  (Settings::IsCurrentProgramSwitch2() && (!src_pixel_format || !dst_pixel_format));
    if ((!src_pixel_format || !dst_pixel_format) && skip_undecodable) {
        static std::mutex mutex;
        static std::set<u64> logged;
        const u32 src_raw = static_cast<u32>(src.format);
        const u32 dst_raw = static_cast<u32>(regs.dst.format);
        const u64 pair_key = (static_cast<u64>(src_raw) << 32) | dst_raw;
        bool should_log = false;
        {
            const std::scoped_lock lock{mutex};
            should_log = logged.size() < 64 && logged.emplace(pair_key).second;
        }
        if (should_log) {
            const char* which = (!src_pixel_format && !dst_pixel_format)
                                    ? "source/destination"
                                    : (!src_pixel_format ? "source" : "destination");
            if (src.format == Tegra::RenderTargetFormat::NONE ||
                regs.dst.format == Tegra::RenderTargetFormat::NONE) {
                LOG_WARNING(HW_GPU,
                            "Fermi2D: unconfigured {} format (src={:#x}, dst={:#x}), skipping blit",
                            which, src_raw, dst_raw);
            } else {
                LOG_ERROR(HW_GPU,
                          "Fermi2D: undecodable {} format (src={:#x}, dst={:#x}), skipping blit",
                          which, src_raw, dst_raw);
            }
        }
        return;
    }
    const auto resolved_src_format =
        src_pixel_format ? *src_pixel_format : PixelFormatFromRenderTargetFormat(src.format);
    const auto bytes_per_pixel = BytesPerBlock(resolved_src_format);
    const bool requires_sw_unorm_conversion =
        src.format != regs.dst.format &&
        (src.format == Tegra::RenderTargetFormat::R32_UNORM ||
         regs.dst.format == Tegra::RenderTargetFormat::R32_UNORM);
    const bool delegate_to_gpu = !requires_sw_unorm_conversion && src.width > 512 &&
                                 src.height > 512 && bytes_per_pixel <= 8 &&
                                 src.format != regs.dst.format;

    auto srcX = args.src_x0;
    auto srcY = args.src_y0;
    if (args.sample_mode.origin == Origin::Corner) {
        srcX -= (args.du_dx >> 33) << 32;
        srcY -= (args.dv_dy >> 33) << 32;
    }

    Config config{
        .operation = regs.operation,
        .filter = args.sample_mode.filter,
        .must_accelerate =
            args.du_dx != null_derivative || args.dv_dy != null_derivative || delegate_to_gpu,
        .dst_x0 = args.dst_x0,
        .dst_y0 = args.dst_y0,
        .dst_x1 = args.dst_x0 + args.dst_width,
        .dst_y1 = args.dst_y0 + args.dst_height,
        .src_x0 = static_cast<s32>(srcX >> 32),
        .src_y0 = static_cast<s32>(srcY >> 32),
        .src_x1 = static_cast<s32>((srcX + args.du_dx * args.dst_width) >> 32),
        .src_y1 = static_cast<s32>((srcY + args.dv_dy * args.dst_height) >> 32),
    };

    const auto need_align_to_pitch =
        src.linear == Tegra::Engines::Fermi2D::MemoryLayout::Pitch &&
        bytes_per_pixel > 0 &&
        static_cast<s32>(src.width) == config.src_x1 &&
        config.src_x1 > static_cast<s32>(src.pitch / bytes_per_pixel) && config.src_x0 > 0;
    if (need_align_to_pitch) {
        auto address = src.Address() + config.src_x0 * bytes_per_pixel;
        src.addr_upper = static_cast<u32>(address >> 32);
        src.addr_lower = static_cast<u32>(address);
        if (config.src_x0 < static_cast<s32>(src.width)) {
            src.width -= config.src_x0;
        } else {
            src.width = 0;
        }
        if (config.src_x1 > config.src_x0) {
            config.src_x1 -= config.src_x0;
        } else {
            config.src_x1 = 0;
        }
        config.src_x0 = 0;
    }

    memory_manager.FlushCaching();
    if (requires_sw_unorm_conversion || !rasterizer->AccelerateSurfaceCopy(src, regs.dst, config)) {
        const auto src_bytes_per_pixel = bytes_per_pixel;
        const u32 effective_depth = std::max(src.depth, src.layer + 1);
        const size_t src_size = (src.linear == Fermi2D::MemoryLayout::BlockLinear)
            ? Texture::CalculateSize(true, src_bytes_per_pixel, src.width, src.height,
                                     effective_depth, src.block_height, src.block_depth)
            : static_cast<size_t>(src.pitch) * src.height;
        memory_manager.FlushRegion(src.Address(), src_size);
        sw_blitter->Blit(src, regs.dst, config);
    }
}

} // namespace Tegra::Engines
