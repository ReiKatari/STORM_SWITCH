// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "common/algorithm.h"
#include "common/assert.h"
#include "common/logging.h"
#include <cstdio>
#include <cstring>
#include <ranges>
#include "common/settings.h"
#include "core/core.h"
#include "video_core/engines/maxwell_3d.h"
#include "video_core/engines/maxwell_dma.h"
#include "video_core/guest_memory.h"
#include "video_core/memory_manager.h"
#include "video_core/nx2.h"
#include "video_core/native_query_trace.h"
#include "video_core/renderer_base.h"
#include "video_core/textures/decoders.h"

#include "video_core/nx2.h"

namespace Tegra::Engines {

using namespace Texture;

MaxwellDMA::MaxwellDMA(MemoryManager& memory_manager_)
    : memory_manager{memory_manager_}
{
    execution_mask.reset();
    execution_mask[offsetof(Regs, launch_dma) / sizeof(u32)] = true;
}

MaxwellDMA::~MaxwellDMA() = default;

void MaxwellDMA::BindRasterizer(VideoCore::RasterizerInterface* rasterizer_) {
    rasterizer = rasterizer_;
}

void MaxwellDMA::ConsumeSinkImpl(Core::System& system) {
    for (auto [method, value] : method_sink) {
        if (method < NUM_REGS) {
            regs.reg_array[method] = value;
        }
    }
    method_sink.clear();
}

void MaxwellDMA::CallMethod(Core::System& system, u32 method, u32 method_argument, bool is_last_call) {
    if (method >= NUM_REGS) {
        return;
    }

    regs.reg_array[method] = method_argument;

    if (method == offsetof(Regs, launch_dma) / sizeof(u32)) {
        Launch();
    }
}

void MaxwellDMA::CallMultiMethod(Core::System& system, u32 method, const u32* base_start, u32 amount, u32 methods_pending) {
    for (u32 i = 0; i < amount; ++i) {
        CallMethod(system, method, base_start[i], methods_pending - i <= 1);
    }
}

void MaxwellDMA::Launch() {
    if (memory_manager.UsesNativeTiling()) {
        const GPUVAddr destination = regs.offset_out;
        VideoCommon::TraceNativeQuery(10, memory_manager.GetID(), destination,
            memory_manager.GpuToCpuAddress(destination).value_or(0),
            regs.line_count, static_cast<GPUVAddr>(regs.offset_in), regs.line_length_in);
    }
    LOG_TRACE(Render_OpenGL, "DMA copy {:#x} -> {:#x}", static_cast<GPUVAddr>(regs.offset_in), GPUVAddr(regs.offset_out));

    // TODO(Subv): Perform more research and implement all features of this engine.
    const LaunchDMA& launch = regs.launch_dma;
    ASSERT(launch.interrupt_type == LaunchDMA::InterruptType::NONE);

    if (launch.multi_line_enable) {
        const bool is_src_pitch = launch.src_memory_layout == LaunchDMA::MemoryLayout::PITCH;
        const bool is_dst_pitch = launch.dst_memory_layout == LaunchDMA::MemoryLayout::PITCH;
        memory_manager.FlushCaching();
        if (!is_src_pitch && !is_dst_pitch) {
            // If both the source and the destination are in block layout, assert.
            CopyBlockLinearToBlockLinear();
        } else if (is_src_pitch && is_dst_pitch) {
            if (regs.pitch_in > 0 && regs.pitch_out > 0 &&
                static_cast<u32>(regs.pitch_in) == regs.line_length_in &&
                static_cast<u32>(regs.pitch_out) == regs.line_length_in &&
                regs.line_count > 0 && regs.line_length_in > 0) {
                memory_manager.CopyBlock(
                    regs.offset_out, regs.offset_in,
                    static_cast<size_t>(regs.line_length_in) * static_cast<size_t>(regs.line_count));
            } else {
                for (u32 line = 0; line < regs.line_count; ++line) {
                    const GPUVAddr source_line =
                        regs.offset_in + static_cast<size_t>(line) * regs.pitch_in;
                    const GPUVAddr dest_line =
                        regs.offset_out + static_cast<size_t>(line) * regs.pitch_out;
                    memory_manager.CopyBlock(dest_line, source_line, regs.line_length_in);
                }
            }
        } else {
            if (!is_src_pitch && is_dst_pitch) {
                CopyBlockLinearToPitch();
            } else {
                CopyPitchToBlockLinear();
            }
        }
    } else {
        // TODO: allow multisized components.
        auto& accelerate = rasterizer->AccessAccelerateDMA();
        const bool is_const_a_dst = regs.remap_const.dst_x == RemapConst::Swizzle::CONST_A;
        if (regs.launch_dma.remap_enable != 0 && is_const_a_dst) {
            if (regs.line_length_in == 0) {
                ReleaseSemaphore();
                return;
            }
            const u32 component_size = regs.remap_const.component_size_minus_one + 1;
            ASSERT(component_size == 1 || component_size == 2 || component_size == 4);
            const size_t total_bytes = static_cast<size_t>(regs.line_length_in) * component_size;
            read_buffer.resize_destructive(total_bytes);
            if (component_size == 4) {
                accelerate.BufferClear(regs.offset_out, regs.line_length_in, regs.remap_const.remap_consta_value);
                std::ranges::fill(std::span<u32>(reinterpret_cast<u32*>(read_buffer.data()), regs.line_length_in), regs.remap_const.remap_consta_value);
            } else if (component_size == 2) {
                std::ranges::fill(std::span<u16>(reinterpret_cast<u16*>(read_buffer.data()), regs.line_length_in), static_cast<u16>(regs.remap_const.remap_consta_value));
            } else {
                std::ranges::fill(std::span<u8>(read_buffer.data(), regs.line_length_in), static_cast<u8>(regs.remap_const.remap_consta_value));
            }
            memory_manager.WriteBlockUnsafe(regs.offset_out, reinterpret_cast<u8*>(read_buffer.data()), total_bytes);
        } else {
            memory_manager.FlushCaching();
            const auto convert_linear_2_blocklinear_addr = [](u64 address) {
                return (address & ~0x1f0ULL) | ((address & 0x40) >> 2) | ((address & 0x10) << 1) |
                       ((address & 0x180) >> 1) | ((address & 0x20) << 3);
            };
            const auto src_kind = memory_manager.GetPageKind(regs.offset_in);
            const auto dst_kind = memory_manager.GetPageKind(regs.offset_out);
            const bool is_src_pitch = IsPitchKind(src_kind);
            const bool is_dst_pitch = IsPitchKind(dst_kind);
            if (!is_src_pitch && is_dst_pitch) {
                read_buffer.resize_destructive(16);
                u32 offset = 0;
                for (; offset + 16 <= regs.line_length_in; offset += 16) {
                    Tegra::Memory::GpuGuestMemoryScoped<
                        u8, Tegra::Memory::GuestMemoryFlags::SafeReadCachedWrite>
                        tmp_write_buffer(memory_manager,
                                         convert_linear_2_blocklinear_addr(regs.offset_in + offset),
                                         16, &read_buffer);
                    tmp_write_buffer.SetAddressAndSize(regs.offset_out + offset, 16);
                }
                const u32 rem = regs.line_length_in - offset;
                if (rem > 0) {
                    Tegra::Memory::GpuGuestMemoryScoped<
                        u8, Tegra::Memory::GuestMemoryFlags::SafeReadCachedWrite>
                        tmp_write_buffer(memory_manager,
                                         convert_linear_2_blocklinear_addr(regs.offset_in + offset),
                                         rem, &read_buffer);
                    tmp_write_buffer.SetAddressAndSize(regs.offset_out + offset, rem);
                }
            } else if (is_src_pitch && !is_dst_pitch) {
                read_buffer.resize_destructive(16);
                u32 offset = 0;
                for (; offset + 16 <= regs.line_length_in; offset += 16) {
                    Tegra::Memory::GpuGuestMemoryScoped<
                        u8, Tegra::Memory::GuestMemoryFlags::SafeReadCachedWrite>
                        tmp_write_buffer(memory_manager, regs.offset_in + offset, 16, &read_buffer);
                    tmp_write_buffer.SetAddressAndSize(
                        convert_linear_2_blocklinear_addr(regs.offset_out + offset), 16);
                }
                const u32 rem = regs.line_length_in - offset;
                if (rem > 0) {
                    Tegra::Memory::GpuGuestMemoryScoped<
                        u8, Tegra::Memory::GuestMemoryFlags::SafeReadCachedWrite>
                        tmp_write_buffer(memory_manager, regs.offset_in + offset, rem, &read_buffer);
                    tmp_write_buffer.SetAddressAndSize(
                        convert_linear_2_blocklinear_addr(regs.offset_out + offset), rem);
                }
            } else {
                if (!accelerate.BufferCopy(regs.offset_in, regs.offset_out, regs.line_length_in)) {
                    Tegra::Memory::GpuGuestMemoryScoped<
                        u8, Tegra::Memory::GuestMemoryFlags::SafeReadCachedWrite>
                        tmp_write_buffer(memory_manager, regs.offset_in, regs.line_length_in,
                                         &read_buffer);
                    tmp_write_buffer.SetAddressAndSize(regs.offset_out, regs.line_length_in);
                }
            }
        }
    }

    ReleaseSemaphore();
}

void MaxwellDMA::CopyBlockLinearToPitch() {
   

    u32 bytes_per_pixel = 1;
    const size_t accel_layer_size =
        CalculateSize(true, bytes_per_pixel, regs.src_params.width, regs.src_params.height,
                      regs.src_params.depth, regs.src_params.block_size.height,
                      regs.src_params.block_size.depth);
    DMA::ImageOperand src_operand;
    src_operand.bytes_per_pixel = bytes_per_pixel;
    src_operand.params = regs.src_params;
    src_operand.address =
        regs.offset_in + static_cast<GPUVAddr>(regs.src_params.layer) * accel_layer_size;

    const s64 pitch_out = static_cast<s64>(regs.pitch_out);
    const bool is_negative_pitch = pitch_out < 0;
    const u32 abs_pitch_out = static_cast<u32>(is_negative_pitch ? -pitch_out : pitch_out);

    DMA::BufferOperand dst_operand;
    dst_operand.pitch = abs_pitch_out;
    dst_operand.width = regs.line_length_in;
    dst_operand.height = regs.line_count;
    dst_operand.address = regs.offset_out;
    DMA::ImageCopy copy_info{};
    copy_info.length_x = regs.line_length_in;
    copy_info.length_y = regs.line_count;
    auto& accelerate = rasterizer->AccessAccelerateDMA();
    if (!is_negative_pitch && regs.launch_dma.remap_enable == 0 &&
        accelerate.ImageToBuffer(copy_info, src_operand, dst_operand)) {
        // Pokemon Pokopia copies photos from RT to pitch-linear buffer and JPEG-encodes on CPU.
        // On Switch 2, flush accelerated image-to-buffer copies (notsapinho 7dde4f1).
        static const bool flush_readbacks = [] {
            const char* value = Settings::GetDebugOverride("EDEN_NX2_DMA_READBACK_FLUSH");
            return value == nullptr || value[0] != '0';
        }();
        if (flush_readbacks && Tegra::g_nx2_ampere.load(std::memory_order_relaxed)) {
            memory_manager.FlushRegion(dst_operand.address,
                                       static_cast<size_t>(dst_operand.pitch) * regs.line_count,
                                       VideoCommon::CacheType::BufferCache);
        }
        return;
    }

    if (regs.src_params.block_size.width != 0) {
        LOG_WARNING(HW_GPU, "Unhandled block_size.width={}", regs.src_params.block_size.width);
    }
    if (regs.src_params.block_size.depth != 0) {
        LOG_WARNING(HW_GPU, "Unhandled block_size.depth={}", regs.src_params.block_size.depth);
    }
    if (regs.src_params.block_size.depth == 0 && regs.src_params.depth != 1) {
        LOG_WARNING(HW_GPU, "Unhandled depth={}", regs.src_params.depth);
    }

    // Deswizzle the input and copy it over.
    const DMA::Parameters& src_params = regs.src_params;

    const bool is_remapping = regs.launch_dma.remap_enable != 0;

    const u32 num_remap_components = regs.remap_const.num_dst_components_minus_one + 1;
    const u32 remap_components_size = regs.remap_const.component_size_minus_one + 1;

    const u32 base_bpp = !is_remapping ? 1U : num_remap_components * remap_components_size;

    u32 width = src_params.width;
    u32 x_elements = regs.line_length_in;
    u32 x_offset = src_params.origin.x;
    u32 bpp_shift = 0U;
    if (!is_remapping) {
        bpp_shift = Common::FoldRight(
            4U, [](u32 x, u32 y) { return (std::min)(x, static_cast<u32>(std::countr_zero(y))); },
            width, x_elements, x_offset, static_cast<u32>(regs.offset_in));
        width >>= bpp_shift;
        x_elements >>= bpp_shift;
        x_offset >>= bpp_shift;
    }

    bytes_per_pixel = base_bpp << bpp_shift;
    const u32 height = src_params.height;
    const u32 depth = src_params.depth;
    const u32 block_height = src_params.block_size.height;
    const u32 block_depth = src_params.block_size.depth;
    const size_t src_size =
        CalculateSize(true, bytes_per_pixel, width, height, depth, block_height, block_depth);

    const size_t dst_size = static_cast<size_t>(abs_pitch_out) * regs.line_count;
    if (is_negative_pitch && regs.line_count == 0) {
        return;
    }
    const u64 negative_pitch_span =
        is_negative_pitch ? static_cast<u64>(regs.line_count - 1) * abs_pitch_out : 0ULL;
    if (is_negative_pitch && regs.offset_out < negative_pitch_span) {
        LOG_WARNING(HW_GPU,
                    "Negative pitch_out={} underflows offset_out={:#x} (line_count={})",
                    regs.pitch_out, static_cast<GPUVAddr>(regs.offset_out), regs.line_count);
        return;
    }
    const GPUVAddr dst_write_addr =
        is_negative_pitch ? static_cast<GPUVAddr>(regs.offset_out) - negative_pitch_span
                          : static_cast<GPUVAddr>(regs.offset_out);

    const GPUVAddr src_read_addr =
        regs.offset_in + static_cast<GPUVAddr>(src_params.layer) * src_size;
    Tegra::Memory::GpuGuestMemory<u8, Tegra::Memory::GuestMemoryFlags::SafeRead> tmp_read_buffer(
        memory_manager, src_read_addr, src_size, &read_buffer);
    Tegra::Memory::GpuGuestMemoryScoped<u8, Tegra::Memory::GuestMemoryFlags::SafeReadCachedWrite>
        tmp_write_buffer(memory_manager, dst_write_addr, dst_size, &write_buffer);

    if (is_negative_pitch) {
        intermediate_buffer.resize_destructive(dst_size);
        for (u32 line = 0; line < regs.line_count; ++line) {
            const size_t src_row = static_cast<size_t>(regs.line_count - 1 - line) * abs_pitch_out;
            const size_t dst_row = static_cast<size_t>(line) * abs_pitch_out;
            std::memcpy(&intermediate_buffer[dst_row], &tmp_write_buffer[src_row], abs_pitch_out);
        }
        UnswizzleSubrect(intermediate_buffer, tmp_read_buffer, bytes_per_pixel, width, height,
                         depth, x_offset, src_params.origin.y, x_elements, regs.line_count,
                         block_height, block_depth, abs_pitch_out, memory_manager.UsesNativeTiling());
        for (u32 line = 0; line < regs.line_count; ++line) {
            const size_t src_row = static_cast<size_t>(line) * abs_pitch_out;
            const size_t dst_row = static_cast<size_t>(regs.line_count - 1 - line) * abs_pitch_out;
            std::memcpy(&tmp_write_buffer[dst_row], &intermediate_buffer[src_row], abs_pitch_out);
        }
    } else {
        UnswizzleSubrect(tmp_write_buffer, tmp_read_buffer, bytes_per_pixel, width, height, depth,
                         x_offset, src_params.origin.y, x_elements, regs.line_count, block_height,
                         block_depth, abs_pitch_out, memory_manager.UsesNativeTiling());
    }
}

void MaxwellDMA::CopyPitchToBlockLinear() {
    u32 bytes_per_pixel = 1;
    const size_t accel_layer_size =
        CalculateSize(true, bytes_per_pixel, regs.dst_params.width, regs.dst_params.height,
                      regs.dst_params.depth, regs.dst_params.block_size.height,
                      regs.dst_params.block_size.depth);
    DMA::ImageOperand dst_operand;
    dst_operand.bytes_per_pixel = bytes_per_pixel;
    dst_operand.params = regs.dst_params;
    dst_operand.address =
        regs.offset_out + static_cast<GPUVAddr>(regs.dst_params.layer) * accel_layer_size;
    DMA::BufferOperand src_operand;
    src_operand.pitch = regs.pitch_in;
    src_operand.width = regs.line_length_in;
    src_operand.height = regs.line_count;
    src_operand.address = regs.offset_in;
    DMA::ImageCopy copy_info{};
    copy_info.length_x = regs.line_length_in;
    copy_info.length_y = regs.line_count;
    auto& accelerate = rasterizer->AccessAccelerateDMA();
    if (regs.launch_dma.remap_enable == 0 &&
        accelerate.BufferToImage(copy_info, src_operand, dst_operand)) {
        return;
    }

    if (regs.dst_params.block_size.width != 0) {
        LOG_WARNING(HW_GPU, "Block width is not one: {}", regs.dst_params.block_size.width);
    }

    const bool is_remapping = regs.launch_dma.remap_enable != 0;
    const u32 num_remap_components = regs.remap_const.num_dst_components_minus_one + 1;
    const u32 remap_components_size = regs.remap_const.component_size_minus_one + 1;

    const auto& dst_params = regs.dst_params;

    const u32 base_bpp = !is_remapping ? 1U : num_remap_components * remap_components_size;

    u32 width = dst_params.width;
    u32 x_elements = regs.line_length_in;
    u32 x_offset = dst_params.origin.x;
    u32 bpp_shift = 0U;
    if (!is_remapping) {
        bpp_shift = Common::FoldRight(
            4U, [](u32 x, u32 y) { return (std::min)(x, static_cast<u32>(std::countr_zero(y))); },
            width, x_elements, x_offset, static_cast<u32>(regs.offset_out));
        width >>= bpp_shift;
        x_elements >>= bpp_shift;
        x_offset >>= bpp_shift;
    }

    bytes_per_pixel = base_bpp << bpp_shift;
    const size_t layer_stride =
        CalculateSize(true, base_bpp, dst_params.width, dst_params.height, dst_params.depth,
                      dst_params.block_size.height, dst_params.block_size.depth);
    width = (std::max)(width, x_offset + x_elements);
    const u32 height = (std::max)(dst_params.height, dst_params.origin.y + regs.line_count);
    const u32 depth = dst_params.depth;
    const u32 block_height = dst_params.block_size.height;
    const u32 block_depth = dst_params.block_size.depth;
    const size_t dst_size =
        CalculateSize(true, bytes_per_pixel, width, height, depth, block_height, block_depth);
    const size_t src_size = static_cast<size_t>(regs.pitch_in) * regs.line_count;

    const GPUVAddr src_addr = regs.offset_in;
    const GPUVAddr dst_addr =
        regs.offset_out + static_cast<GPUVAddr>(regs.dst_params.layer) * layer_stride;
    Tegra::Memory::GpuGuestMemory<u8, Tegra::Memory::GuestMemoryFlags::SafeRead> tmp_read_buffer(
        memory_manager, src_addr, src_size, &read_buffer);
    Tegra::Memory::GpuGuestMemoryScoped<u8, Tegra::Memory::GuestMemoryFlags::SafeReadCachedWrite>
        tmp_write_buffer(memory_manager, dst_addr, dst_size, &write_buffer);

    //  If the input is linear and the output is tiled, swizzle the input and copy it over.
    SwizzleSubrect(tmp_write_buffer, tmp_read_buffer, bytes_per_pixel, width, height, depth,
                   x_offset, dst_params.origin.y, x_elements, regs.line_count, block_height,
                   block_depth, regs.pitch_in, memory_manager.UsesNativeTiling());
}

void MaxwellDMA::CopyBlockLinearToBlockLinear() {
    if (regs.src_params.block_size.width != 0) {
        LOG_WARNING(HW_GPU, "Block width is not one: {}", regs.src_params.block_size.width);
    }

    const bool is_remapping = regs.launch_dma.remap_enable != 0;

    // Deswizzle the input and copy it over.
    const DMA::Parameters& src = regs.src_params;
    const DMA::Parameters& dst = regs.dst_params;

    const u32 num_remap_components = regs.remap_const.num_dst_components_minus_one + 1;
    const u32 remap_components_size = regs.remap_const.component_size_minus_one + 1;

    const u32 base_bpp = !is_remapping ? 1U : num_remap_components * remap_components_size;

    u32 src_width = src.width;
    u32 dst_width = dst.width;
    u32 x_elements = regs.line_length_in;
    u32 src_x_offset = src.origin.x;
    u32 dst_x_offset = dst.origin.x;
    u32 bpp_shift = 0U;
    if (!is_remapping) {
        bpp_shift = Common::FoldRight(
            4U, [](u32 x, u32 y) { return (std::min)(x, static_cast<u32>(std::countr_zero(y))); },
            src_width, dst_width, x_elements, src_x_offset, dst_x_offset,
            static_cast<u32>(regs.offset_in), static_cast<u32>(regs.offset_out));
        src_width >>= bpp_shift;
        dst_width >>= bpp_shift;
        x_elements >>= bpp_shift;
        src_x_offset >>= bpp_shift;
        dst_x_offset >>= bpp_shift;
    }

    const u32 bytes_per_pixel = base_bpp << bpp_shift;
    const size_t src_size = CalculateSize(true, bytes_per_pixel, src_width, src.height, src.depth,
                                          src.block_size.height, src.block_size.depth);
    const size_t dst_size = CalculateSize(true, bytes_per_pixel, dst_width, dst.height, dst.depth,
                                          dst.block_size.height, dst.block_size.depth);

    const u32 pitch = x_elements * bytes_per_pixel;
    const size_t mid_buffer_size = pitch * regs.line_count;

    intermediate_buffer.resize_destructive(mid_buffer_size);

    const GPUVAddr src_addr_bl = regs.offset_in;
    const GPUVAddr dst_addr_bl = regs.offset_out;
    Tegra::Memory::GpuGuestMemory<u8, Tegra::Memory::GuestMemoryFlags::SafeRead> tmp_read_buffer(
        memory_manager, src_addr_bl, src_size, &read_buffer);
    Tegra::Memory::GpuGuestMemoryScoped<u8, Tegra::Memory::GuestMemoryFlags::SafeReadCachedWrite>
        tmp_write_buffer(memory_manager, dst_addr_bl, dst_size, &write_buffer);

    UnswizzleSubrect(intermediate_buffer, tmp_read_buffer, bytes_per_pixel, src_width, src.height,
                     src.depth, src_x_offset, src.origin.y, x_elements, regs.line_count,
                     src.block_size.height, src.block_size.depth, pitch, memory_manager.UsesNativeTiling());

    SwizzleSubrect(tmp_write_buffer, intermediate_buffer, bytes_per_pixel, dst_width, dst.height,
                   dst.depth, dst_x_offset, dst.origin.y, x_elements, regs.line_count,
                   dst.block_size.height, dst.block_size.depth, pitch, memory_manager.UsesNativeTiling());
}

void MaxwellDMA::ReleaseSemaphore() {
    const auto type = regs.launch_dma.semaphore_type;
    const GPUVAddr address = regs.semaphore.address;
    const u32 payload = regs.semaphore.payload;
    VideoCommon::QueryPropertiesFlags flags{VideoCommon::QueryPropertiesFlags::IsAFence};
    switch (type) {
    case LaunchDMA::SemaphoreType::NONE:
        break;
    case LaunchDMA::SemaphoreType::RELEASE_ONE_WORD_SEMAPHORE: {
        rasterizer->Query(address, VideoCommon::QueryType::Payload, flags, payload, 0);
        if (const u64 mirror = Tegra::Nx2SemaphoreMirror(address); mirror != 0) {
            rasterizer->Query(mirror, VideoCommon::QueryType::Payload, flags, payload, 0);
        }
        break;
    }
    case LaunchDMA::SemaphoreType::RELEASE_FOUR_WORD_SEMAPHORE: {
        const auto four_word_flags = flags | VideoCommon::QueryPropertiesFlags::HasTimeout;
        rasterizer->Query(address, VideoCommon::QueryType::Payload, four_word_flags, payload, 0);
        if (const u64 mirror = Tegra::Nx2SemaphoreMirror(address); mirror != 0) {
            rasterizer->Query(mirror, VideoCommon::QueryType::Payload, four_word_flags, payload, 0);
        }
        break;
    }
    default:
        ASSERT_MSG(false, "Unknown semaphore type: {}", static_cast<u32>(type.Value()));
        break;
    }
}

} // namespace Tegra::Engines
