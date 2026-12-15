// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <list>
#include <mutex>
#include <span>
#include <string_view>
#include <unordered_map>
#include <fmt/format.h>
#include "common/alignment.h"
#include "common/assert.h"
#include "common/cityhash.h"
#include "common/fs/fs_paths.h"
#include "common/fs/path_util.h"
#include "core/file_sys/fsmitm_romfsbuild.h"
#include "core/file_sys/ips_layer.h"
#include "core/file_sys/romfs.h"
#include "core/file_sys/vfs/vfs.h"
#include "core/file_sys/vfs/vfs_concat.h"
#include "core/file_sys/vfs/vfs_layered.h"
#include "core/file_sys/vfs/vfs_offset.h"
#include "core/file_sys/vfs/vfs_vector.h"

namespace FileSys {

constexpr u64 FS_MAX_PATH = 0x301;

constexpr u32 ROMFS_ENTRY_EMPTY = 0xFFFFFFFF;
constexpr u32 ROMFS_FILEPARTITION_OFS = 0x200;

// Types for building a RomFS.
struct RomFSHeader {
    u64 header_size;
    u64 dir_hash_table_ofs;
    u64 dir_hash_table_size;
    u64 dir_table_ofs;
    u64 dir_table_size;
    u64 file_hash_table_ofs;
    u64 file_hash_table_size;
    u64 file_table_ofs;
    u64 file_table_size;
    u64 file_partition_ofs;
};
static_assert(sizeof(RomFSHeader) == 0x50, "RomFSHeader has incorrect size.");

struct RomFSDirectoryEntry {
    u32 parent;
    u32 sibling;
    u32 child;
    u32 file;
    u32 hash;
    u32 name_size;
};
static_assert(sizeof(RomFSDirectoryEntry) == 0x18, "RomFSDirectoryEntry has incorrect size.");

struct RomFSFileEntry {
    u32 parent;
    u32 sibling;
    u64 offset;
    u64 size;
    u32 hash;
    u32 name_size;
};
static_assert(sizeof(RomFSFileEntry) == 0x20, "RomFSFileEntry has incorrect size.");

struct RomFSBuildFileContext;

struct RomFSBuildDirectoryContext {
    std::string path;
    u32 cur_path_ofs = 0;
    u32 path_len = 0;
    u32 entry_offset = 0;
    std::shared_ptr<RomFSBuildDirectoryContext> parent;
    std::shared_ptr<RomFSBuildDirectoryContext> child;
    std::shared_ptr<RomFSBuildDirectoryContext> sibling;
    std::shared_ptr<RomFSBuildFileContext> file;
};

struct RomFSBuildFileContext {
    std::string path;
    u32 cur_path_ofs = 0;
    u32 path_len = 0;
    u32 entry_offset = 0;
    u64 offset = 0;
    u64 size = 0;
    std::shared_ptr<RomFSBuildDirectoryContext> parent;
    std::shared_ptr<RomFSBuildFileContext> sibling;
    VirtualFile source;
};

static u32 romfs_calc_path_hash(u32 parent, std::string_view path, u32 start,
                                std::size_t path_len) {
    u32 hash = parent ^ 123456789;
    for (u32 i = 0; i < path_len; i++) {
        hash = (hash >> 5) | (hash << 27);
        hash ^= path[start + i];
    }

    return hash;
}

static u64 romfs_get_hash_table_count(u64 num_entries) {
    if (num_entries < 3) {
        return 3;
    }

    if (num_entries < 19) {
        return num_entries | 1;
    }

    u64 count = num_entries;
    while (count % 2 == 0 || count % 3 == 0 || count % 5 == 0 || count % 7 == 0 ||
           count % 11 == 0 || count % 13 == 0 || count % 17 == 0) {
        count++;
    }
    return count;
}

void RomFSBuildContext::VisitDirectory(VirtualDir romfs_dir, VirtualDir ext_dir,
                                       std::shared_ptr<RomFSBuildDirectoryContext> parent) {
    for (auto& child_romfs_file : romfs_dir->GetFiles()) {
        const auto name = child_romfs_file->GetName();
        const auto child = std::make_shared<RomFSBuildFileContext>();
        // Set child's path.
        child->cur_path_ofs = parent->path_len + 1;
        child->path_len = child->cur_path_ofs + static_cast<u32>(name.size());
        child->path = parent->path + "/" + name;

        if (ext_dir != nullptr && ext_dir->GetFile(name + ".stub") != nullptr) {
            continue;
        }

        // Sanity check on path_len
        ASSERT(child->path_len < FS_MAX_PATH);

        child->source = std::move(child_romfs_file);

        if (ext_dir != nullptr) {
            if (const auto ips = ext_dir->GetFile(name + ".ips")) {
                if (auto patched = PatchIPS(child->source, ips)) {
                    child->source = std::move(patched);
                }
            }
        }

        child->size = child->source->GetSize();

        AddFile(parent, std::move(child));
    }

    for (auto& child_romfs_dir : romfs_dir->GetSubdirectories()) {
        const auto name = child_romfs_dir->GetName();
        const auto child = std::make_shared<RomFSBuildDirectoryContext>();
        // Set child's path.
        child->cur_path_ofs = parent->path_len + 1;
        child->path_len = child->cur_path_ofs + static_cast<u32>(name.size());
        child->path = parent->path + "/" + name;

        if (ext_dir != nullptr && ext_dir->GetFile(name + ".stub") != nullptr) {
            continue;
        }

        // Sanity check on path_len
        ASSERT(child->path_len < FS_MAX_PATH);

        if (!AddDirectory(parent, child)) {
            continue;
        }

        auto child_ext_dir = ext_dir != nullptr ? ext_dir->GetSubdirectory(name) : nullptr;
        this->VisitDirectory(child_romfs_dir, child_ext_dir, child);
    }
}

bool RomFSBuildContext::AddDirectory(std::shared_ptr<RomFSBuildDirectoryContext> parent_dir_ctx,
                                     std::shared_ptr<RomFSBuildDirectoryContext> dir_ctx) {
    // Add a new directory.
    num_dirs++;
    dir_table_size +=
        sizeof(RomFSDirectoryEntry) + Common::AlignUp(dir_ctx->path_len - dir_ctx->cur_path_ofs, 4);
    dir_ctx->parent = std::move(parent_dir_ctx);
    directories.emplace_back(std::move(dir_ctx));

    return true;
}

bool RomFSBuildContext::AddFile(std::shared_ptr<RomFSBuildDirectoryContext> parent_dir_ctx,
                                std::shared_ptr<RomFSBuildFileContext> file_ctx) {
    // Add a new file.
    num_files++;
    file_table_size +=
        sizeof(RomFSFileEntry) + Common::AlignUp(file_ctx->path_len - file_ctx->cur_path_ofs, 4);
    file_ctx->parent = std::move(parent_dir_ctx);
    files.emplace_back(std::move(file_ctx));

    return true;
}

RomFSBuildContext::RomFSBuildContext(VirtualDir base_, VirtualDir ext_)
    : base(std::move(base_)), ext(std::move(ext_)) {
    root = std::make_shared<RomFSBuildDirectoryContext>();
    root->path = "\0";
    directories.emplace_back(root);
    num_dirs = 1;
    dir_table_size = 0x18;

    VisitDirectory(base, ext, root);
}

RomFSBuildContext::~RomFSBuildContext() = default;

std::vector<std::pair<u64, VirtualFile>> RomFSBuildContext::Build() {
    CachedLayeredRomFS unused_manifest;
    return BuildWithManifest(nullptr, nullptr, unused_manifest);
}

namespace {

thread_local const VirtualDir* t_active_mod_layered = nullptr;

struct ScopedModLayeredGuard {
    const VirtualDir* prev;
    explicit ScopedModLayeredGuard(const VirtualDir* next) : prev(t_active_mod_layered) {
        t_active_mod_layered = next;
    }
    ~ScopedModLayeredGuard() {
        t_active_mod_layered = prev;
    }
};

bool IndexBaseRomFSFiles(const VirtualFile& base_romfs,
                         std::unordered_map<std::string, std::pair<u64, u64>>& out_index) {
    if (base_romfs == nullptr) {
        return false;
    }
    const u64 total_size = base_romfs->GetSize();
    if (total_size < sizeof(RomFSHeader)) {
        return false;
    }
    RomFSHeader hdr{};
    if (base_romfs->ReadObject(&hdr, 0) != sizeof(RomFSHeader) ||
        hdr.header_size != sizeof(RomFSHeader)) {
        return false;
    }
    constexpr u64 MAX_TABLE_BYTES = 256ULL * 1024 * 1024;
    if (hdr.dir_table_size == 0 || hdr.dir_table_size > MAX_TABLE_BYTES ||
        hdr.file_table_size > MAX_TABLE_BYTES || hdr.dir_table_ofs > total_size ||
        hdr.dir_table_size > total_size - hdr.dir_table_ofs || hdr.file_table_ofs > total_size ||
        hdr.file_table_size > total_size - hdr.file_table_ofs) {
        return false;
    }
    std::vector<u8> dir_table(static_cast<std::size_t>(hdr.dir_table_size));
    std::vector<u8> file_table(static_cast<std::size_t>(hdr.file_table_size));
    if (base_romfs->ReadBytes(dir_table.data(), dir_table.size(), hdr.dir_table_ofs) !=
        dir_table.size()) {
        return false;
    }
    if (!file_table.empty() &&
        base_romfs->ReadBytes(file_table.data(), file_table.size(), hdr.file_table_ofs) !=
            file_table.size()) {
        return false;
    }

    std::vector<std::pair<u32, std::string>> stack;
    stack.emplace_back(0U, std::string{});
    std::size_t visited_dirs = 0;
    std::size_t visited_files = 0;
    constexpr std::size_t MAX_ENTRIES = 2'000'000;

    while (!stack.empty()) {
        auto [d_ofs, parent_path] = std::move(stack.back());
        stack.pop_back();
        if (++visited_dirs > MAX_ENTRIES ||
            static_cast<u64>(d_ofs) + sizeof(RomFSDirectoryEntry) > dir_table.size()) {
            return false;
        }
        RomFSDirectoryEntry de{};
        std::memcpy(&de, dir_table.data() + d_ofs, sizeof(de));
        if (static_cast<u64>(d_ofs) + sizeof(de) + de.name_size > dir_table.size()) {
            return false;
        }
        std::string dir_path = parent_path;
        if (de.name_size > 0) {
            dir_path.push_back('/');
            dir_path.append(reinterpret_cast<const char*>(dir_table.data() + d_ofs + sizeof(de)),
                            de.name_size);
        }
        if (de.sibling != ROMFS_ENTRY_EMPTY) {
            stack.emplace_back(de.sibling, parent_path);
        }
        if (de.child != ROMFS_ENTRY_EMPTY) {
            stack.emplace_back(de.child, dir_path);
        }
        u32 f_ofs = de.file;
        while (f_ofs != ROMFS_ENTRY_EMPTY) {
            if (++visited_files > MAX_ENTRIES ||
                static_cast<u64>(f_ofs) + sizeof(RomFSFileEntry) > file_table.size()) {
                return false;
            }
            RomFSFileEntry fe{};
            std::memcpy(&fe, file_table.data() + f_ofs, sizeof(fe));
            if (static_cast<u64>(f_ofs) + sizeof(fe) + fe.name_size > file_table.size()) {
                return false;
            }
            std::string file_path = dir_path;
            file_path.push_back('/');
            file_path.append(reinterpret_cast<const char*>(file_table.data() + f_ofs + sizeof(fe)),
                             fe.name_size);
            out_index.emplace(std::move(file_path),
                              std::pair<u64, u64>{hdr.file_partition_ofs + fe.offset, fe.size});
            f_ofs = fe.sibling;
        }
    }
    return true;
}

} // namespace

std::vector<std::pair<u64, VirtualFile>> RomFSBuildContext::BuildWithManifest(
    const VirtualFile& base_romfs, const VirtualDir& ext_layered,
    CachedLayeredRomFS& out_manifest) {
    const u64 dir_hash_table_entry_count = romfs_get_hash_table_count(num_dirs);
    const u64 file_hash_table_entry_count = romfs_get_hash_table_count(num_files);
    dir_hash_table_size = 4 * dir_hash_table_entry_count;
    file_hash_table_size = 4 * file_hash_table_entry_count;

    // Assign metadata pointers.
    RomFSHeader header{};

    std::vector<u8> metadata(file_hash_table_size + file_table_size + dir_hash_table_size +
                             dir_table_size);
    u32* const dir_hash_table_pointer = reinterpret_cast<u32*>(metadata.data());
    u8* const dir_table_pointer = metadata.data() + dir_hash_table_size;
    u32* const file_hash_table_pointer =
        reinterpret_cast<u32*>(metadata.data() + dir_hash_table_size + dir_table_size);
    u8* const file_table_pointer =
        metadata.data() + dir_hash_table_size + dir_table_size + file_hash_table_size;

    std::span<u32> dir_hash_table(dir_hash_table_pointer, dir_hash_table_entry_count);
    std::span<u32> file_hash_table(file_hash_table_pointer, file_hash_table_entry_count);
    std::span<u8> dir_table(dir_table_pointer, dir_table_size);
    std::span<u8> file_table(file_table_pointer, file_table_size);

    // Initialize hash tables.
    std::memset(dir_hash_table.data(), 0xFF, dir_hash_table.size_bytes());
    std::memset(file_hash_table.data(), 0xFF, file_hash_table.size_bytes());

    // Sort tables by name.
    std::sort(files.begin(), files.end(),
              [](const auto& a, const auto& b) { return a->path < b->path; });
    std::sort(directories.begin(), directories.end(),
              [](const auto& a, const auto& b) { return a->path < b->path; });

    // Determine file offsets.
    u32 entry_offset = 0;
    std::shared_ptr<RomFSBuildFileContext> prev_file = nullptr;
    for (const auto& cur_file : files) {
        file_partition_size = Common::AlignUp(file_partition_size, 16);
        cur_file->offset = file_partition_size;
        file_partition_size += cur_file->size;
        cur_file->entry_offset = entry_offset;
        entry_offset +=
            static_cast<u32>(sizeof(RomFSFileEntry) +
                             Common::AlignUp(cur_file->path_len - cur_file->cur_path_ofs, 4));
        prev_file = cur_file;
    }
    // Assign deferred parent/sibling ownership.
    for (auto it = files.rbegin(); it != files.rend(); ++it) {
        auto& cur_file = *it;
        cur_file->sibling = cur_file->parent->file;
        cur_file->parent->file = cur_file;
    }

    // Determine directory offsets.
    entry_offset = 0;
    for (const auto& cur_dir : directories) {
        cur_dir->entry_offset = entry_offset;
        entry_offset +=
            static_cast<u32>(sizeof(RomFSDirectoryEntry) +
                             Common::AlignUp(cur_dir->path_len - cur_dir->cur_path_ofs, 4));
    }
    // Assign deferred parent/sibling ownership.
    for (auto it = directories.rbegin(); (*it) != root; ++it) {
        auto& cur_dir = *it;
        cur_dir->sibling = cur_dir->parent->child;
        cur_dir->parent->child = cur_dir;
    }

    // Create output map.
    std::vector<std::pair<u64, VirtualFile>> out;
    out.reserve(num_files + 2);

    // Set header fields.
    header.header_size = sizeof(RomFSHeader);
    header.file_hash_table_size = file_hash_table_size;
    header.file_table_size = file_table_size;
    header.dir_hash_table_size = dir_hash_table_size;
    header.dir_table_size = dir_table_size;
    header.file_partition_ofs = ROMFS_FILEPARTITION_OFS;
    header.dir_hash_table_ofs = Common::AlignUp(header.file_partition_ofs + file_partition_size, 4);
    header.dir_table_ofs = header.dir_hash_table_ofs + header.dir_hash_table_size;
    header.file_hash_table_ofs = header.dir_table_ofs + header.dir_table_size;
    header.file_table_ofs = header.file_hash_table_ofs + header.file_hash_table_size;

    std::vector<u8> header_data(sizeof(RomFSHeader));
    std::memcpy(header_data.data(), &header, header_data.size());
    const bool collect_manifest = (base_romfs != nullptr);
    std::unordered_map<std::string, std::pair<u64, u64>> base_file_index;
    const VirtualDir active_mod_layered =
        t_active_mod_layered != nullptr ? *t_active_mod_layered : nullptr;
    if (collect_manifest) {
        out_manifest.header_bytes = header_data;
        out_manifest.entries.reserve(files.size());
        if (!IndexBaseRomFSFiles(base_romfs, base_file_index)) {
            out_manifest.cacheable = false;
        }
    }
    out.emplace_back(0, std::make_shared<VectorVfsFile>(std::move(header_data)));

    // Populate file tables.
    for (const auto& cur_file : files) {
        RomFSFileEntry cur_entry{};

        cur_entry.parent = cur_file->parent->entry_offset;
        cur_entry.sibling =
            cur_file->sibling == nullptr ? ROMFS_ENTRY_EMPTY : cur_file->sibling->entry_offset;
        cur_entry.offset = cur_file->offset;
        cur_entry.size = cur_file->size;

        const auto name_size = cur_file->path_len - cur_file->cur_path_ofs;
        const auto hash = romfs_calc_path_hash(cur_file->parent->entry_offset, cur_file->path,
                                               cur_file->cur_path_ofs, name_size);
        cur_entry.hash = file_hash_table[hash % file_hash_table_entry_count];
        file_hash_table[hash % file_hash_table_entry_count] = cur_file->entry_offset;

        cur_entry.name_size = name_size;

        if (collect_manifest && out_manifest.cacheable) {
            LayeredRomFSCachedEntry entry;
            entry.packed_offset = cur_file->offset + ROMFS_FILEPARTITION_OFS;
            entry.size = cur_file->size;
            std::string rel_path = (!cur_file->path.empty() && cur_file->path[0] == '/')
                                       ? cur_file->path.substr(1)
                                       : cur_file->path;
            const bool has_ips = ext_layered != nullptr &&
                                 ext_layered->GetFileRelative(rel_path + ".ips") != nullptr;
            const bool from_mod = active_mod_layered != nullptr &&
                                  active_mod_layered->GetFileRelative(rel_path) != nullptr;
            if (!from_mod && !has_ips) {
                if (const auto it = base_file_index.find(cur_file->path);
                    it != base_file_index.end() && it->second.second == cur_file->size) {
                    entry.kind = 0;
                    entry.base_offset = it->second.first;
                } else {
                    out_manifest.cacheable = false;
                }
            } else if (!has_ips) {
                entry.kind = 1;
                entry.rel_path = std::move(rel_path);
            } else if (cur_file->size <= 4ULL * 1024 * 1024) {
                entry.kind = 2;
                entry.inline_data = cur_file->source->ReadAllBytes();
            } else {
                out_manifest.cacheable = false;
            }
            if (out_manifest.cacheable) {
                out_manifest.entries.push_back(std::move(entry));
            }
        }

        out.emplace_back(cur_file->offset + ROMFS_FILEPARTITION_OFS, std::move(cur_file->source));
        std::memcpy(file_table.data() + cur_file->entry_offset, &cur_entry, sizeof(RomFSFileEntry));
        std::memset(file_table.data() + cur_file->entry_offset + sizeof(RomFSFileEntry), 0,
                    Common::AlignUp(cur_entry.name_size, 4));
        std::memcpy(file_table.data() + cur_file->entry_offset + sizeof(RomFSFileEntry),
                    cur_file->path.data() + cur_file->cur_path_ofs, name_size);
    }

    // Populate dir tables.
    for (const auto& cur_dir : directories) {
        RomFSDirectoryEntry cur_entry{};

        cur_entry.parent = cur_dir == root ? 0 : cur_dir->parent->entry_offset;
        cur_entry.sibling =
            cur_dir->sibling == nullptr ? ROMFS_ENTRY_EMPTY : cur_dir->sibling->entry_offset;
        cur_entry.child =
            cur_dir->child == nullptr ? ROMFS_ENTRY_EMPTY : cur_dir->child->entry_offset;
        cur_entry.file = cur_dir->file == nullptr ? ROMFS_ENTRY_EMPTY : cur_dir->file->entry_offset;

        const auto name_size = cur_dir->path_len - cur_dir->cur_path_ofs;
        const auto hash = romfs_calc_path_hash(cur_dir == root ? 0 : cur_dir->parent->entry_offset,
                                               cur_dir->path, cur_dir->cur_path_ofs, name_size);
        cur_entry.hash = dir_hash_table[hash % dir_hash_table_entry_count];
        dir_hash_table[hash % dir_hash_table_entry_count] = cur_dir->entry_offset;

        cur_entry.name_size = name_size;

        std::memcpy(dir_table.data() + cur_dir->entry_offset, &cur_entry,
                    sizeof(RomFSDirectoryEntry));
        std::memset(dir_table.data() + cur_dir->entry_offset + sizeof(RomFSDirectoryEntry), 0,
                    Common::AlignUp(cur_entry.name_size, 4));
        std::memcpy(dir_table.data() + cur_dir->entry_offset + sizeof(RomFSDirectoryEntry),
                    cur_dir->path.data() + cur_dir->cur_path_ofs, name_size);
    }

    // Write metadata.
    if (collect_manifest && out_manifest.cacheable) {
        out_manifest.metadata_bytes = metadata;
        std::sort(out_manifest.entries.begin(), out_manifest.entries.end(),
                  [](const auto& a, const auto& b) { return a.packed_offset < b.packed_offset; });
    }
    out.emplace_back(header.dir_hash_table_ofs,
                     std::make_shared<VectorVfsFile>(std::move(metadata)));

    // Sort the output.
    std::sort(out.begin(), out.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });

    return out;
}

namespace {

struct LayeredRomFSCacheKey {
    u64 program_id = 0;
    u8 content_type = 0;
    u64 base_romfs_size = 0;
    u64 base_hash_lo = 0;
    u64 base_hash_hi = 0;
    u64 mod_fingerprint = 0;
    u64 mod_file_count = 0;
    u64 mod_dir_count = 0;

    bool operator==(const LayeredRomFSCacheKey&) const = default;
};

struct LayeredRomFSCacheKeyHash {
    std::size_t operator()(const LayeredRomFSCacheKey& k) const noexcept {
        return static_cast<std::size_t>(
            Common::CityHash64(reinterpret_cast<const char*>(&k), sizeof(k)));
    }
};

void FingerprintModTree(const VirtualDir& dir, std::string_view prefix, u64& hash,
                        u64& file_count, u64& dir_count) {
    if (!dir) {
        return;
    }
    const auto mix_str = [&](std::string_view s) {
        hash = Common::CityHash64WithSeed(s.data(), s.size(), hash);
    };
    const auto mix_u64 = [&](u64 v) {
        hash = Common::CityHash64WithSeed(reinterpret_cast<const char*>(&v), sizeof(v), hash);
    };
    std::error_code ec;
    for (const auto& f : dir->GetFiles()) {
        if (!f) {
            continue;
        }
        ++file_count;
        mix_str(prefix);
        mix_str(f->GetName());
        mix_u64(f->GetSize());
        const auto full = f->GetFullPath();
        s64 mtime = 0;
        if (!full.empty()) {
            const auto wt = std::filesystem::last_write_time(
                std::filesystem::path{Common::FS::ToU8String(full)}, ec);
            if (!ec) {
                mtime = static_cast<s64>(wt.time_since_epoch().count());
            }
        }
        mix_u64(static_cast<u64>(mtime));
    }
    for (const auto& sd : dir->GetSubdirectories()) {
        if (!sd) {
            continue;
        }
        ++dir_count;
        const std::string sub_prefix = std::string(prefix) + sd->GetName() + "/";
        mix_str(sub_prefix);
        FingerprintModTree(sd, sub_prefix, hash, file_count, dir_count);
    }
}

LayeredRomFSCacheKey ComputeLayeredCacheKey(u64 program_id, u8 content_type, u64 base_size,
                                            u128 base_hash,
                                            const std::vector<VirtualDir>& mod_layers,
                                            const std::vector<VirtualDir>& mod_layers_ext) {
    u64 fp = 0x9e3779b97f4a7c15ULL;
    u64 file_count = 0;
    u64 dir_count = 0;
    const auto scan_list = [&](const std::vector<VirtualDir>& dirs, u64 tag) {
        fp = Common::CityHash64WithSeed(reinterpret_cast<const char*>(&tag), sizeof(tag), fp);
        for (std::size_t idx = 0; idx < dirs.size(); ++idx) {
            const u64 idx_u64 = idx;
            fp = Common::CityHash64WithSeed(reinterpret_cast<const char*>(&idx_u64),
                                            sizeof(idx_u64), fp);
            FingerprintModTree(dirs[idx], "", fp, file_count, dir_count);
        }
    };
    scan_list(mod_layers, 1);
    scan_list(mod_layers_ext, 2);
    return LayeredRomFSCacheKey{
        .program_id = program_id,
        .content_type = content_type,
        .base_romfs_size = base_size,
        .base_hash_lo = base_hash[0],
        .base_hash_hi = base_hash[1],
        .mod_fingerprint = fp,
        .mod_file_count = file_count,
        .mod_dir_count = dir_count,
    };
}

constexpr u32 LAYERED_CACHE_MAGIC = 0x4346524C; // 'LRFC'
constexpr u32 LAYERED_CACHE_VERSION = 1;

struct DiskCacheHeader {
    u32 magic = LAYERED_CACHE_MAGIC;
    u32 version = LAYERED_CACHE_VERSION;
    LayeredRomFSCacheKey key{};
    u64 header_size = 0;
    u64 metadata_size = 0;
    u64 entry_count = 0;
};

std::filesystem::path GetLayeredCachePath(const LayeredRomFSCacheKey& key) {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "layeredfs" /
           fmt::format("{:016X}_{:02X}_{:016x}_{:016x}_v1.romfscache", key.program_id,
                       key.content_type, key.mod_fingerprint, key.base_romfs_size);
}

bool LoadDiskLayeredCache(const std::filesystem::path& path, const LayeredRomFSCacheKey& key,
                          CachedLayeredRomFS& out) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) {
        return false;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        return false;
    }
    DiskCacheHeader hdr{};
    if (!in.read(reinterpret_cast<char*>(&hdr), sizeof(hdr))) {
        return false;
    }
    if (hdr.magic != LAYERED_CACHE_MAGIC || hdr.version != LAYERED_CACHE_VERSION ||
        !(hdr.key == key) || hdr.header_size != sizeof(RomFSHeader) ||
        hdr.metadata_size == 0 || hdr.metadata_size > 256ULL * 1024 * 1024 ||
        hdr.entry_count > 2000000) {
        return false;
    }
    out.header_bytes.resize(static_cast<std::size_t>(hdr.header_size));
    out.metadata_bytes.resize(static_cast<std::size_t>(hdr.metadata_size));
    if (!in.read(reinterpret_cast<char*>(out.header_bytes.data()),
                 static_cast<std::streamsize>(out.header_bytes.size())) ||
        !in.read(reinterpret_cast<char*>(out.metadata_bytes.data()),
                 static_cast<std::streamsize>(out.metadata_bytes.size()))) {
        return false;
    }
    out.entries.resize(static_cast<std::size_t>(hdr.entry_count));
    for (auto& e : out.entries) {
        u32 path_len = 0;
        u32 inline_len = 0;
        if (!in.read(reinterpret_cast<char*>(&e.packed_offset), sizeof(e.packed_offset)) ||
            !in.read(reinterpret_cast<char*>(&e.size), sizeof(e.size)) ||
            !in.read(reinterpret_cast<char*>(&e.kind), sizeof(e.kind)) ||
            !in.read(reinterpret_cast<char*>(&e.base_offset), sizeof(e.base_offset)) ||
            !in.read(reinterpret_cast<char*>(&path_len), sizeof(path_len)) ||
            !in.read(reinterpret_cast<char*>(&inline_len), sizeof(inline_len)) ||
            path_len > 4096 || inline_len > 16ULL * 1024 * 1024) {
            return false;
        }
        if (path_len > 0) {
            e.rel_path.resize(path_len);
            if (!in.read(e.rel_path.data(), path_len)) {
                return false;
            }
        }
        if (inline_len > 0) {
            e.inline_data.resize(inline_len);
            if (!in.read(reinterpret_cast<char*>(e.inline_data.data()), inline_len)) {
                return false;
            }
        }
    }
    out.cacheable = true;
    return true;
}

void SaveDiskLayeredCache(const std::filesystem::path& path, const LayeredRomFSCacheKey& key,
                          const CachedLayeredRomFS& manifest) {
    if (!manifest.cacheable) {
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) {
        return;
    }
    auto tmp_path = path;
    tmp_path += ".tmp";
    std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return;
    }
    const DiskCacheHeader hdr{
        .key = key,
        .header_size = manifest.header_bytes.size(),
        .metadata_size = manifest.metadata_bytes.size(),
        .entry_count = manifest.entries.size(),
    };
    out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    out.write(reinterpret_cast<const char*>(manifest.header_bytes.data()),
              static_cast<std::streamsize>(manifest.header_bytes.size()));
    out.write(reinterpret_cast<const char*>(manifest.metadata_bytes.data()),
              static_cast<std::streamsize>(manifest.metadata_bytes.size()));
    for (const auto& e : manifest.entries) {
        const u32 path_len = static_cast<u32>(e.rel_path.size());
        const u32 inline_len = static_cast<u32>(e.inline_data.size());
        out.write(reinterpret_cast<const char*>(&e.packed_offset), sizeof(e.packed_offset));
        out.write(reinterpret_cast<const char*>(&e.size), sizeof(e.size));
        out.write(reinterpret_cast<const char*>(&e.kind), sizeof(e.kind));
        out.write(reinterpret_cast<const char*>(&e.base_offset), sizeof(e.base_offset));
        out.write(reinterpret_cast<const char*>(&path_len), sizeof(path_len));
        out.write(reinterpret_cast<const char*>(&inline_len), sizeof(inline_len));
        if (path_len > 0) {
            out.write(e.rel_path.data(), path_len);
        }
        if (inline_len > 0) {
            out.write(reinterpret_cast<const char*>(e.inline_data.data()), inline_len);
        }
    }
    out.flush();
    const bool ok = out.good();
    out.close();
    if (!ok) {
        std::filesystem::remove(tmp_path, ec);
        return;
    }
    std::filesystem::rename(tmp_path, path, ec);
    if (ec) {
        std::filesystem::remove(path, ec);
        ec.clear();
        std::filesystem::rename(tmp_path, path, ec);
        if (ec) {
            std::filesystem::remove(tmp_path, ec);
        }
    }
}

VirtualFile ReconstructFromCachedManifest(const VirtualFile& base_romfs,
                                          const VirtualDir& mod_layered,
                                          const CachedLayeredRomFS& manifest) {
    if (manifest.header_bytes.size() != sizeof(RomFSHeader) || manifest.metadata_bytes.empty()) {
        return nullptr;
    }
    RomFSHeader hdr{};
    std::memcpy(&hdr, manifest.header_bytes.data(), sizeof(hdr));
    std::vector<std::pair<u64, VirtualFile>> out;
    out.reserve(manifest.entries.size() + 2);
    out.emplace_back(0, std::make_shared<VectorVfsFile>(manifest.header_bytes));
    for (const auto& e : manifest.entries) {
        VirtualFile src;
        if (e.kind == 0) {
            src = std::make_shared<OffsetVfsFile>(base_romfs, e.size, e.base_offset);
        } else if (e.kind == 1) {
            src = mod_layered ? mod_layered->GetFileRelative(e.rel_path) : nullptr;
            if (!src || src->GetSize() != e.size) {
                return nullptr;
            }
        } else if (e.kind == 2) {
            src = std::make_shared<VectorVfsFile>(e.inline_data);
        } else {
            return nullptr;
        }
        out.emplace_back(e.packed_offset, std::move(src));
    }
    out.emplace_back(hdr.dir_hash_table_ofs, std::make_shared<VectorVfsFile>(manifest.metadata_bytes));
    return ConcatenatedVfsFile::MakeConcatenatedFile(0, "romfs", std::move(out));
}

std::mutex s_layered_cache_mutex;
constexpr std::size_t MAX_MEMORY_LAYERED_CACHES = 8;
std::list<LayeredRomFSCacheKey> s_memory_lru;
std::unordered_map<LayeredRomFSCacheKey, std::shared_ptr<const CachedLayeredRomFS>,
                   LayeredRomFSCacheKeyHash>
    s_memory_cache;

} // namespace

VirtualFile BuildCachedLayeredRomFS(u64 program_id, u8 content_type, const VirtualFile& base_romfs,
                                    std::vector<VirtualDir> mod_layers,
                                    std::vector<VirtualDir> mod_layers_ext) {
    if (base_romfs == nullptr) {
        return nullptr;
    }
    const auto base_hash = ComputeRomFSMetadataHash(base_romfs);
    const auto mod_layered = LayeredVfsDirectory::MakeLayeredDirectory(mod_layers);

    std::optional<LayeredRomFSCacheKey> key;
    std::filesystem::path disk_path;
    if (base_hash.has_value()) {
        key = ComputeLayeredCacheKey(program_id, content_type, base_romfs->GetSize(), *base_hash,
                                     mod_layers, mod_layers_ext);
        disk_path = GetLayeredCachePath(*key);

        std::shared_ptr<const CachedLayeredRomFS> mem_hit;
        {
            std::lock_guard<std::mutex> lock(s_layered_cache_mutex);
            if (auto it = s_memory_cache.find(*key); it != s_memory_cache.end()) {
                mem_hit = it->second;
            }
        }
        if (mem_hit) {
            if (auto rebuilt = ReconstructFromCachedManifest(base_romfs, mod_layered, *mem_hit)) {
                return rebuilt;
            }
        }
        auto disk_manifest = std::make_shared<CachedLayeredRomFS>();
        if (LoadDiskLayeredCache(disk_path, *key, *disk_manifest)) {
            if (auto rebuilt = ReconstructFromCachedManifest(base_romfs, mod_layered, *disk_manifest)) {
                std::lock_guard<std::mutex> lock(s_layered_cache_mutex);
                if (s_memory_cache.size() >= MAX_MEMORY_LAYERED_CACHES && !s_memory_lru.empty()) {
                    s_memory_cache.erase(s_memory_lru.front());
                    s_memory_lru.pop_front();
                }
                if (s_memory_cache.emplace(*key, disk_manifest).second) {
                    s_memory_lru.push_back(*key);
                }
                return rebuilt;
            }
        }
    }

    const auto ext_layered = LayeredVfsDirectory::MakeLayeredDirectory(std::move(mod_layers_ext));

    auto extracted = ExtractRomFS(base_romfs);
    if (extracted == nullptr) {
        return nullptr;
    }
    mod_layers.emplace_back(std::move(extracted));
    auto layered = LayeredVfsDirectory::MakeLayeredDirectory(std::move(mod_layers));
    if (layered == nullptr && ext_layered == nullptr) {
        return nullptr;
    }

    RomFSBuildContext ctx{layered, ext_layered};
    auto manifest = std::make_shared<CachedLayeredRomFS>();
    ScopedModLayeredGuard mod_layered_guard{&mod_layered};
    auto out = ctx.BuildWithManifest(key.has_value() ? base_romfs : nullptr, ext_layered, *manifest);
    auto packed = ConcatenatedVfsFile::MakeConcatenatedFile(0, layered->GetName(), std::move(out));
    if (packed != nullptr && key.has_value() && manifest->cacheable) {
        SaveDiskLayeredCache(disk_path, *key, *manifest);
        std::lock_guard<std::mutex> lock(s_layered_cache_mutex);
        if (s_memory_cache.size() >= MAX_MEMORY_LAYERED_CACHES && !s_memory_lru.empty()) {
            s_memory_cache.erase(s_memory_lru.front());
            s_memory_lru.pop_front();
        }
        if (s_memory_cache.emplace(*key, manifest).second) {
            s_memory_lru.push_back(*key);
        }
    }
    return packed;
}

} // namespace FileSys
