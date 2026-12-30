// SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <span>
#include <thread>
#include <bc_decoder.h>

#include "common/common_types.h"
#include "common/logging.h"
#include "common/thread_worker.h"
#include "video_core/texture_cache/decode_bc.h"
#include "video_core/textures/workers.h"

namespace VideoCommon {

namespace {
constexpr u32 BLOCK_SIZE = 4;

using VideoCore::Surface::PixelFormat;

constexpr bool IsSigned(PixelFormat pixel_format) {
    switch (pixel_format) {
    case PixelFormat::BC4_SNORM:
    case PixelFormat::BC4_UNORM:
    case PixelFormat::BC5_SNORM:
    case PixelFormat::BC5_UNORM:
    case PixelFormat::BC6H_SFLOAT:
    case PixelFormat::BC6H_UFLOAT:
        return true;
    default:
        return false;
    }
}

constexpr u32 BlockSize(PixelFormat pixel_format) {
    switch (pixel_format) {
    case PixelFormat::BC1_RGBA_SRGB:
    case PixelFormat::BC1_RGBA_UNORM:
    case PixelFormat::BC4_SNORM:
    case PixelFormat::BC4_UNORM:
        return 8;
    default:
        return 16;
    }
}
} // Anonymous namespace

u32 ConvertedBytesPerBlock(VideoCore::Surface::PixelFormat pixel_format) {
    switch (pixel_format) {
    case PixelFormat::BC4_SNORM:
    case PixelFormat::BC4_UNORM:
        return 1;
    case PixelFormat::BC5_SNORM:
    case PixelFormat::BC5_UNORM:
        return 2;
    case PixelFormat::BC6H_SFLOAT:
    case PixelFormat::BC6H_UFLOAT:
        return 8;
    default:
        return 4;
    }
}

template <auto decompress, PixelFormat pixel_format>
void DecompressBlocks(std::span<const u8> input, std::span<u8> output, BufferImageCopy& copy,
                      bool is_signed = false) {
    const u32 width = copy.image_extent.width;
    const u32 height = copy.image_extent.height * copy.image_subresource.num_layers;
    const u32 depth = copy.image_extent.depth;
    if (width == 0 || height == 0 || depth == 0 || input.empty() || output.empty()) {
        return;
    }

    const u32 out_bpp = ConvertedBytesPerBlock(pixel_format);
    const u32 block_size = BlockSize(pixel_format);
    const u32 block_width = (std::min)(width, BLOCK_SIZE);
    const u32 block_height = (std::min)(height, BLOCK_SIZE);
    const size_t pitch = static_cast<size_t>(width) * out_bpp;
    const size_t input_row_stride =
        (static_cast<size_t>(copy.buffer_row_length) * block_size) / BLOCK_SIZE;
    const size_t num_blocks_x = (static_cast<size_t>(width) + block_width - 1) / block_width;
    const size_t num_blocks_y = (static_cast<size_t>(height) + block_height - 1) / block_height;
    const size_t total_block_rows = static_cast<size_t>(depth) * num_blocks_y;
    const size_t slice_output_stride = num_blocks_y * static_cast<size_t>(block_height) * pitch;
    const size_t max_input_end =
        (total_block_rows - 1) * input_row_stride + num_blocks_x * block_size;
    const size_t max_output_end =
        static_cast<size_t>(depth - 1) * slice_output_stride + static_cast<size_t>(height) * pitch;

    const auto decode_one = [&](const u8* src, u8* dst, u32 x, u32 y) {
        if constexpr (IsSigned(pixel_format)) {
            decompress(src, dst, x, y, width, height, is_signed);
        } else {
            decompress(src, dst, x, y, width, height);
        }
    };

    if (max_input_end <= input.size() && max_output_end <= output.size()) {
        const auto decode_slice_rows = [&](u32 slice, size_t block_row_begin, size_t block_row_end) {
            const size_t slice_in_base = static_cast<size_t>(slice) * num_blocks_y * input_row_stride;
            const size_t slice_out_base = static_cast<size_t>(slice) * slice_output_stride;
            for (size_t by = block_row_begin; by < block_row_end; ++by) {
                const u32 y = static_cast<u32>(by * block_height);
                size_t src_offset = slice_in_base + by * input_row_stride;
                size_t dst_offset = slice_out_base + by * static_cast<size_t>(block_height) * pitch;
                for (u32 x = 0; x < width; x += block_width) {
                    decode_one(input.data() + src_offset, output.data() + dst_offset, x, y);
                    src_offset += block_size;
                    dst_offset += static_cast<size_t>(block_width) * out_bpp;
                }
            }
        };

        auto& workers = Tegra::Texture::GetThreadWorkers();
        const size_t active_workers = workers.MaxActiveWorkers();
        if (width >= 256U && height >= 256U && num_blocks_y >= 16ULL && active_workers > 1ULL) {
            const size_t num_stripes =
                (std::min<size_t>)(active_workers, (std::min<size_t>)(4ULL, num_blocks_y / 4ULL));
            const size_t rows_per_stripe = (num_blocks_y + num_stripes - 1ULL) / num_stripes;
            for (u32 slice = 0; slice < depth; ++slice) {
                std::atomic<size_t> remaining{num_stripes - 1ULL};
                for (size_t s = 1; s < num_stripes; ++s) {
                    const size_t by0 = s * rows_per_stripe;
                    const size_t by1 = (std::min)(by0 + rows_per_stripe, num_blocks_y);
                    workers.QueueWork(
                        [&decode_slice_rows, slice, by0, by1, &remaining] {
                            decode_slice_rows(slice, by0, by1);
                            remaining.fetch_sub(1ULL, std::memory_order_release);
                        },
                        Common::ThreadWorker::Priority::High);
                }
                decode_slice_rows(slice, 0, (std::min)(rows_per_stripe, num_blocks_y));
                while (remaining.load(std::memory_order_acquire) > 0ULL) {
                    if (!workers.RunOneTask(Common::ThreadWorker::Priority::High)) {
                        std::this_thread::yield();
                    }
                }
            }
            return;
        }

        for (u32 slice = 0; slice < depth; ++slice) {
            decode_slice_rows(slice, 0, num_blocks_y);
        }
        return;
    }

    static std::atomic<u32> oob_warn_count{0};
    if (oob_warn_count.load(std::memory_order_relaxed) < 16 &&
        oob_warn_count.fetch_add(1, std::memory_order_relaxed) < 16) {
        LOG_WARNING(HW_GPU,
                    "DecompressBlocks clamped out-of-bounds BCn copy: {}x{}x{} row_len={} "
                    "in={} (need {}) out={} (need {})",
                    width, height, depth, copy.buffer_row_length, input.size(), max_input_end,
                    output.size(), max_output_end);
    }

    size_t input_offset = 0;
    size_t output_offset = 0;
    for (u32 slice = 0; slice < depth; ++slice) {
        for (u32 y = 0; y < height; y += block_height) {
            if (input_offset >= input.size() || output_offset >= output.size()) {
                return;
            }
            const size_t rows_in_block = (std::min<size_t>)(BLOCK_SIZE, height - y);
            size_t src_offset = input_offset;
            size_t dst_offset = output_offset;
            for (u32 x = 0; x < width; x += block_width) {
                if (src_offset > input.size() || block_size > input.size() - src_offset) {
                    break;
                }
                const size_t cols_in_block = (std::min<size_t>)(BLOCK_SIZE, width - x);
                const size_t write_end =
                    dst_offset + (rows_in_block - 1) * pitch + cols_in_block * out_bpp;
                if (write_end > output.size()) {
                    break;
                }
                decode_one(input.data() + src_offset, output.data() + dst_offset, x, y);
                src_offset += block_size;
                dst_offset += static_cast<size_t>(block_width) * out_bpp;
            }
            input_offset += input_row_stride;
            output_offset += static_cast<size_t>(block_height) * pitch;
        }
    }
}

void DecompressBCn(std::span<const u8> input, std::span<u8> output, BufferImageCopy& copy,
                   VideoCore::Surface::PixelFormat pixel_format) {
    switch (pixel_format) {
    case PixelFormat::BC1_RGBA_UNORM:
    case PixelFormat::BC1_RGBA_SRGB:
        DecompressBlocks<bcn::DecodeBc1, PixelFormat::BC1_RGBA_UNORM>(input, output, copy);
        break;
    case PixelFormat::BC2_UNORM:
    case PixelFormat::BC2_SRGB:
        DecompressBlocks<bcn::DecodeBc2, PixelFormat::BC2_UNORM>(input, output, copy);
        break;
    case PixelFormat::BC3_UNORM:
    case PixelFormat::BC3_SRGB:
        DecompressBlocks<bcn::DecodeBc3, PixelFormat::BC3_UNORM>(input, output, copy);
        break;
    case PixelFormat::BC4_SNORM:
    case PixelFormat::BC4_UNORM:
        DecompressBlocks<bcn::DecodeBc4, PixelFormat::BC4_UNORM>(
            input, output, copy, pixel_format == PixelFormat::BC4_SNORM);
        break;
    case PixelFormat::BC5_SNORM:
    case PixelFormat::BC5_UNORM:
        DecompressBlocks<bcn::DecodeBc5, PixelFormat::BC5_UNORM>(
            input, output, copy, pixel_format == PixelFormat::BC5_SNORM);
        break;
    case PixelFormat::BC6H_SFLOAT:
    case PixelFormat::BC6H_UFLOAT:
        DecompressBlocks<bcn::DecodeBc6, PixelFormat::BC6H_UFLOAT>(
            input, output, copy, pixel_format == PixelFormat::BC6H_SFLOAT);
        break;
    case PixelFormat::BC7_SRGB:
    case PixelFormat::BC7_UNORM:
        DecompressBlocks<bcn::DecodeBc7, PixelFormat::BC7_UNORM>(input, output, copy);
        break;
    default:
        LOG_WARNING(HW_GPU, "Unimplemented BCn decompression {}", pixel_format);
    }
}

} // namespace VideoCommon
