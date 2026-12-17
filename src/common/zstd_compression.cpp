// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <memory>
#include <zstd.h>

#include "common/zstd_compression.h"

namespace Common::Compression {

namespace {
constexpr u64 MAX_DECOMPRESSED_SIZE = 8ULL << 30;
} // namespace

std::vector<u8> CompressDataZSTD(const u8* source, std::size_t source_size, s32 compression_level) {
    compression_level = std::clamp(compression_level, 1, ZSTD_maxCLevel());

    thread_local std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)> cctx{ZSTD_createCCtx(),
                                                                           &ZSTD_freeCCtx};
    if (!cctx) {
        return {};
    }
    if (ZSTD_isError(
            ZSTD_CCtx_setParameter(cctx.get(), ZSTD_c_compressionLevel, compression_level)) ||
        ZSTD_isError(ZSTD_CCtx_setParameter(cctx.get(), ZSTD_c_checksumFlag, 1))) {
        return {};
    }
    // S2-CORE-41: Enable bounded multi-threaded ZSTD for large Switch 2 savestate payloads (>= 4 MiB).
    (void)ZSTD_CCtx_setParameter(cctx.get(), ZSTD_c_nbWorkers, source_size >= (4ULL << 20) ? 2 : 0);

    const std::size_t max_compressed_size = ZSTD_compressBound(source_size);
    std::vector<u8> compressed(max_compressed_size);

    const std::size_t compressed_size =
        ZSTD_compress2(cctx.get(), compressed.data(), compressed.size(), source, source_size);

    if (ZSTD_isError(compressed_size)) {
        // Compression failed
        return {};
    }

    compressed.resize(compressed_size);

    return compressed;
}

std::vector<u8> CompressDataZSTDDefault(const u8* source, std::size_t source_size) {
    return CompressDataZSTD(source, source_size, ZSTD_CLEVEL_DEFAULT);
}

std::vector<u8> DecompressDataZSTD(std::span<const u8> compressed) {
    const unsigned long long decompressed_size =
        ZSTD_getFrameContentSize(compressed.data(), compressed.size());
    if (decompressed_size == ZSTD_CONTENTSIZE_ERROR ||
        decompressed_size == ZSTD_CONTENTSIZE_UNKNOWN ||
        decompressed_size > MAX_DECOMPRESSED_SIZE) {
        return {};
    }
    std::vector<u8> decompressed(static_cast<std::size_t>(decompressed_size));

    thread_local std::unique_ptr<ZSTD_DCtx, decltype(&ZSTD_freeDCtx)> dctx{ZSTD_createDCtx(),
                                                                           &ZSTD_freeDCtx};
    const std::size_t uncompressed_result_size =
        dctx ? ZSTD_decompressDCtx(dctx.get(), decompressed.data(), decompressed.size(),
                                   compressed.data(), compressed.size())
             : ZSTD_decompress(decompressed.data(), decompressed.size(), compressed.data(),
                               compressed.size());

    if (decompressed.size() != uncompressed_result_size ||
        ZSTD_isError(uncompressed_result_size)) {
        // Decompression failed
        return {};
    }
    return decompressed;
}

std::size_t DecompressDataZSTD(std::span<const u8> compressed, std::span<u8> uncompressed) {
    thread_local std::unique_ptr<ZSTD_DCtx, decltype(&ZSTD_freeDCtx)> dctx{ZSTD_createDCtx(),
                                                                           &ZSTD_freeDCtx};
    const std::size_t uncompressed_result_size =
        dctx ? ZSTD_decompressDCtx(dctx.get(), uncompressed.data(), uncompressed.size(),
                                   compressed.data(), compressed.size())
             : ZSTD_decompress(uncompressed.data(), uncompressed.size(), compressed.data(),
                               compressed.size());

    if (ZSTD_isError(uncompressed_result_size)) {
        return 0;
    }
    return uncompressed_result_size;
}

} // namespace Common::Compression
