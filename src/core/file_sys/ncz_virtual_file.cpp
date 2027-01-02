// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/file_sys/ncz_virtual_file.h"
#include "core/file_sys/ncz_readahead_cache.h"
#include "common/memory_detect.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/perf_bottleneck.h"
#include "common/zstd_compression.h"
#include "common/logging.h"
#include "common/fs/file.h"
#include "core/crypto/aes_util.h"
#include "core/crypto/key_manager.h"
#include "core/file_sys/fssystem/fssystem_nca_header.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <algorithm>
#include <ios>
#include <mutex>
#include <stdexcept>
#include <fmt/format.h>
#include "core/file_sys/fssystem/fssystem_utility.h"
#include "common/fs/path_util.h"
#include <vector>
#include <span>
#include <zstd.h>

namespace {
void EncryptSectionChunkCtr(const FileSys::NCZVirtualFile::NCZSection& sec, u64 nca_pos,
                            Core::Crypto::AESCipher<Core::Crypto::Key128>& cipher,
                            u8* data, std::size_t len) {
    u64 blk = nca_pos / 16;
    std::array<u8, 16> iv{};
    std::memcpy(iv.data(), sec.crypto_counter.data(), 8);
    for (std::size_t b = 0; b < 8; ++b) {
        iv[15 - b] = static_cast<u8>(blk & 0xFF);
        blk >>= 8;
    }
    cipher.SetIV(iv);
    cipher.Transcode(data, len, data, Core::Crypto::Op::Encrypt);
}

Core::Crypto::Key128 ResolveNczSectionKey(const FileSys::NCZVirtualFile::NCZSection& sec, const FileSys::NcaHeader& nca_hdr) {
    bool has_direct_key = false;
    for (u8 b : sec.crypto_key) {
        if (b != 0) {
            has_direct_key = true;
            break;
        }
    }
    if (has_direct_key) {
        Core::Crypto::Key128 key{};
        std::memcpy(key.data(), sec.crypto_key.data(), 16);
        return key;
    }

    constexpr std::array<u8, FileSys::NcaHeader::RightsIdSize> ZeroRightsId{};
    if (std::memcmp(ZeroRightsId.data(), nca_hdr.rights_id.data(), FileSys::NcaHeader::RightsIdSize) != 0) {
        u128 rights_id_u128{};
        std::memcpy(rights_id_u128.data(), nca_hdr.rights_id.data(), 16);
        auto titlekey = Core::Crypto::KeyManager::Instance().GetKey(Core::Crypto::S128KeyType::Titlekey, rights_id_u128[1], rights_id_u128[0]);
        if (titlekey == Core::Crypto::Key128{}) {
            std::memcpy(titlekey.data(), nca_hdr.rights_id.data(), 16);
        }
        return titlekey;
    } else {
        u8 key_gen = nca_hdr.GetProperKeyGeneration();
        u8 key_idx = nca_hdr.key_index;
        auto kak = Core::Crypto::KeyManager::Instance().GetKey(Core::Crypto::S128KeyType::KeyArea, key_idx, key_gen);
        Core::Crypto::Key128 key{};
        Core::Crypto::AESCipher<Core::Crypto::Key128> cipher(kak, Core::Crypto::Mode::ECB);
        cipher.Transcode(nca_hdr.encrypted_key_area.data() + FileSys::NcaHeader::DecryptionKey_AesCtr * 16, 16, key.data(), Core::Crypto::Op::Decrypt);
        return key;
    }
}

class DiskVfsFile : public FileSys::VfsFile {
public:
    DiskVfsFile(std::filesystem::path path_, std::string name_,
                std::optional<std::array<u8, 16>> embedded_key_ = std::nullopt)
        : path(std::move(path_)), name(std::move(name_)), embedded_key(embedded_key_) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        file.Open(path, Common::FS::FileAccessMode::Read, Common::FS::FileType::BinaryFile, Common::FS::FileShareFlag::ShareReadWrite);
    }

    std::string GetName() const override { return name; }
    std::string GetExtension() const override { return name.substr(name.find_last_of('.') + 1); }
    std::size_t GetSize() const override { return file.IsOpen() ? file.GetSize() : 0; }
    bool Resize(std::size_t new_size) override { return false; }
    FileSys::VirtualDir GetContainingDirectory() const override { return nullptr; }
    bool IsWritable() const override { return false; }
    bool IsReadable() const override { return file.IsOpen(); }
    bool Rename(std::string_view name_) override { return false; }
    bool IsNczFile() const override { return false; }
    bool HasDecryptedSections() const override { return false; }
    std::optional<std::array<u8, 16>> GetEmbeddedCryptoKey() const override { return embedded_key; }

    std::size_t Read(u8* data, std::size_t length, std::size_t offset) const override {
        if (!file.IsOpen()) return 0;
        std::lock_guard<std::mutex> lock(io_mutex);
        if (!file.Seek(static_cast<s64>(offset))) return 0;
        return file.ReadSpan(std::span<u8>(data, length));
    }

    std::size_t Write(const u8* data, std::size_t length, std::size_t offset) override {
        return 0;
    }

private:
    std::filesystem::path path;
    std::string name;
    std::optional<std::array<u8, 16>> embedded_key;
    mutable Common::FS::IOFile file;
    mutable std::mutex io_mutex;
};

std::shared_ptr<std::mutex> GetSolidNcaMutex(const std::string& cache_key) {
    static std::mutex s_map_mutex;
    static std::unordered_map<std::string, std::weak_ptr<std::mutex>> s_nca_mutexes;
    std::lock_guard<std::mutex> lock(s_map_mutex);
    auto& weak = s_nca_mutexes[cache_key];
    auto mtx = weak.lock();
    if (!mtx) {
        mtx = std::make_shared<std::mutex>();
        weak = mtx;
    }
    if (s_nca_mutexes.size() > 64) {
        for (auto it = s_nca_mutexes.begin(); it != s_nca_mutexes.end();) {
            it = it->second.expired() ? s_nca_mutexes.erase(it) : std::next(it);
        }
    }
    return mtx;
}

class SolidCacheLruTracker {
public:
    static SolidCacheLruTracker& Get() {
        static SolidCacheLruTracker instance;
        return instance;
    }

    void EvictIfNeeded(const std::filesystem::path& temp_dir, u64 needed_bytes) {
        constexpr u64 MAX_CACHE_BUDGET = 80ULL * 1024 * 1024 * 1024;
        constexpr u64 MIN_FREE_DISK_HEADROOM = 15ULL * 1024 * 1024 * 1024;
        std::lock_guard<std::mutex> lock(mutex);
        EnsureInitializedLocked(temp_dir);
        std::error_code ec;
        const auto space_info = std::filesystem::space(temp_dir, ec);
        const u64 avail = (!ec) ? space_info.available : 0;
        const bool space_critical = (avail > 0 && avail < needed_bytes + MIN_FREE_DISK_HEADROOM);
        if (total_bytes.load(std::memory_order_relaxed) + needed_bytes <= MAX_CACHE_BUDGET && !space_critical) {
            return;
        }
        std::vector<std::pair<std::string, Entry>> sorted(entries.begin(), entries.end());
        std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
            return a.second.mtime < b.second.mtime;
        });
        for (const auto& [key, entry] : sorted) {
            const auto cur_space = std::filesystem::space(temp_dir, ec);
            const u64 cur_avail = (!ec) ? cur_space.available : 0;
            if (total_bytes.load(std::memory_order_relaxed) + needed_bytes <= MAX_CACHE_BUDGET &&
                (cur_avail == 0 || cur_avail >= needed_bytes + MIN_FREE_DISK_HEADROOM)) {
                break;
            }
            LOG_INFO(Service_FS, "NCZ LRU Cache: Evicting {} ({:.2f} GB)",
                     entry.path.filename().string(), static_cast<double>(entry.size) / (1024.0 * 1024.0 * 1024.0));
            std::filesystem::remove(entry.path, ec);
            std::filesystem::remove(entry.marker, ec);
            const u64 prev = total_bytes.load(std::memory_order_relaxed);
            total_bytes.store(prev > entry.size ? (prev - entry.size) : 0, std::memory_order_relaxed);
            entries.erase(key);
        }
    }

    void RecordOrUpdate(const std::filesystem::path& path, const std::filesystem::path& marker,
                        u64 size, std::filesystem::file_time_type mtime) {
        std::lock_guard<std::mutex> lock(mutex);
        const std::string key = path.string();
        u64 total = total_bytes.load(std::memory_order_relaxed);
        if (auto it = entries.find(key); it != entries.end()) {
            total = (total > it->second.size) ? (total - it->second.size) : 0;
            it->second.size = size;
            it->second.mtime = mtime;
        } else {
            entries.emplace(key, Entry{path, marker, size, mtime});
        }
        total_bytes.store(total + size, std::memory_order_relaxed);
    }

private:
    struct Entry {
        std::filesystem::path path;
        std::filesystem::path marker;
        u64 size = 0;
        std::filesystem::file_time_type mtime;
    };

    void EnsureInitializedLocked(const std::filesystem::path& temp_dir) {
        if (initialized && tracked_dir == temp_dir) {
            return;
        }
        entries.clear();
        u64 sum = 0;
        std::error_code ec;
        for (const auto& dir_entry : std::filesystem::directory_iterator(temp_dir, ec)) {
            if (ec) break;
            if (!dir_entry.is_regular_file()) continue;
            const auto p = dir_entry.path();
            if (p.extension() == ".completed") continue;
            if (p.string().find(".decompressed_cache") != std::string::npos) {
                u64 sz = dir_entry.file_size(ec);
                if (ec) sz = 0;
                entries.emplace(p.string(), Entry{p, p.string() + ".completed", sz, dir_entry.last_write_time(ec)});
                sum += sz;
            }
        }
        total_bytes.store(sum, std::memory_order_relaxed);
        tracked_dir = temp_dir;
        initialized = true;
    }

    std::mutex mutex;
    bool initialized = false;
    std::filesystem::path tracked_dir;
    std::atomic<u64> total_bytes{0};
    std::unordered_map<std::string, Entry> entries;
};

class ZstdContextPool {
private:
    std::mutex mutex;
    std::vector<ZSTD_DCtx*> pool;
public:
    static ZstdContextPool& Get() {
        static ZstdContextPool instance;
        return instance;
    }

    ZSTD_DCtx* Acquire() {
        std::lock_guard<std::mutex> lock(mutex);
        if (!pool.empty()) {
            ZSTD_DCtx* ctx = pool.back();
            pool.pop_back();
            ZSTD_DCtx_reset(ctx, ZSTD_reset_session_only);
            return ctx;
        }
        return ZSTD_createDCtx();
    }

    void Release(ZSTD_DCtx* ctx) {
        if (!ctx) return;
        std::lock_guard<std::mutex> lock(mutex);
        if (pool.size() < 16) {
            pool.push_back(ctx);
        } else {
            ZSTD_freeDCtx(ctx);
        }
    }

    ~ZstdContextPool() {
        for (auto* ctx : pool) {
            ZSTD_freeDCtx(ctx);
        }
    }
};

bool DecompressZstdBlock(const u8* src, std::size_t src_size, u8* dst, std::size_t dst_size) {
    if (!src || src_size == 0 || !dst || dst_size == 0) return false;

    if (src_size == dst_size && (src_size < 4 || src[0] != 0x28 || src[1] != 0xB5 || src[2] != 0x2F || src[3] != 0xFD)) { // raw NCZ block
        std::memcpy(dst, src, dst_size);
        return true;
    }

    const bool use_ra = Settings::values.use_ncz_async_readahead.GetValue();
    auto ra_lease = use_ra ? std::optional<FileSys::NczReadAheadCache::DCtxLease>(
                                 FileSys::NczReadAheadCache::Instance().AcquireDCtx())
                           : std::nullopt;
    ZSTD_DCtx* ctx = ra_lease ? ra_lease->Get() : ZstdContextPool::Get().Acquire();
    auto release_ctx = [&] {
        if (!ra_lease) {
            ZSTD_DCtx_reset(ctx, ZSTD_reset_session_only);
            ZstdContextPool::Get().Release(ctx);
        }
    };
    if (!ctx) return false;

    unsigned long long frame_size = ZSTD_getFrameContentSize(src, src_size);
    if (frame_size != ZSTD_CONTENTSIZE_UNKNOWN && frame_size != ZSTD_CONTENTSIZE_ERROR && frame_size > dst_size) {
        std::vector<u8> temp(frame_size);
        std::size_t ret = ZSTD_decompressDCtx(ctx, temp.data(), frame_size, src, src_size);
        release_ctx();
        if (ZSTD_isError(ret)) {
            LOG_ERROR(Service_FS, "ZSTD_decompressDCtx failed: {}", ZSTD_getErrorName(ret));
            return false;
        }
        std::memcpy(dst, temp.data(), dst_size);
        return true;
    }

    std::size_t ret = ZSTD_decompressDCtx(ctx, dst, dst_size, src, src_size);
    if (ZSTD_isError(ret)) {
        // Reset context before fallback attempt
        ZSTD_DCtx_reset(ctx, ZSTD_reset_session_only);
        const std::size_t fallback_size = std::max<std::size_t>(dst_size * 2, 4 * 1024 * 1024);
        std::vector<u8> fallback_buf(fallback_size);
        std::size_t fb_ret = ZSTD_decompressDCtx(ctx, fallback_buf.data(), fallback_size, src, src_size);
        release_ctx();
        if (!ZSTD_isError(fb_ret)) {
            std::size_t to_copy = std::min<std::size_t>(dst_size, fb_ret);
            std::memcpy(dst, fallback_buf.data(), to_copy);
            if (to_copy < dst_size) {
                std::memset(dst + to_copy, 0, dst_size - to_copy);
            }
            return true;
        }
        LOG_ERROR(Service_FS, "ZSTD_decompressDCtx failed: {}", ZSTD_getErrorName(ret));
        return false;
    }

    release_ctx();
    if (ret < dst_size) {
        std::memset(dst + ret, 0, dst_size - ret);
    }
    return true;
}
}

namespace FileSys {

constexpr u64 MAGIC_NCZBLOCK = 0x4B434F4C425A434E; // 'NCZBLOCK'

NCZVirtualFile::NCZVirtualFile(VirtualFile file_)
    : file(std::move(file_)) {
    if (!file) return;


    constexpr u64 MAGIC_NCZSECTN = 0x4E544345535A434E; // 'NCZSECTN'

    u64 magic = 0;
    std::size_t offset = 0;
    file->ReadObject(&magic, 0);

    if (magic != MAGIC_NCZBLOCK && magic != MAGIC_NCZSECTN) {
        constexpr std::size_t SEARCH_START = 0x3800;
        constexpr std::size_t SEARCH_LEN = 0x1000;
        std::vector<u8> search_buf(SEARCH_LEN);
        const std::size_t read_bytes = file->Read(search_buf.data(), SEARCH_LEN, SEARCH_START);
        bool found_magic = false;

        for (std::size_t i = 0; i + sizeof(u64) <= read_bytes; ++i) {
            u64 candidate = 0;
            std::memcpy(&candidate, search_buf.data() + i, sizeof(u64));
            if (candidate == MAGIC_NCZSECTN || candidate == MAGIC_NCZBLOCK) {
                magic = candidate;
                offset = SEARCH_START + i;
                is_header_uncompressed = true;
                uncompressed_header_size = offset;
                found_magic = true;
                LOG_DEBUG(Service_FS, "Found NCZ magic {:016X} at offset 0x{:X} for {}", magic, offset, file->GetName());
                break;
            }
        }

        if (!found_magic) {
            LOG_DEBUG(Service_FS, "No NCZ magic in file {}, treating as raw NCA pass-through", file->GetName());
            decompressed_size = file->GetSize();
            is_valid = true;
            is_raw_nca = true;
            return;
        }
    } else {
        LOG_DEBUG(Service_FS, "Found NCZ magic at offset 0 for {}", file->GetName());
    }

    s64 total_section_zstd_size = 0;

    if (magic == MAGIC_NCZSECTN) {
        // is_header_uncompressed already set above if offset is 0x4000
        u64 section_count = 0;
        file->ReadObject(&section_count, offset + 8);
        u64 sections_start = offset + 16;

        constexpr u64 MaxSectionCount = 0x10000;
        if (section_count > MaxSectionCount) {
            u32 count_32 = static_cast<u32>(section_count & 0xFFFFFFFF);
            if (count_32 > 0 && count_32 <= MaxSectionCount) {
                section_count = count_32;
                sections_start = offset + 12;
            }
        }
        if (section_count == 0 || section_count > MaxSectionCount) {
            LOG_ERROR(Service_FS, "NCZ file reports an implausible section count ({})", section_count);
            return;
        }

        sections.resize(section_count);
        file->ReadBytes(sections.data(), section_count * sizeof(NCZSection), sections_start);

        s64 current_solid_offset = 0;
        section_solid_offsets.reserve(section_count);
        for (std::size_t i = 0; i < sections.size(); i++) {
            auto& sec = sections[i];
            section_solid_offsets.push_back(current_solid_offset);

            LOG_DEBUG(Service_FS, "NCZSECTN {}: Section [{}]: offset={:016X}, size={:016X}, crypto_type={}, solid_offset={:016X}", file->GetName(), i, sec.offset, sec.size, sec.crypto_type, current_solid_offset);

            // For header_uncompressed, only the portion of the section
            // after 0x4000 is in the ZSTD stream
            if (is_header_uncompressed) {
                s64 sec_end = static_cast<s64>(sec.offset) + static_cast<s64>(sec.size);
                s64 zstd_start = std::max(static_cast<s64>(sec.offset), static_cast<s64>(0x4000));
                s64 in_zstd = std::max(static_cast<s64>(0), sec_end - zstd_start);
                current_solid_offset += in_zstd;
            } else {
                current_solid_offset += sec.size;
            }
        }
        total_section_zstd_size = current_solid_offset;

        offset = sections_start + section_count * sizeof(NCZSection);

        u64 next_magic = 0;
        file->ReadObject(&next_magic, offset);

        if (next_magic == MAGIC_NCZBLOCK) {
            // Block compressed NCZ stream
        } else {
            u32 zstd_magic = 0;
            file->ReadObject(&zstd_magic, offset);

            bool zstd_found = (zstd_magic == 0xFD2FB528);
            // Always scan up to 4096 bytes for NCZBLOCK first so aligned/padded block NCZs
            // are never misclassified as solid ZSTD streams.
            {
                const std::size_t scan_len = std::min<std::size_t>(4096, file->GetSize() > offset ? (file->GetSize() - offset) : 0);
                if (scan_len >= 8) {
                    std::vector<u8> search_buffer(scan_len);
                    const std::size_t got = file->Read(search_buffer.data(), scan_len, offset);
                    for (std::size_t i = 0; i + 8 <= got; ++i) {
                        u64 m = 0;
                        std::memcpy(&m, search_buffer.data() + i, sizeof(u64));
                        if (m == MAGIC_NCZBLOCK) {
                            offset += i;
                            next_magic = MAGIC_NCZBLOCK;
                            break;
                        }
                    }
                    if (next_magic != MAGIC_NCZBLOCK && !zstd_found) {
                        for (std::size_t i = 0; i + 4 <= got; ++i) {
                            u32 zm = 0;
                            std::memcpy(&zm, search_buffer.data() + i, sizeof(u32));
                            if (zm == 0xFD2FB528) {
                                offset += i;
                                zstd_found = true;
                                break;
                            }
                        }
                    }
                }
            }

            if (next_magic != MAGIC_NCZBLOCK) {
                if (!zstd_found) {
                    LOG_ERROR(Service_FS, "Failed to find Zstd or Block magic in file {}", file->GetName());
                    return;
                }

                // It's a Solid ZSTD stream without NCZBLOCK
                is_solid_stream = true;

                decompressed_size = 0;
                for (const auto& sec : sections) {
                    u64 end = static_cast<u64>(sec.offset) + static_cast<u64>(sec.size);
                    if (end > decompressed_size) decompressed_size = end;
                }

                std::size_t compressed_size = file->GetSize() - offset;

                solid_compressed_offset = offset;
                solid_compressed_size = compressed_size;
                is_valid = true;
                LOG_INFO(Service_FS, "Successfully mapped Solid NCZSECTN stream. Virtual NCA Size: {}", decompressed_size);
                return;
            }
        }
    }

    NCZBlockHeader header{};
    file->ReadObject(&header, offset);
    header_size = offset + sizeof(NCZBlockHeader);

    packed_size = header.decompressed_size;
    block_size = 1ULL << header.block_size_exponent;

    if (!sections.empty()) {
        decompressed_size = 0;
        for (const auto& sec : sections) {
            u64 end = static_cast<u64>(sec.offset) + static_cast<u64>(sec.size);
            if (end > decompressed_size) decompressed_size = end;
        }
        if (packed_size == 0 && total_section_zstd_size > 0) {
            packed_size = total_section_zstd_size;
        }
    } else {
        decompressed_size = packed_size;
        if (is_header_uncompressed) {
            decompressed_size += 0x4000;
        }
    }

    if (!is_solid_stream && is_header_uncompressed && packed_size > 0) {
        decompressed_size = std::max<u64>(decompressed_size, packed_size + 0x4000);
    }

    is_linear_block_stream = !is_solid_stream && is_header_uncompressed && !sections.empty() &&
                             packed_size > static_cast<u64>(total_section_zstd_size) &&
                             (packed_size + 0x4000 == decompressed_size);

    std::vector<u32> compressed_sizes(header.number_of_blocks);
    file->ReadBytes(compressed_sizes.data(), compressed_sizes.size() * sizeof(u32), header_size);
    header_size += compressed_sizes.size() * sizeof(u32);

    u64 current_offset = header_size;
    blocks.reserve(header.number_of_blocks);
    for (u32 size : compressed_sizes) {
        blocks.push_back({current_offset, size});
        current_offset += size;
    }

    is_valid = true;
    LOG_DEBUG(Service_FS, "NCZBLOCK: file={}, packed_size={:X}, block_size={:X}, block_count={}, decompressed_size={:X}, is_header_uncompressed={}, sections_count={}",
                 file->GetName(), packed_size, block_size, blocks.size(), decompressed_size, is_header_uncompressed, sections.size());
}

void NCZVirtualFile::RegisterPartition(s32 fs_index, s64 virtual_offset, s64 virtual_size, s64 physical_offset, s64 physical_size) {
    std::lock_guard<std::mutex> lock(solid_mutex);
    for (const auto& part : registered_partitions) {
        if (part.fs_index == fs_index) return;
    }
    registered_partitions.push_back({fs_index, virtual_offset, virtual_size, physical_offset, physical_size});
    partitions_registered = true;
    LOG_DEBUG(Service_FS, "NCZ RegisterPartition: fs_index={}, v_offset={:016X}, v_size={:016X}, p_offset={:016X}, p_size={:016X}",
                 fs_index, virtual_offset, virtual_size, physical_offset, physical_size);
}

void NCZVirtualFile::SetDecryptedHeader(const u8* data, std::size_t size) {
    std::lock_guard<std::mutex> lock(header_mutex);
    decrypted_header.resize(size);
    std::memcpy(decrypted_header.data(), data, size);
    LOG_INFO(Service_FS, "NCZ: Cached decrypted header ({} bytes) for {}", size, GetName());
}

void NCZVirtualFile::ConfigureBlockSectionCrypto(const u8* dec_header_data, std::size_t size) {
    std::lock_guard<std::mutex> lock(header_mutex);
    if (!block_section_crypto.empty()) {
        return;
    }
    if (!is_valid || is_raw_nca || is_solid_stream || sections.empty() ||
        dec_header_data == nullptr || size < sizeof(NcaHeader) + sizeof(NcaFsHeader)) {
        return;
    }

    NcaHeader nca_hdr{};
    std::memcpy(&nca_hdr, dec_header_data, sizeof(NcaHeader));
    block_section_crypto.assign(sections.size(), {});
    for (std::size_t si = 0; si < sections.size(); ++si) {
        const auto& sec = sections[si];
        if (sec.crypto_type != 3 && sec.crypto_type != 4) {
            continue;
        }
        for (std::size_t fs_idx = 0; fs_idx < NcaHeader::FsCountMax; ++fs_idx) {
            const u64 fs_start = NcaHeader::SectorToByte(nca_hdr.fs_info[fs_idx].start_sector);
            const u64 fs_end = NcaHeader::SectorToByte(nca_hdr.fs_info[fs_idx].end_sector);
            const std::size_t fs_hdr_off = sizeof(NcaHeader) + fs_idx * sizeof(NcaFsHeader);
            if (fs_end > fs_start && sec.offset >= fs_start && sec.offset < fs_end &&
                fs_hdr_off + sizeof(NcaFsHeader) <= size) {
                NcaFsHeader fs_hdr{};
                std::memcpy(&fs_hdr, dec_header_data + fs_hdr_off, sizeof(NcaFsHeader));
                if (fs_hdr.encryption_type == NcaFsHeader::EncryptionType::None) {
                    block_section_crypto[si].needs_ctr_xor = true;
                    block_section_crypto[si].key = ResolveNczSectionKey(sec, nca_hdr);
                    LOG_INFO(Service_FS,
                             "NCZ: Section {} (off=0x{:X}, crypto_type={}) on unencrypted NCA FS {} - enabled NCZBLOCK AES-CTR XOR for {}",
                             si, sec.offset, sec.crypto_type, fs_idx, GetName());
                }
                break;
            }
        }
    }
}

NCZVirtualFile::~NCZVirtualFile() {
    if (alive_flag) alive_flag->store(false, std::memory_order_release);
    FileSys::NczReadAheadCache::Instance().ClearFile(reinterpret_cast<u64>(this));
    if (raw_io_mutex) { std::lock_guard<std::mutex> wait_io(*raw_io_mutex); }
    if (solid_out_file) {
        solid_out_file->Close();
        solid_out_file.reset();
    }
    if (solid_dctx) {
        ZstdContextPool::Get().Release(static_cast<ZSTD_DCtx*>(solid_dctx));
    }
}

std::string NCZVirtualFile::GetName() const {
    return file->GetName();
}

std::size_t NCZVirtualFile::GetSize() const {
    // Return the pre-calculated uncompressed size
    return decompressed_size;
}

bool NCZVirtualFile::Resize(std::size_t new_size) {
    return false;
}

VirtualDir NCZVirtualFile::GetContainingDirectory() const {
    return file->GetContainingDirectory();
}

bool NCZVirtualFile::IsWritable() const {
    return false;
}

bool NCZVirtualFile::IsReadable() const {
    return true;
}

std::size_t NCZVirtualFile::Read(u8* data, std::size_t length, std::size_t offset) const {
    if (!is_valid || !data || length == 0 || offset >= decompressed_size) {
        if (!is_valid) LOG_ERROR(Service_FS, "Read called on invalid NCZVirtualFile!");
        return 0;
    }

    auto SafeRead = [this](const VirtualFile& vfs_file, u8* buffer, std::size_t size, std::size_t off) -> std::size_t {
        const std::string file_path =
            vfs_file ? (!vfs_file->GetFullPath().empty() ? vfs_file->GetFullPath() : vfs_file->GetName())
                     : GetName();
        try {
            std::lock_guard<std::mutex> lock(*raw_io_mutex);
            std::size_t b_read = vfs_file->Read(buffer, size, off);
            if (b_read == 0 && size > 0) {
                LOG_ERROR(Service_FS,
                          "SafeRead: Failed to read {} bytes at {:#x} from '{}' (file truncated or storage disconnected)",
                          size, off, file_path);
                Core::RecordLoadError(fmt::format(
                    "NCZ read failed for '{}' at offset {:#x} ({} bytes)", file_path, off, size));
            } else if (b_read < size) {
                LOG_ERROR(Service_FS,
                          "SafeRead: Incomplete read from '{}'! Read {} out of {} bytes at offset {:#x}",
                          file_path, b_read, size, off);
            }
            return b_read;
        } catch (const std::ios_base::failure& e) {
            LOG_CRITICAL(Service_FS, "SafeRead: I/O error reading '{}' at {:#x} ({} bytes): {}",
                         file_path, off, size, e.what());
            Core::RecordLoadError(fmt::format(
                "NCZ I/O error in '{}' at offset {:#x}: {}", file_path, off, e.what()));
            return 0;
        } catch (const std::exception& e) {
            LOG_CRITICAL(Service_FS, "SafeRead: Exception reading '{}' at {:#x} ({} bytes): {}",
                         file_path, off, size, e.what());
            Core::RecordLoadError(fmt::format(
                "NCZ read error in '{}' at offset {:#x}: {}", file_path, off, e.what()));
            return 0;
        }
    };

    std::size_t bytes_read = 0;
    std::size_t remaining = std::min<std::size_t>(length, decompressed_size - offset);
    std::size_t current_offset = offset;

    LOG_TRACE(Service_FS, "NCZ::ReadImpl: file='{}' offset={:#x} length={} decomp_size={} is_solid={}",
              GetName(), offset, length, decompressed_size, is_solid_stream);

    while (remaining > 0) {
        if (current_offset < 0x4000) {
            std::unique_lock<std::mutex> hlock(header_mutex);
            if (!decrypted_header.empty() && current_offset < decrypted_header.size()) {
                std::size_t to_read = std::min<std::size_t>(remaining, 0x4000 - current_offset);
                std::size_t copy_len = std::min<std::size_t>(to_read, decrypted_header.size() - current_offset);
                std::memcpy(data + bytes_read, decrypted_header.data() + current_offset, copy_len);
                hlock.unlock();
                std::size_t read = copy_len;
                if (read < to_read) {
                    std::size_t extra = to_read - read;
                    std::size_t extra_read = SafeRead(file, data + bytes_read + read, extra, current_offset + read);
                    read += extra_read;
                }
                if (read == 0) break;
                bytes_read += read;
                current_offset += read;
                remaining -= read;
                continue;
            }
        }

        if (is_raw_nca) {
            std::size_t read = SafeRead(file, data + bytes_read, remaining, current_offset);
            if (read == 0) break;
            bytes_read += read;
            current_offset += read;
            remaining -= read;
            continue;
        }

        if (is_header_uncompressed && current_offset < 0x4000) {
            std::size_t to_read = std::min<std::size_t>(remaining, 0x4000 - current_offset);
            std::size_t read = 0;
            if (current_offset < uncompressed_header_size) {
                std::size_t avail = uncompressed_header_size - current_offset;
                std::size_t file_to_read = std::min(to_read, avail);
                read = SafeRead(file, data + bytes_read, file_to_read, current_offset);
                if (read < to_read) {
                    std::memset(data + bytes_read + read, 0, to_read - read);
                    read = to_read;
                }
            } else {
                std::memset(data + bytes_read, 0, to_read);
                read = to_read;
            }
            if (read == 0) break;
            bytes_read += read;
            current_offset += read;
            remaining -= read;
            continue;
        }

        std::size_t copy_size = remaining;
        u64 mapped_offset = current_offset;
        const NCZSection* active_section = nullptr;

        u64 virtual_offset_in_nca = current_offset;
        std::size_t active_section_idx = 0;

        if (!sections.empty()) {
            bool found = false;
            for (std::size_t i = 0; i < sections.size(); ++i) {
                const auto& sec = sections[i];
                u64 sec_offset = static_cast<u64>(sec.offset);
                u64 sec_size = static_cast<u64>(sec.size);
                if (virtual_offset_in_nca >= sec_offset && virtual_offset_in_nca < sec_offset + sec_size) {
                    std::size_t remaining_in_section = (sec_offset + sec_size) - virtual_offset_in_nca;
                    if (copy_size > remaining_in_section) copy_size = remaining_in_section;
                    active_section = &sec;
                    active_section_idx = i;
                    found = true;
                    break;
                }
            }
            if (active_section) {
                if (is_linear_block_stream) {
                    mapped_offset = virtual_offset_in_nca >= 0x4000 ? (virtual_offset_in_nca - 0x4000) : 0;
                } else {
                    u64 zstd_sec_start = is_header_uncompressed
                        ? std::max(static_cast<u64>(active_section->offset), static_cast<u64>(0x4000))
                        : static_cast<u64>(active_section->offset);
                    u64 offset_in_sec = virtual_offset_in_nca >= zstd_sec_start ? (virtual_offset_in_nca - zstd_sec_start) : 0;
                    mapped_offset = static_cast<u64>(section_solid_offsets[active_section_idx]) + offset_in_sec;
                }
            } else if (found) {
                // fallthrough
            } else {
                // In sparse gap between sections
                u64 next_sec_offset = static_cast<u64>(decompressed_size);
                for (const auto& sec : sections) {
                    if (static_cast<u64>(sec.offset) > virtual_offset_in_nca && static_cast<u64>(sec.offset) < next_sec_offset) {
                        next_sec_offset = static_cast<u64>(sec.offset);
                    }
                }
                if (next_sec_offset > virtual_offset_in_nca) {
                    copy_size = std::min<std::size_t>(copy_size, static_cast<std::size_t>(next_sec_offset - virtual_offset_in_nca));
                }
                if (is_linear_block_stream) {
                    mapped_offset = virtual_offset_in_nca >= 0x4000 ? (virtual_offset_in_nca - 0x4000) : 0;
                } else {
                    std::memset(data + bytes_read, 0, copy_size);
                    bytes_read += copy_size;
                    current_offset += copy_size;
                    remaining -= copy_size;
                    continue;
                }
            }
        } else {
            // For NCZ streams without NCZSECTN sections
            mapped_offset = is_header_uncompressed
                ? (virtual_offset_in_nca >= 0x4000 ? (virtual_offset_in_nca - 0x4000) : 0)
                : virtual_offset_in_nca;
        }

        if (is_solid_stream) {
            const std::size_t needed_end = static_cast<std::size_t>(virtual_offset_in_nca) + copy_size;
            std::shared_ptr<VfsFile> cached_file;
            bool cached_ready = false;
            {
                std::lock_guard<std::mutex> solid_lock(solid_mutex);
                cached_file = disk_cache_file;
                cached_ready = cached_file && (solid_decompressed || needed_end <= solid_decomp_offset);
            }
            if (cached_ready) {
                std::size_t r = cached_file->Read(data + bytes_read, copy_size, virtual_offset_in_nca);
                if (r < copy_size) {
                    std::memset(data + bytes_read + r, 0, copy_size - r);
                    r = copy_size;
                }
                bytes_read += r;
                current_offset += r;
                remaining -= r;
                continue;
            }

            // Fast in-memory prefix cache for Section 0 / ExeFS metadata reads (<= 64 MiB)
            if (!cached_file && needed_end <= SOLID_PREFIX_MAX_SIZE && EnsureSolidPrefixCached(needed_end)) {
                bool copied_from_prefix = false;
                {
                    std::lock_guard<std::mutex> solid_lock(solid_mutex);
                    if (needed_end <= solid_prefix_cached_size &&
                        needed_end <= solid_prefix_buffer.size()) {
                        std::memcpy(data + bytes_read, solid_prefix_buffer.data() + virtual_offset_in_nca, copy_size);
                        copied_from_prefix = true;
                    }
                }
                if (copied_from_prefix) {
                    bytes_read += copy_size;
                    current_offset += copy_size;
                    remaining -= copy_size;
                    continue;
                }
            }

            if (EnsureSolidDiskCacheUpTo(needed_end)) {
                std::shared_ptr<VfsFile> ready_file;
                {
                    std::lock_guard<std::mutex> solid_lock(solid_mutex);
                    ready_file = disk_cache_file;
                }
                if (ready_file) {
                    std::size_t r = ready_file->Read(data + bytes_read, copy_size, virtual_offset_in_nca);
                    if (r < copy_size) {
                        std::memset(data + bytes_read + r, 0, copy_size - r);
                        r = copy_size;
                    }
                    bytes_read += r;
                    current_offset += r;
                    remaining -= r;
                    continue;
                }
            }

            LOG_ERROR(Service_FS, "NCZ: Cannot read solid stream without valid disk cache!");
            std::memset(data + bytes_read, 0, copy_size);
            bytes_read += copy_size;
            current_offset += copy_size;
            remaining -= copy_size;
            continue;
        }

        std::size_t block_index = 0;
        std::size_t block_offset = 0;

        if (!is_solid_stream) {
            if (block_size == 0) {
                LOG_ERROR(Service_FS, "NCZ: block_size is zero in file {}!", GetName());
                break;
            }
            block_index = mapped_offset / block_size;
            block_offset = mapped_offset % block_size;
            if (block_index >= blocks.size()) {
                LOG_ERROR(Service_FS, "block_index {} out of range (blocks count: {}) for physical offset {}",
                          block_index, blocks.size(), mapped_offset);
                std::memset(data + bytes_read, 0, copy_size);
                bytes_read += copy_size;
                current_offset += copy_size;
                remaining -= copy_size;
                break;
            }
            copy_size = std::min<std::size_t>(copy_size, block_size - block_offset);
        }

        if (!is_solid_stream) {
            const auto& block = blocks[block_index];
            std::size_t expected_decompressed_size = block_size;
            if (block_index == blocks.size() - 1) {
                expected_decompressed_size = packed_size % block_size;
                if (expected_decompressed_size == 0) expected_decompressed_size = block_size;
            }

            if (block.compressed_size == expected_decompressed_size) {
                std::size_t read = SafeRead(file, data + bytes_read, copy_size, block.offset + block_offset);
                if (read < copy_size) {
                    std::memset(data + bytes_read + read, 0, copy_size - read);
                }
            } else {
#ifdef __ANDROID__
                const bool low_ram = Common::GetMemInfo().TotalPhysicalMemory > 0 && Common::GetMemInfo().TotalPhysicalMemory <= (4608ULL << 20);
                const std::size_t MAX_CACHED_BLOCKS = low_ram ? 24 : 64, MAX_CACHED_BYTES = low_ram ? (48ULL << 20) : (192ULL << 20);
#else
                constexpr std::size_t MAX_CACHED_BLOCKS = 256, MAX_CACHED_BYTES = 512ULL << 20;
#endif
                bool hit = false;
                {
                    std::unique_lock<std::mutex> cache_lock(cache_mutex);
                    if (auto map_it = block_cache_map.find(block_index);
                        map_it != block_cache_map.end() && !map_it->second->data.empty()) {
                        auto it = map_it->second;
                        block_cache.splice(block_cache.begin(), block_cache, it);
                        std::size_t available = (it->data.size() > block_offset) ? (it->data.size() - block_offset) : 0;
                        copy_size = std::min<std::size_t>(copy_size, available);
                        if (copy_size > 0) {
                            std::memcpy(data + bytes_read, it->data.data() + block_offset, copy_size);
                            hit = true;
                        }
                    }
                }

                if (!hit) {
                    const auto io_t0 = std::chrono::steady_clock::now();
                    std::vector<u8> decomp;
                    bool got_decomp = false;
                    if (Settings::values.use_ncz_async_readahead.GetValue() &&
                        FileSys::NczReadAheadCache::Instance().TryTakeBlock(
                            reinterpret_cast<u64>(this), static_cast<u32>(block_index), decomp)) {
                        got_decomp = !decomp.empty();
                    }
                    if (!got_decomp) {
                        thread_local std::vector<u8> tls_compressed;
                        tls_compressed.resize(block.compressed_size);
                        if (SafeRead(file, tls_compressed.data(), block.compressed_size, block.offset) != block.compressed_size) {
                            LOG_ERROR(Service_FS, "Failed to read compressed block {} at offset 0x{:X}", block_index, block.offset);
                            std::memset(data + bytes_read, 0, copy_size);
                            bytes_read += copy_size;
                            current_offset += copy_size;
                            remaining -= copy_size;
                            break;
                        }
                        {
                            std::unique_lock<std::mutex> cache_lock(cache_mutex);
                            while (!block_cache.empty() &&
                                   (block_cache.size() >= MAX_CACHED_BLOCKS ||
                                    block_cache_bytes >= MAX_CACHED_BYTES)) {
                                block_cache_bytes -= block_cache.back().data.size();
                                block_cache_map.erase(block_cache.back().index);
                                if (decomp.empty()) {
                                    decomp = std::move(block_cache.back().data);
                                }
                                block_cache.pop_back();
                            }
                        }
                        decomp.resize(expected_decompressed_size);
                        if (!DecompressZstdBlock(tls_compressed.data(), block.compressed_size, decomp.data(), expected_decompressed_size)) {
                            LOG_ERROR(Service_FS, "ZSTD decompression failed at block {} (size: {}, expected: {})", block_index, block.compressed_size, expected_decompressed_size);
                            std::memset(data + bytes_read, 0, copy_size);
                            bytes_read += copy_size;
                            current_offset += copy_size;
                            remaining -= copy_size;
                            break;
                        }
                    }
                    const auto io_t1 = std::chrono::steady_clock::now();
                    Core::PerfBottleneck::Instance().AddIoReadUs(static_cast<u64>(
                        std::chrono::duration_cast<std::chrono::microseconds>(io_t1 - io_t0).count()));
                    if (Settings::values.use_ncz_async_readahead.GetValue() &&
                        block_index + 1 < blocks.size()) {
                        const u64 fid = reinterpret_cast<u64>(this);
                        for (size_t pf = 1; pf <= 2 && block_index + pf < blocks.size(); ++pf) {
                            const u32 pf_idx = static_cast<u32>(block_index + pf);
                            { std::unique_lock<std::mutex> cl(cache_mutex); if (block_cache_map.contains(pf_idx)) continue; }
                            const auto pf_blk = blocks[pf_idx];
                            const size_t pf_exp = std::min<size_t>(block_size, decompressed_size - (static_cast<size_t>(pf_idx) * block_size));
                            FileSys::NczReadAheadCache::Instance().PrefetchBlock(
                                fid, pf_idx, [f = this->file, io_mtx = this->raw_io_mutex, alive = this->alive_flag, pf_blk, pf_exp]() -> std::vector<u8> {
                                    if (!alive || !io_mtx || !f || !alive->load(std::memory_order_acquire)) return {};
                                    try {
                                        std::vector<u8> comp(pf_blk.compressed_size);
                                        {
                                            std::lock_guard<std::mutex> io_lock(*io_mtx);
                                            if (!alive->load(std::memory_order_acquire) ||
                                                f->Read(comp.data(), pf_blk.compressed_size, pf_blk.offset) != pf_blk.compressed_size) return {};
                                        }
                                        std::vector<u8> out(pf_exp);
                                        return DecompressZstdBlock(comp.data(), comp.size(), out.data(), pf_exp) ? out : std::vector<u8>{};
                                    } catch (const std::exception&) {
                                        return {};
                                    }
                                });
                        }
                    }

                    std::size_t available = (decomp.size() > block_offset) ? (decomp.size() - block_offset) : 0;
                    copy_size = std::min<std::size_t>(copy_size, available);
                    if (copy_size > 0) {
                        std::memcpy(data + bytes_read, decomp.data() + block_offset, copy_size);
                    }

                    {
                        std::unique_lock<std::mutex> cache_lock(cache_mutex);
                        const std::size_t new_entry_bytes = decomp.size();
                        if (auto existing = block_cache_map.find(block_index); existing != block_cache_map.end()) {
                            block_cache_bytes -= existing->second->data.size();
                            existing->second->data = std::move(decomp);
                            block_cache_bytes += new_entry_bytes;
                            block_cache.splice(block_cache.begin(), block_cache, existing->second);
                        } else {
                            while (!block_cache.empty() &&
                                   (block_cache.size() >= MAX_CACHED_BLOCKS ||
                                    block_cache_bytes + new_entry_bytes > MAX_CACHED_BYTES)) {
                                block_cache_bytes -= block_cache.back().data.size();
                                block_cache_map.erase(block_cache.back().index);
                                block_cache.pop_back();
                            }
                            block_cache_bytes += new_entry_bytes;
                            block_cache.push_front(BlockCacheEntry{block_index, std::move(decomp)});
                            block_cache_map.emplace(block_index, block_cache.begin());
                        }
                        last_accessed_block = block_index;
                    }
                }
            }
        }

        if (!is_solid_stream && copy_size > 0 && active_section != nullptr) {
            bool apply_xor = false;
            std::array<u8, 16> xor_key{};
            {
                std::lock_guard<std::mutex> hlock(header_mutex);
                if (active_section_idx < block_section_crypto.size() &&
                    block_section_crypto[active_section_idx].needs_ctr_xor) {
                    apply_xor = true;
                    xor_key = block_section_crypto[active_section_idx].key;
                }
            }
            if (apply_xor) {
                const u64 head_skip = virtual_offset_in_nca & 0xFULL;
                const u64 aligned_off = virtual_offset_in_nca - head_skip;
                const std::size_t aligned_len = static_cast<std::size_t>(((head_skip + copy_size + 15ULL) & ~0xFULL));
                thread_local std::vector<u8> ctr_buf;
                if (ctr_buf.size() < aligned_len) {
                    ctr_buf.resize(aligned_len);
                }
                if (head_skip > 0) {
                    std::memset(ctr_buf.data(), 0, static_cast<std::size_t>(head_skip));
                }
                std::memcpy(ctr_buf.data() + head_skip, data + bytes_read, copy_size);
                const std::size_t tail_off = static_cast<std::size_t>(head_skip) + copy_size;
                if (tail_off < aligned_len) {
                    std::memset(ctr_buf.data() + tail_off, 0, aligned_len - tail_off);
                }

                u64 ctr_idx = aligned_off >> 4;
                std::array<u8, 16> iv{};
                std::memcpy(iv.data(), active_section->crypto_counter.data(), 8);
                for (std::size_t b = 0; b < 8; ++b) {
                    iv[15 - b] = static_cast<u8>(ctr_idx & 0xFF);
                    ctr_idx >>= 8;
                }

                thread_local std::array<u8, 16> tls_ctr_key{};
                thread_local std::unique_ptr<Core::Crypto::AESCipher<Core::Crypto::Key128>>
                    tls_ctr_cipher;
                if (!tls_ctr_cipher || tls_ctr_key != xor_key) {
                    tls_ctr_cipher =
                        std::make_unique<Core::Crypto::AESCipher<Core::Crypto::Key128>>(
                            xor_key, Core::Crypto::Mode::CTR);
                    tls_ctr_key = xor_key;
                }
                tls_ctr_cipher->SetIV(iv);
                tls_ctr_cipher->Transcode(ctr_buf.data(), aligned_len, ctr_buf.data(),
                                          Core::Crypto::Op::Decrypt);
                std::memcpy(data + bytes_read, ctr_buf.data() + head_skip, copy_size);
            }
        }

        if (copy_size == 0) {
            std::memset(data + bytes_read, 0, remaining);
            bytes_read += remaining;
            break;
        }

        bytes_read += copy_size;
        current_offset += copy_size;
        remaining -= copy_size;
    }

    return bytes_read;
}

std::size_t NCZVirtualFile::Write(const u8* data, std::size_t length, std::size_t offset) {
    return 0;
}

bool NCZVirtualFile::HasDecryptedSections() const {
    // Only Block-streamed NCZ (NCZBLOCK) returns pre-decrypted plaintext memory blocks.
    // Solid streams (NCZSECTN) are decompressed and re-encrypted back into standard encrypted NCA format on disk.
    return is_valid && !is_raw_nca && !is_solid_stream;
}

std::optional<std::array<u8, 16>> NCZVirtualFile::GetEmbeddedCryptoKey() const {
    for (const auto& sec : sections) {
        if (sec.crypto_type == 3 || sec.crypto_type == 4) {
            constexpr std::array<u8, 16> zero{};
            if (sec.crypto_key != zero) {
                return sec.crypto_key;
            }
        }
    }
    return std::nullopt;
}

bool NCZVirtualFile::Rename(std::string_view name) {
    return file->Rename(name);
}

bool NCZVirtualFile::EnsureSolidPrefixCached(std::size_t needed_end) const {
    if (!is_solid_stream || solid_decompressed) {
        return false;
    }

    std::lock_guard<std::mutex> lock(solid_mutex);

    if (solid_prefix_cached_size >= needed_end) {
        return true;
    }

    if (needed_end > SOLID_PREFIX_MAX_SIZE) {
        return false;
    }

    // Determine target size: cache Section 0 completely (up to 64 MiB)
    std::size_t target_size = SOLID_PREFIX_MAX_SIZE;
    if (!sections.empty()) {
        u64 sec0_end = static_cast<u64>(sections[0].offset) + static_cast<u64>(sections[0].size);
        target_size = std::min<std::size_t>(SOLID_PREFIX_MAX_SIZE, static_cast<std::size_t>(sec0_end));
    }
    target_size = std::max<std::size_t>(target_size, needed_end);
    target_size = std::min<std::size_t>(target_size, decompressed_size);

    if (solid_prefix_cached_size >= target_size) {
        return true;
    }

    // Ensure 0x4000 header in solid_prefix_buffer
    if (solid_prefix_buffer.empty()) {
        solid_prefix_buffer.resize(0x4000, 0);
        {
            std::unique_lock<std::mutex> hlock(header_mutex);
            if (!decrypted_header.empty()) {
                std::memcpy(solid_prefix_buffer.data(), decrypted_header.data(),
                            std::min(solid_prefix_buffer.size(), decrypted_header.size()));
            } else {
                const std::string file_path =
                    !file->GetFullPath().empty() ? file->GetFullPath() : file->GetName();
                try {
                    std::lock_guard<std::mutex> rlock(*raw_io_mutex);
                    const std::size_t read_hdr = file->Read(solid_prefix_buffer.data(), 0x4000, 0);
                    if (read_hdr < 0x4000) {
                        LOG_ERROR(Service_FS,
                                  "NCZ: Truncated NCA header in '{}' ({} of {} bytes)",
                                  file_path, read_hdr, 0x4000);
                        Core::RecordLoadError(fmt::format(
                            "Corrupted NCZ header in '{}' ({} of 16384 bytes)", file_path, read_hdr));
                        solid_prefix_buffer.clear();
                        return false;
                    }
                } catch (const std::ios_base::failure& e) {
                    LOG_ERROR(Service_FS, "NCZ: I/O error reading NCA header from '{}': {}",
                              file_path, e.what());
                    Core::RecordLoadError(fmt::format(
                        "NCZ header I/O error in '{}': {}", file_path, e.what()));
                    solid_prefix_buffer.clear();
                    return false;
                } catch (const std::exception& e) {
                    LOG_ERROR(Service_FS, "NCZ: Exception reading NCA header from '{}': {}",
                              file_path, e.what());
                    Core::RecordLoadError(fmt::format(
                        "NCZ header error in '{}': {}", file_path, e.what()));
                    solid_prefix_buffer.clear();
                    return false;
                }
            }
        }
        solid_prefix_cached_size = 0x4000;
    }

    if (solid_prefix_cached_size >= target_size) {
        return true;
    }

    NcaHeader nca_hdr{};
    std::memcpy(&nca_hdr, solid_prefix_buffer.data(), sizeof(NcaHeader));

    struct PooledZstdDeleter {
        void operator()(ZSTD_DCtx* ctx) const { ZstdContextPool::Get().Release(ctx); }
    };
    std::unique_ptr<ZSTD_DCtx, PooledZstdDeleter> dctx(ZstdContextPool::Get().Acquire());
    if (!dctx) {
        return false;
    }

    std::size_t comp_offset = solid_compressed_offset;
    std::size_t remaining_comp = solid_compressed_size;
    thread_local std::vector<u8> comp_chunk(2 * 1024 * 1024);
    std::size_t carry_over = 0;
    std::size_t section_idx = 0;
    u64 section_pos = 0;
    u64 section_rem = 0;
    if (!AdvanceSolidStream(dctx.get(), comp_offset, remaining_comp, comp_chunk, carry_over,
                            solid_prefix_cached_size, section_idx, section_pos, section_rem,
                            &nca_hdr, nullptr, &solid_prefix_buffer, target_size)) {
        return false;
    }

    LOG_DEBUG(Service_FS, "EnsureSolidPrefixCached: Cached {} KB in memory for {}",
              solid_prefix_cached_size / 1024, GetName());
    return solid_prefix_cached_size >= needed_end;
}

bool NCZVirtualFile::AdvanceSolidStream(void* dctx, std::size_t& comp_offset, std::size_t& remaining_comp,
                                          std::vector<u8>& comp_chunk, std::size_t& carry_over,
                                          std::size_t& decomp_offset, std::size_t& section_idx,
                                          u64& section_pos, u64& section_rem, const void* nca_hdr_ptr,
                                          Common::FS::IOFile* out_file, std::vector<u8>* out_mem,
                                          std::size_t target_end) const {
    const auto& nca_hdr = *reinterpret_cast<const NcaHeader*>(nca_hdr_ptr);
    thread_local std::vector<u8> decomp_buf(4 * 1024 * 1024);

    while (section_idx < sections.size() && decomp_offset < target_end) {
        const auto& sec = sections[section_idx];
        if (section_rem == 0) {
            const u64 zstd_start = is_header_uncompressed ? std::max<u64>(sec.offset, 0x4000) : sec.offset;
            const u64 sec_end = sec.offset + sec.size;
            if (sec_end <= zstd_start) {
                ++section_idx;
                continue;
            }
            if (zstd_start >= target_end) {
                decomp_offset = target_end;
                break;
            }
            section_pos = zstd_start;
            section_rem = sec_end - zstd_start;
            if (out_file != nullptr && !out_file->Seek(static_cast<s64>(section_pos))) {
                return false;
            }
        }

        const bool needs_re_encrypt = (sec.crypto_type == 3 || sec.crypto_type == 4);
        std::optional<Core::Crypto::AESCipher<Core::Crypto::Key128>> section_cipher;
        if (needs_re_encrypt) {
            section_cipher.emplace(ResolveNczSectionKey(sec, nca_hdr), Core::Crypto::Mode::CTR);
        }

        while (section_rem > 0 && section_pos < target_end) {
            const std::size_t to_read = std::min<std::size_t>(comp_chunk.size() - carry_over, remaining_comp);
            if (to_read > 0) {
                std::size_t r = 0;
                { std::lock_guard<std::mutex> rlock(*raw_io_mutex); r = file->Read(comp_chunk.data() + carry_over, to_read, comp_offset); }
                if (r == 0) { remaining_comp = 0; return false; } // Truncated/EOF stream: avoid hang and .completed write
                comp_offset += r; remaining_comp -= r; carry_over += r;
            }

            const std::size_t max_out = std::min<std::size_t>({
                decomp_buf.size(),
                static_cast<std::size_t>(section_rem),
                static_cast<std::size_t>(target_end - section_pos),
            });
            ZSTD_inBuffer input{comp_chunk.data(), carry_over, 0};
            ZSTD_outBuffer output{decomp_buf.data(), max_out, 0};
            const std::size_t ret = ZSTD_decompressStream(static_cast<ZSTD_DCtx*>(dctx), &output, &input);
            if (ZSTD_isError(ret)) {
                LOG_ERROR(Service_FS, "Solid NCZ ZSTD Error: {}", ZSTD_getErrorName(ret));
                return false;
            }

            if (output.pos > 0) {
                if (needs_re_encrypt) {
                    EncryptSectionChunkCtr(sec, section_pos, *section_cipher, decomp_buf.data(), output.pos);
                }
                if (out_file != nullptr) {
                    (void)out_file->WriteSpan(std::span<const u8>(decomp_buf.data(), output.pos));
                }
                if (out_mem != nullptr) {
                    if (out_mem->size() < section_pos + output.pos) {
                        out_mem->resize(section_pos + output.pos);
                    }
                    std::memcpy(out_mem->data() + section_pos, decomp_buf.data(), output.pos);
                }
                section_rem -= output.pos;
                section_pos += output.pos;
                decomp_offset = std::max<std::size_t>(decomp_offset, section_pos);
            }

            if (input.pos > 0) {
                carry_over -= input.pos;
                if (carry_over > 0) {
                    std::memmove(comp_chunk.data(), comp_chunk.data() + input.pos, carry_over);
                }
            }
            if (input.pos == 0 && output.pos == 0 && to_read == 0) {
                section_rem = 0;
                break;
            }
        }

        if (section_rem == 0) {
            ++section_idx;
        }
    }
    return true;
}

bool NCZVirtualFile::EnsureSolidDiskCacheUpTo(std::size_t needed_end) const {
    if (!is_solid_stream) {
        return false;
    }
    const auto nca_mutex = GetSolidNcaMutex(GetName());
    std::lock_guard<std::mutex> nca_lock(*nca_mutex);
    std::lock_guard<std::mutex> solid_lock(solid_mutex);
    if (disk_cache_file && (solid_decompressed || needed_end <= solid_decomp_offset)) {
        return true;
    }

    std::error_code ec;
    const std::filesystem::path temp_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir);
    if (solid_cache_path.empty()) {
        std::filesystem::create_directories(temp_dir, ec);
        solid_cache_path = temp_dir / (GetName() + ".v3.decompressed_cache");
    }
    const std::filesystem::path completed_path = solid_cache_path.string() + ".completed";

    if (!disk_cache_checked) {
        disk_cache_checked = true;
        if (std::filesystem::exists(solid_cache_path, ec) &&
            std::filesystem::file_size(solid_cache_path, ec) >= decompressed_size &&
            std::filesystem::exists(completed_path, ec)) {
            const auto now = std::filesystem::file_time_type::clock::now();
            std::filesystem::last_write_time(solid_cache_path, now, ec);
            SolidCacheLruTracker::Get().RecordOrUpdate(solid_cache_path, completed_path, decompressed_size, now);
            disk_cache_file = std::make_shared<DiskVfsFile>(solid_cache_path, GetName(), GetEmbeddedCryptoKey());
            solid_decompressed = true;
            solid_decomp_offset = decompressed_size;
            return true;
        }
    }

    if (!solid_out_file) {
        SolidCacheLruTracker::Get().EvictIfNeeded(temp_dir, decompressed_size);
        // S2-CORE-32: Guard against disk exhaustion on 20-70 GB Switch 2 solid NCZs.
        const auto sp = std::filesystem::space(temp_dir, ec);
        if (!ec && sp.available < decompressed_size + (256ULL << 20)) {
            LOG_ERROR(Loader, "NCZVirtualFile '{}': insufficient cache space ({} MiB free < {} MiB needed)",
                      GetName(), sp.available >> 20, decompressed_size >> 20);
            return false;
        }
        std::filesystem::remove(solid_cache_path, ec);
        std::filesystem::remove(completed_path, ec);
        solid_out_file = std::make_shared<Common::FS::IOFile>(
            solid_cache_path, Common::FS::FileAccessMode::Write,
            Common::FS::FileType::BinaryFile, Common::FS::FileShareFlag::ShareReadWrite);
        if (!solid_out_file->IsOpen()) {
            solid_out_file.reset();
            return false;
        }

        solid_header_cache.resize(0x4000, 0);
        {
            std::lock_guard<std::mutex> hlock(header_mutex);
            if (!decrypted_header.empty()) {
                std::memcpy(solid_header_cache.data(), decrypted_header.data(),
                            std::min(solid_header_cache.size(), decrypted_header.size()));
            } else {
                std::lock_guard<std::mutex> rlock(*raw_io_mutex);
                if (file->Read(solid_header_cache.data(), 0x4000, 0) < 0x4000) {
                    solid_out_file->Close();
                    solid_out_file.reset();
                    return false;
                }
            }
        }
        (void)solid_out_file->Seek(0);
        (void)solid_out_file->WriteSpan(std::span<const u8>(solid_header_cache));
        solid_out_file->Flush();
        solid_decomp_offset = 0x4000;
        solid_dctx = ZstdContextPool::Get().Acquire();
        if (!solid_dctx) {
            solid_out_file->Close();
            solid_out_file.reset();
            return false;
        }
        solid_comp_offset = solid_compressed_offset;
        solid_remaining_comp = solid_compressed_size;
        solid_comp_chunk.resize(4 * 1024 * 1024);
        solid_carry_over = 0;
        solid_section_idx = 0;
        solid_section_pos = 0;
        solid_section_rem = 0;
        disk_cache_file = std::make_shared<DiskVfsFile>(solid_cache_path, GetName(), GetEmbeddedCryptoKey());
        std::vector<u8>().swap(solid_prefix_buffer);
        solid_prefix_cached_size = 0;
    }

    constexpr std::size_t PROGRESSIVE_CHUNK = 32ULL * 1024 * 1024;
    const std::size_t target_end = std::min<std::size_t>(
        decompressed_size, ((needed_end + PROGRESSIVE_CHUNK - 1) / PROGRESSIVE_CHUNK) * PROGRESSIVE_CHUNK);

    NcaHeader nca_hdr{};
    std::memcpy(&nca_hdr, solid_header_cache.data(), sizeof(NcaHeader));
    if (!AdvanceSolidStream(solid_dctx, solid_comp_offset, solid_remaining_comp, solid_comp_chunk,
                            solid_carry_over, solid_decomp_offset, solid_section_idx,
                            solid_section_pos, solid_section_rem, &nca_hdr, solid_out_file.get(),
                            nullptr, target_end)) {
        return false;
    }

    solid_out_file->Flush();
    const auto now = std::filesystem::file_time_type::clock::now();
    if (solid_section_idx >= sections.size()) {
        solid_out_file->Close();
        solid_out_file.reset();
        if (decompressed_size > 0) {
            std::filesystem::resize_file(solid_cache_path, decompressed_size, ec);
        }
        if (std::FILE* marker = std::fopen(completed_path.string().c_str(), "w")) {
            std::fclose(marker);
        }
        ZstdContextPool::Get().Release(static_cast<ZSTD_DCtx*>(solid_dctx));
        solid_dctx = nullptr;
        std::vector<u8>().swap(solid_comp_chunk);
        solid_decompressed = true;
        solid_decomp_offset = decompressed_size;
        SolidCacheLruTracker::Get().RecordOrUpdate(solid_cache_path, completed_path, decompressed_size, now);
    } else {
        SolidCacheLruTracker::Get().RecordOrUpdate(solid_cache_path, completed_path, solid_decomp_offset, now);
    }
    return true;
}

bool NCZVirtualFile::DecompressSolidTo(const std::filesystem::path& dest_path) const {
    if (!is_solid_stream) return false;

    std::error_code ec;
    std::filesystem::remove(dest_path, ec);

    Common::FS::IOFile out_file(dest_path, Common::FS::FileAccessMode::Write, Common::FS::FileType::BinaryFile);
    if (!out_file.IsOpen()) {
        LOG_ERROR(Service_FS, "DecompressSolidTo: Failed to open destination file {}", dest_path.string());
        return false;
    }

    struct SolidPooledZstdDeleter {
        void operator()(ZSTD_DCtx* ctx) const { ZstdContextPool::Get().Release(ctx); }
    };
    std::unique_ptr<ZSTD_DCtx, SolidPooledZstdDeleter> dctx(ZstdContextPool::Get().Acquire());
    if (!dctx) return false;

    std::vector<u8> header_data(0x4000, 0);
    if (!decrypted_header.empty()) {
        std::memcpy(header_data.data(), decrypted_header.data(), std::min(header_data.size(), decrypted_header.size()));
    } else {
        std::lock_guard<std::mutex> rlock(*raw_io_mutex);
        if (file->Read(header_data.data(), 0x4000, 0) < 0x4000) {
            return false;
        }
    }
    if (out_file.Seek(0)) {
        (void)out_file.WriteSpan(std::span<const u8>(header_data));
    }

    NcaHeader nca_hdr{};
    std::memcpy(&nca_hdr, header_data.data(), sizeof(NcaHeader));
    std::size_t comp_offset = solid_compressed_offset;
    std::size_t remaining_comp = solid_compressed_size;
    std::vector<u8> comp_chunk(16 * 1024 * 1024);
    std::size_t carry_over = 0;
    std::size_t decomp_offset = 0x4000;
    std::size_t section_idx = 0;
    u64 section_pos = 0;
    u64 section_rem = 0;

    if (!AdvanceSolidStream(dctx.get(), comp_offset, remaining_comp, comp_chunk, carry_over,
                            decomp_offset, section_idx, section_pos, section_rem, &nca_hdr,
                            &out_file, nullptr, decompressed_size)) {
        return false;
    }

    out_file.Flush();
    out_file.Close();
    if (decompressed_size > 0) {
        std::filesystem::resize_file(dest_path, decompressed_size, ec);
    }
    LOG_INFO(Service_FS, "DecompressSolidTo: Finished {} ({} bytes)", dest_path.string(), decompressed_size);
    return true;
}

} // namespace FileSys
