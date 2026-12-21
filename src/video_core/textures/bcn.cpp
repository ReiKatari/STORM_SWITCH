// SPDX-FileCopyrightText: Copyright 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <stb_dxt.h>
#include <string.h>
#include "common/alignment.h"
#include "common/scope_exit.h"
#include "video_core/textures/bcn.h"
#include "video_core/textures/workers.h"

namespace Tegra::Texture::BCN {

using BCNCompressor = void(u8* block_output, const u8* block_input, bool any_alpha);

template <u32 BytesPerBlock, bool ThresholdAlpha = false>
void CompressBCN(std::span<const uint8_t> data, uint32_t width, uint32_t height, uint32_t depth,
                 std::span<uint8_t> output, BCNCompressor f) {
    constexpr u8 alpha_threshold = 128;
    constexpr u32 bytes_per_px = 4;
    const size_t plane_dim = size_t{width} * height;
    const u32 rows = Common::DivideUp(height, 4U);
    const u32 cols = Common::DivideUp(width, 4U);
    const size_t total_rows = size_t{depth} * rows;
    if (total_rows == 0 || cols == 0) {
        return;
    }

    const auto compress_row = [width, height, plane_dim, f, data, output](u32 z, u32 y) {
        const size_t bytes_per_row = size_t{BytesPerBlock} * Common::DivideUp(width, 4U);
        const size_t bytes_per_plane = bytes_per_row * Common::DivideUp(height, 4U);
        for (u32 x = 0; x < width; x += 4) {
            // Gather 4x4 block of RGBA texels
            u8 input_colors[4][4][4];
            bool any_alpha = false;

            for (u32 j = 0; j < 4; j++) {
                for (u32 i = 0; i < 4; i++) {
                    const size_t coord =
                        (size_t{z} * plane_dim + size_t{y + j} * width + (x + i)) * bytes_per_px;

                    if ((x + i < width) && (y + j < height)) {
                        if constexpr (ThresholdAlpha) {
                            if (data[coord + 3] >= alpha_threshold) {
                                input_colors[j][i][0] = data[coord + 0];
                                input_colors[j][i][1] = data[coord + 1];
                                input_colors[j][i][2] = data[coord + 2];
                                input_colors[j][i][3] = 255;
                            } else {
                                any_alpha = true;
                                memset(input_colors[j][i], 0, bytes_per_px);
                            }
                        } else {
                            memcpy(input_colors[j][i], &data[coord], bytes_per_px);
                        }
                    } else {
                        memset(input_colors[j][i], 0, bytes_per_px);
                    }
                }
            }

            f(output.data() + size_t{z} * bytes_per_plane + size_t{y / 4} * bytes_per_row +
                  size_t{x / 4} * BytesPerBlock,
              reinterpret_cast<u8*>(input_colors), any_alpha);
        }
    };

    const size_t total_blocks = total_rows * cols;
    if (total_rows <= 1 || total_blocks <= 16) {
        for (u32 z = 0; z < depth; z++) {
            for (u32 y = 0; y < height; y += 4) {
                compress_row(z, y);
            }
        }
        return;
    }

    struct BatchState {
        explicit BatchState(size_t total) : remaining{total} {}
        std::atomic<size_t> remaining;
        std::mutex done_mutex;
        std::condition_variable done_cv;
    };

    Common::ThreadWorker& workers{GetThreadWorkers()};
    auto state = std::make_shared<BatchState>(total_rows);

    for (u32 z = 0; z < depth; z++) {
        for (u32 y = 0; y < height; y += 4) {
            workers.QueueWork(
                [compress_row, z, y, state] {
                    SCOPE_EXIT {
                        std::scoped_lock lock{state->done_mutex};
                        if (state->remaining.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                            state->done_cv.notify_all();
                        }
                    };
                    compress_row(z, y);
                },
                Common::ThreadWorker::Priority::High);
        }
    }

    while (state->remaining.load(std::memory_order_acquire) > 0) {
        if (!workers.RunOneTask(Common::ThreadWorker::Priority::High)) {
            std::unique_lock lock{state->done_mutex};
            state->done_cv.wait(lock, [&state] {
                return state->remaining.load(std::memory_order_acquire) == 0;
            });
        }
    }
}

void CompressBC1(std::span<const uint8_t> data, uint32_t width, uint32_t height, uint32_t depth,
                 std::span<uint8_t> output) {
    CompressBCN<8, true>(data, width, height, depth, output,
                         [](u8* block_output, const u8* block_input, bool any_alpha) {
                             stb_compress_bc1_block(block_output, block_input, any_alpha,
                                                    STB_DXT_NORMAL);
                         });
}

void CompressBC3(std::span<const uint8_t> data, uint32_t width, uint32_t height, uint32_t depth,
                 std::span<uint8_t> output) {
    CompressBCN<16, false>(data, width, height, depth, output,
                           [](u8* block_output, const u8* block_input, bool any_alpha) {
                               stb_compress_bc3_block(block_output, block_input, STB_DXT_NORMAL);
                           });
}

void CompressBC5(std::span<const uint8_t> data, uint32_t width, uint32_t height, uint32_t depth,
                 std::span<uint8_t> output) {
    CompressBCN<16, false>(data, width, height, depth, output,
                           [](u8* block_output, const u8* block_input, bool any_alpha) {
                               stb_compress_bc5_block(block_output, block_input);
                           });
}

} // namespace Tegra::Texture::BCN
