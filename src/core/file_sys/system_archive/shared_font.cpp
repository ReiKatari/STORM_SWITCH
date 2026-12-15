// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstring>
#include <vector>

#include "common/logging.h"
#include "common/zstd_compression.h"
#include "core/file_sys/system_archive/data/shared_font_data.h"
#include "core/file_sys/system_archive/shared_font.h"
#include "core/file_sys/vfs/vfs_vector.h"
#include "core/hle/service/ns/platform_service_manager.h"

namespace FileSys::SystemArchive {

namespace {

std::vector<u32> DecompressSharedFont(const SharedFontData::CompressedFontBlob& blob,
                                      const std::string& name) {
    std::vector<u32> vec(blob.uncompressed_size / sizeof(u32));
    const std::size_t out_size = Common::Compression::DecompressDataZSTD(
        blob.zstd_data,
        std::span<u8>{reinterpret_cast<u8*>(vec.data()), vec.size() * sizeof(u32)});
    if (out_size != blob.uncompressed_size) {
        LOG_ERROR(Service_NS,
                  "Failed to decompress embedded shared font '{}' (expected {} bytes, got {})",
                  name, blob.uncompressed_size, out_size);
        return {};
    }
    return vec;
}

VirtualFile PackBFTTF(const std::vector<u32>& vec, const std::string& name) {
    const std::size_t raw_size = vec.size() * sizeof(u32);
    std::vector<u8> bfttf(raw_size + sizeof(u64));

    size_t offset = 0;
    Service::NS::EncryptSharedFont(vec, bfttf, offset);
    return std::make_shared<VectorVfsFile>(std::move(bfttf), name);
}

VirtualFile PackCompressedBFTTF(const SharedFontData::CompressedFontBlob& blob,
                                const std::string& name) {
    return PackBFTTF(DecompressSharedFont(blob, name), name);
}

} // Anonymous namespace

VirtualDir FontNintendoExtension() {
    const auto unpacked = DecompressSharedFont(SharedFontData::FontNintendoExtendedCompressed(),
                                               "nintendo_ext_003.bfttf");
    return std::make_shared<VectorVfsDirectory>(
        std::vector<VirtualFile>{
            PackBFTTF(unpacked, "nintendo_ext_003.bfttf"),
            PackBFTTF(unpacked, "nintendo_ext2_003.bfttf"),
        },
        std::vector<VirtualDir>{});
}

VirtualDir FontStandard() {
    return std::make_shared<VectorVfsDirectory>(
        std::vector<VirtualFile>{
            PackCompressedBFTTF(SharedFontData::FontStandardCompressed(),
                                "nintendo_udsg-r_std_003.bfttf"),
        },
        std::vector<VirtualDir>{});
}

VirtualDir FontKorean() {
    return std::make_shared<VectorVfsDirectory>(
        std::vector<VirtualFile>{
            PackCompressedBFTTF(SharedFontData::FontStandardCompressed(),
                                "nintendo_udsg-r_ko_003.bfttf"),
        },
        std::vector<VirtualDir>{});
}

VirtualDir FontChineseTraditional() {
    return std::make_shared<VectorVfsDirectory>(
        std::vector<VirtualFile>{
            PackCompressedBFTTF(SharedFontData::FontChineseTraditionalCompressed(),
                                "nintendo_udjxh-db_zh-tw_003.bfttf"),
        },
        std::vector<VirtualDir>{});
}

VirtualDir FontChineseSimple() {
    return std::make_shared<VectorVfsDirectory>(
        std::vector<VirtualFile>{
            PackCompressedBFTTF(SharedFontData::FontStandardCompressed(),
                                "nintendo_udsg-r_org_zh-cn_003.bfttf"),
            PackCompressedBFTTF(SharedFontData::FontExtendedChineseSimplifiedCompressed(),
                                "nintendo_udsg-r_ext_zh-cn_003.bfttf"),
        },
        std::vector<VirtualDir>{});
}

} // namespace FileSys::SystemArchive
