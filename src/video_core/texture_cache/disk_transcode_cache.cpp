// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "video_core/texture_cache/disk_transcode_cache.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <system_error>

#include <fmt/format.h>
#include <zlib.h>

#include "common/cityhash.h"
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/memory_detect.h"
#include "common/settings.h"
#include "common/thread.h"

namespace VideoCommon {
namespace {
constexpr u32 CACHE_MAGIC = 0x43545453U; // "STTC"
constexpr u32 CACHE_VERSION = 1U;
constexpr size_t MAX_PENDING_WRITES = 64U;
} // namespace

DiskTranscodeCache& DiskTranscodeCache::Instance() noexcept {
    static DiskTranscodeCache instance;
    return instance;
}

DiskTranscodeCache::DiskTranscodeCache()
    : worker([this](std::stop_token token) { WorkerLoop(token); }) {}

DiskTranscodeCache::~DiskTranscodeCache() {
    stopping.store(true, std::memory_order_release);
    worker.request_stop();
    cv.notify_all();
    if (worker.joinable()) {
        worker.join();
    }
}

u64 DiskTranscodeCache::ComputeKey(u64 title_id, u32 format_id, u32 width, u32 height,
                                   u32 layers, std::span<const u8> input) const noexcept {
    const u64 data_hash = Common::CityHash64(reinterpret_cast<const char*>(input.data()),
                                             input.size());
    const u64 meta = title_id ^ (static_cast<u64>(format_id) << 32) ^
                     (static_cast<u64>(width) << 16) ^ static_cast<u64>(height) ^
                     (static_cast<u64>(layers) << 48);
    return data_hash ^ (meta * 0x9E3779B97F4A7C15ULL);
}

std::filesystem::path DiskTranscodeCache::EntryPath(u64 title_id, u64 key) const {
    const auto base = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) /
                      "transcoded_textures" / fmt::format("{:016x}", title_id);
    return base / fmt::format("{:016x}.sttc", key);
}

u64 DiskTranscodeCache::MaxCacheBytes() const noexcept {
    const u64 ram = Common::GetMemInfo().TotalPhysicalMemory;
    return (ram > 0 && ram <= (4608ULL * 1024ULL * 1024ULL))
               ? (128ULL * 1024ULL * 1024ULL)
               : (512ULL * 1024ULL * 1024ULL);
}

bool DiskTranscodeCache::TryLoad(u64 title_id, u64 key, std::span<u8> output) const {
    if (!Settings::values.use_disk_transcode_cache.GetValue() || output.empty() || title_id == 0) {
        return false;
    }
    const auto path = EntryPath(title_id, key);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) {
        return false;
    }
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        return false;
    }
    EntryHeader hdr{};
    ifs.read(reinterpret_cast<char*>(&hdr), sizeof(hdr));
    if (!ifs || hdr.magic != CACHE_MAGIC || hdr.version != CACHE_VERSION ||
        hdr.payload_size != output.size()) {
        return false;
    }
    ifs.read(reinterpret_cast<char*>(output.data()), static_cast<std::streamsize>(output.size()));
    if (!ifs) {
        return false;
    }
    const u32 crc = static_cast<u32>(
        crc32(crc32(0L, Z_NULL, 0), output.data(), static_cast<uInt>(output.size())));
    if (crc != hdr.crc32) {
        return false;
    }
    const_cast<DiskTranscodeCache*>(this)->cache_hits.fetch_add(1U, std::memory_order_relaxed);
    return true;
}

void DiskTranscodeCache::StoreAsync(u64 title_id, u64 key, std::span<const u8> data) {
    if (!Settings::values.use_disk_transcode_cache.GetValue() || data.empty() || title_id == 0 ||
        stopping.load(std::memory_order_acquire) || data.size() > (64ULL * 1024ULL * 1024ULL)) {
        return;
    }
    std::scoped_lock lock{mutex};
    if (pending.size() >= MAX_PENDING_WRITES) {
        return;
    }
    WriteJob job{};
    job.title_id = title_id;
    job.key = key;
    job.bytes.assign(data.begin(), data.end());
    pending.push_back(std::move(job));
    cv.notify_one();
}

void DiskTranscodeCache::FlushPending() {
    std::unique_lock lock{mutex};
    cv.wait(lock, [this] { return pending.empty() || stopping.load(std::memory_order_acquire); });
}

void DiskTranscodeCache::EvictIfNeeded(const std::filesystem::path& dir) {
    std::error_code ec;
    struct FileRec {
        std::filesystem::path path;
        std::filesystem::file_time_type mtime;
        u64 size;
    };
    std::vector<FileRec> files;
    u64 total = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec) || entry.path().extension() != ".sttc") {
            continue;
        }
        const u64 sz = entry.file_size(ec);
        total += sz;
        files.push_back(FileRec{entry.path(), entry.last_write_time(ec), sz});
    }
    const u64 limit = MaxCacheBytes();
    if (total <= limit) {
        return;
    }
    std::sort(files.begin(), files.end(),
              [](const FileRec& a, const FileRec& b) { return a.mtime < b.mtime; });
    for (const auto& rec : files) {
        if (total <= limit * 3ULL / 4ULL) {
            break;
        }
        std::filesystem::remove(rec.path, ec);
        total = total > rec.size ? (total - rec.size) : 0;
    }
}

void DiskTranscodeCache::WorkerLoop(std::stop_token token) {
    Common::SetCurrentThreadName("DiskTranscode");
    Common::SetCurrentThreadToEfficiencyCores();
    u32 writes_since_evict = 0;
    while (!token.stop_requested()) {
        WriteJob job;
        {
            std::unique_lock lock{mutex};
            cv.wait(lock, token, [this] { return !pending.empty(); });
            if (token.stop_requested() && pending.empty()) {
                return;
            }
            if (pending.empty()) {
                continue;
            }
            job = std::move(pending.front());
            pending.pop_front();
        }
        const auto path = EntryPath(job.title_id, job.key);
        const auto dir = path.parent_path();
        void(Common::FS::CreateDirs(dir));
        auto tmp = path;
        tmp += ".tmp";
        EntryHeader hdr{
            .magic = CACHE_MAGIC,
            .version = CACHE_VERSION,
            .crc32 = static_cast<u32>(
                crc32(crc32(0L, Z_NULL, 0), job.bytes.data(), static_cast<uInt>(job.bytes.size()))),
            .payload_size = static_cast<u32>(job.bytes.size()),
        };
        std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
        if (ofs.is_open()) {
            ofs.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
            ofs.write(reinterpret_cast<const char*>(job.bytes.data()),
                      static_cast<std::streamsize>(job.bytes.size()));
            ofs.flush();
            ofs.close();
            std::error_code ec;
            std::filesystem::rename(tmp, path, ec);
            if (ec) {
                std::filesystem::remove(path, ec);
                ec.clear();
                std::filesystem::rename(tmp, path, ec);
            }
            if (ec) {
                std::filesystem::remove(tmp, ec);
            } else {
                cache_stores.fetch_add(1U, std::memory_order_relaxed);
                if (++writes_since_evict >= 64U) {
                    writes_since_evict = 0;
                    EvictIfNeeded(dir);
                }
            }
        }
        if (pending.empty()) {
            cv.notify_all();
        }
    }
}

} // namespace VideoCommon
