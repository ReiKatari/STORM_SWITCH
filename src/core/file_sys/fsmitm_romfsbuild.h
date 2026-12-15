// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>
#include "common/common_types.h"
#include "core/file_sys/vfs/vfs.h"

namespace FileSys {

struct RomFSBuildDirectoryContext;
struct RomFSBuildFileContext;
struct RomFSDirectoryEntry;
struct RomFSFileEntry;

struct LayeredRomFSCachedEntry {
    u64 packed_offset = 0;
    u64 size = 0;
    u8 kind = 0; // 0 = BaseRomFS offset, 1 = ModFile relative path, 2 = Inline bytes
    u64 base_offset = 0;
    std::string rel_path;
    std::vector<u8> inline_data;
};

struct CachedLayeredRomFS {
    std::vector<u8> header_bytes;
    std::vector<u8> metadata_bytes;
    std::vector<LayeredRomFSCachedEntry> entries;
    bool cacheable = true;
};

class RomFSBuildContext {
public:
    explicit RomFSBuildContext(VirtualDir base, VirtualDir ext = nullptr);
    ~RomFSBuildContext();

    // This finalizes the context.
    std::vector<std::pair<u64, VirtualFile>> Build();
    std::vector<std::pair<u64, VirtualFile>> BuildWithManifest(
        const VirtualFile& base_romfs, const VirtualDir& ext_layered,
        CachedLayeredRomFS& out_manifest);

private:
    VirtualDir base;
    VirtualDir ext;
    std::shared_ptr<RomFSBuildDirectoryContext> root;
    std::vector<std::shared_ptr<RomFSBuildDirectoryContext>> directories;
    std::vector<std::shared_ptr<RomFSBuildFileContext>> files;
    u64 num_dirs = 0;
    u64 num_files = 0;
    u64 dir_table_size = 0;
    u64 file_table_size = 0;
    u64 dir_hash_table_size = 0;
    u64 file_hash_table_size = 0;
    u64 file_partition_size = 0;

    void VisitDirectory(VirtualDir filesys, VirtualDir ext_dir,
                        std::shared_ptr<RomFSBuildDirectoryContext> parent);

    bool AddDirectory(std::shared_ptr<RomFSBuildDirectoryContext> parent_dir_ctx,
                      std::shared_ptr<RomFSBuildDirectoryContext> dir_ctx);
    bool AddFile(std::shared_ptr<RomFSBuildDirectoryContext> parent_dir_ctx,
                 std::shared_ptr<RomFSBuildFileContext> file_ctx);
};

VirtualFile BuildCachedLayeredRomFS(u64 program_id, u8 content_type, const VirtualFile& base_romfs,
                                    std::vector<VirtualDir> mod_layers,
                                    std::vector<VirtualDir> mod_layers_ext);

} // namespace FileSys
