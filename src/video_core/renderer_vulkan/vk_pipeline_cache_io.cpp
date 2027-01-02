// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "video_core/renderer_vulkan/vk_pipeline_cache_io.h"
#include <algorithm>

#include <fstream>
#include <system_error>

#include "common/fs/fs.h"
#include "common/logging.h"
#include "common/thread.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace Vulkan {

MappedFileView::~MappedFileView() {
    Close();
}

bool MappedFileView::Open(const std::filesystem::path& path) noexcept {
    Close();
#ifdef _WIN32
    HANDLE hfile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                               OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (hfile == INVALID_HANDLE_VALUE) {
        return false;
    }
    LARGE_INTEGER fsize{};
    constexpr LONGLONG kMaxMappedCacheBytes = 512LL * 1024LL * 1024LL;
    if (!GetFileSizeEx(hfile, &fsize) || fsize.QuadPart <= 0 ||
        fsize.QuadPart > kMaxMappedCacheBytes) {
        CloseHandle(hfile);
        return false;
    }
    HANDLE hmap = CreateFileMappingW(hfile, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!hmap) {
        CloseHandle(hfile);
        return false;
    }
    void* view = MapViewOfFile(hmap, FILE_MAP_READ, 0, 0, 0);
    if (!view) {
        CloseHandle(hmap);
        CloseHandle(hfile);
        return false;
    }
    file_handle = hfile;
    map_handle = hmap;
    data = static_cast<const u8*>(view);
    size = static_cast<size_t>(fsize.QuadPart);
    return true;
#else
    const int opened = ::open(path.c_str(), O_RDONLY);
    if (opened < 0) {
        return false;
    }
    struct stat st{};
    constexpr off_t kMaxMappedCacheBytes = 512LL * 1024LL * 1024LL;
    if (::fstat(opened, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 ||
        st.st_size > kMaxMappedCacheBytes) {
        ::close(opened);
        return false;
    }
    void* view = ::mmap(nullptr, static_cast<size_t>(st.st_size), PROT_READ, MAP_PRIVATE, opened, 0);
    if (view == MAP_FAILED) {
        ::close(opened);
        return false;
    }
    (void)::madvise(view, static_cast<size_t>(st.st_size), MADV_SEQUENTIAL);
#ifdef MADV_WILLNEED
    (void)::madvise(view, static_cast<size_t>(st.st_size), MADV_WILLNEED);
#endif
    fd = opened;
    data = static_cast<const u8*>(view);
    size = static_cast<size_t>(st.st_size);
    return true;
#endif
}

void MappedFileView::Close() noexcept {
#ifdef _WIN32
    if (data) {
        UnmapViewOfFile(data);
        data = nullptr;
    }
    if (map_handle) {
        CloseHandle(static_cast<HANDLE>(map_handle));
        map_handle = nullptr;
    }
    if (file_handle) {
        CloseHandle(static_cast<HANDLE>(file_handle));
        file_handle = nullptr;
    }
#else
    if (data) {
        ::munmap(const_cast<u8*>(data), size);
        data = nullptr;
    }
    if (fd >= 0) {
        ::close(fd);
        fd = -1;
    }
#endif
    size = 0;
}

AsyncPipelineCacheWriter& AsyncPipelineCacheWriter::Instance() noexcept {
    static AsyncPipelineCacheWriter instance;
    return instance;
}

AsyncPipelineCacheWriter::AsyncPipelineCacheWriter()
    : worker([this](std::stop_token token) { WorkerLoop(token); }) {}

AsyncPipelineCacheWriter::~AsyncPipelineCacheWriter() {
    {
        std::scoped_lock lock{mutex};
        stopping.store(true, std::memory_order_release);
    }
    cv.notify_all();
    worker.request_stop();
    if (worker.joinable()) {
        worker.join();
    }
}

void AsyncPipelineCacheWriter::EnqueueWrite(std::filesystem::path filename,
                                            std::vector<u8> header_bytes,
                                            std::vector<char> cache_data) {
    if (filename.empty() || cache_data.empty()) {
        return;
    }
    std::scoped_lock lock{mutex};
    // Coalesce stale queued snapshots for the same path so reopen/save never races duplicate writes
    std::erase_if(jobs, [&filename](const Job& j) { return j.filename == filename; });
    if (jobs.size() >= 8U) {
        jobs.pop_front();
    }
    jobs.push_back(Job{std::move(filename), std::move(header_bytes), std::move(cache_data)});
    cv.notify_one();
}

void AsyncPipelineCacheWriter::DrainPath(const std::filesystem::path& filename) {
    if (filename.empty()) {
        return;
    }
    std::unique_lock lock{mutex};
    // Wait until any in-flight write to this exact path finishes, and drop obsolete queued snapshots
    cv.wait(lock, [this, &filename] {
        return active_path != filename &&
               std::none_of(jobs.begin(), jobs.end(),
                            [&filename](const Job& j) { return j.filename == filename; });
    });
}

void AsyncPipelineCacheWriter::WaitAllPending() {
    std::unique_lock lock{mutex};
    cv.wait(lock, [this] { return jobs.empty() && active_path.empty(); });
}

void AsyncPipelineCacheWriter::WorkerLoop(std::stop_token token) {
    Common::SetCurrentThreadName("VkCacheWriter");
    Common::SetCurrentThreadToEfficiencyCores();
    for (;;) {
        Job job;
        {
            std::unique_lock lock{mutex};
            cv.wait(lock, [this, &token] {
                return !jobs.empty() || stopping.load(std::memory_order_acquire) ||
                       token.stop_requested();
            });
            if (jobs.empty()) {
                return;
            }
            job = std::move(jobs.front());
            jobs.pop_front();
            active_path = job.filename;
        }
        auto tmp = job.filename;
        tmp += ".tmp";
        std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
        if (ofs.is_open()) {
            if (!job.header_bytes.empty()) {
                ofs.write(reinterpret_cast<const char*>(job.header_bytes.data()),
                          static_cast<std::streamsize>(job.header_bytes.size()));
            }
            ofs.write(job.cache_data.data(), static_cast<std::streamsize>(job.cache_data.size()));
            ofs.flush();
            ofs.close();
            std::error_code ec;
            std::filesystem::rename(tmp, job.filename, ec);
            if (ec) {
                Common::FS::RemoveFile(job.filename);
                ec.clear();
                std::filesystem::rename(tmp, job.filename, ec);
            }
            if (ec) {
                Common::FS::RemoveFile(tmp);
            }
        }
        {
            std::scoped_lock lock{mutex};
            active_path.clear();
        }
        cv.notify_all();
    }
}

} // namespace Vulkan
