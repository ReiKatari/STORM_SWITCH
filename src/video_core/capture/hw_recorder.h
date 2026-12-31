// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "common/common_types.h"
#include "common/polyfill_thread.h"

namespace VideoCore {

/// Zero-stall hardware gameplay recorder (NVENC / AMF / QSV / MF probe via bundled FFmpeg
/// avcodec/swscale - zero avformat dependency), 30-60s circular Instant Replay packet ring,
/// and HDR10 BT.2020/PQ screenshot exporter.
class HwRecorder {
public:
    static constexpr size_t MAX_QUEUE_FRAMES = 3U;
    static constexpr size_t MAX_REPLAY_BYTES = 64ULL * 1024ULL * 1024ULL;

    static HwRecorder& Instance() noexcept;

    [[nodiscard]] bool IsActive() const noexcept {
        return active.load(std::memory_order_relaxed);
    }
    [[nodiscard]] bool IsRecording() const noexcept {
        return recording_to_file.load(std::memory_order_relaxed);
    }
    [[nodiscard]] bool IsReplayEnabled() const noexcept {
        return replay_enabled.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::string ActiveEncoderName() const;

    bool StartRecording(const std::filesystem::path& output_path, u32 width, u32 height,
                        u32 fps = 60);
    void StopRecording();

    void SetInstantReplayEnabled(bool enabled, u32 window_seconds = 30U);
    bool SaveInstantReplay(const std::filesystem::path& output_path);

    /// Non-blocking drop-oldest frame submission (safe on Vulkan render thread).
    void SubmitFrame(const u8* rgba_data, u32 width, u32 height, u32 stride_bytes);

    static bool SaveHdrScreenshot(const std::filesystem::path& output_path, const u8* rgba_data,
                                  u32 width, u32 height, u32 stride_bytes, bool is_hdr10);

private:
    HwRecorder();
    ~HwRecorder();

    struct RawFrame {
        std::vector<u8> rgba;
        u32 width{};
        u32 height{};
        u64 pts_ms{};
    };

    struct EncodedPacket {
        std::vector<u8> data;
        u64 pts_ms{};
        bool is_keyframe{false};
    };

    void WorkerLoop(std::stop_token token);
    void RefreshActiveFlag() noexcept;
    void StoreReplayPacket(EncodedPacket pkt);

    std::atomic<bool> active{false};
    std::atomic<bool> recording_to_file{false};
    std::atomic<bool> replay_enabled{false};
    std::atomic<u32> replay_window_sec{30U};

    mutable std::mutex mutex;
    std::condition_variable_any cv;
    std::deque<RawFrame> frame_queue;
    std::deque<EncodedPacket> replay_ring;
    size_t replay_bytes{0};
    std::filesystem::path record_path;
    std::string encoder_name{"probe_pending"};
    std::vector<u8> file_stream_buf;
    std::jthread worker;
};

} // namespace VideoCore
