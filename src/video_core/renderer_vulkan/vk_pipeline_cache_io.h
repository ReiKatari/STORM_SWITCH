// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <filesystem>
#include <mutex>
#include <thread>
#include <vector>

#include "common/common_types.h"
#include "common/polyfill_thread.h"

namespace Vulkan {

/// Zero-copy read-only memory-mapped file view for instant vkPipelineCache preload.
class MappedFileView {
public:
    MappedFileView() = default;
    ~MappedFileView();

    MappedFileView(const MappedFileView&) = delete;
    MappedFileView& operator=(const MappedFileView&) = delete;

    [[nodiscard]] bool Open(const std::filesystem::path& path) noexcept;
    void Close() noexcept;

    [[nodiscard]] const u8* Data() const noexcept { return data; }
    [[nodiscard]] size_t Size() const noexcept { return size; }
    [[nodiscard]] bool IsOpen() const noexcept { return data != nullptr; }

private:
    const u8* data{nullptr};
    size_t size{0};
#ifdef _WIN32
    void* file_handle{nullptr};
    void* map_handle{nullptr};
#else
    int fd{-1};
#endif
};

/// Background atomic disk writer for vkPipelineCache snapshots so game exit never stalls.
class AsyncPipelineCacheWriter {
public:
    static AsyncPipelineCacheWriter& Instance() noexcept;

    void EnqueueWrite(std::filesystem::path filename, std::vector<u8> header_bytes,
                      std::vector<char> cache_data);
    void DrainPath(const std::filesystem::path& filename);
    void WaitAllPending();

private:
    AsyncPipelineCacheWriter();
    ~AsyncPipelineCacheWriter();

    struct Job {
        std::filesystem::path filename;
        std::vector<u8> header_bytes;
        std::vector<char> cache_data;
    };

    void WorkerLoop(std::stop_token token);

    std::mutex mutex;
    std::condition_variable_any cv;
    std::deque<Job> jobs;
    std::filesystem::path active_path;
    std::atomic<bool> stopping{false};
    std::jthread worker;
};

} // namespace Vulkan
