// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "video_core/capture/hw_recorder.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <system_error>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

#include "common/fs/fs.h"
#include "common/logging.h"
#include "common/thread.h"

namespace VideoCore {
namespace {

const AVCodec* ProbeBestHardwareEncoder(std::string& out_name) {
    static constexpr const char* kCandidates[] = {
        "h264_nvenc", "hevc_nvenc", "h264_amf", "h264_qsv", "h264_mf", "mpeg4",
    };
    for (const char* name : kCandidates) {
        if (const AVCodec* codec = avcodec_find_encoder_by_name(name)) {
            out_name = name;
            return codec;
        }
    }
    out_name = "unavailable";
    return nullptr;
}

bool WriteAtomicBytes(const std::filesystem::path& dst, const std::vector<u8>& bytes) {
    void(Common::FS::CreateParentDirs(dst));
    auto tmp = dst;
    tmp += ".tmp";
    std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        return false;
    }
    if (!bytes.empty()) {
        ofs.write(reinterpret_cast<const char*>(bytes.data()),
                  static_cast<std::streamsize>(bytes.size()));
    }
    ofs.flush();
    ofs.close();
    std::error_code ec;
    std::filesystem::rename(tmp, dst, ec);
    if (ec) {
        std::filesystem::remove(dst, ec);
        ec.clear();
        std::filesystem::rename(tmp, dst, ec);
    }
    return !ec;
}

} // namespace

HwRecorder& HwRecorder::Instance() noexcept {
    static HwRecorder instance;
    return instance;
}

HwRecorder::HwRecorder()
    : worker([this](std::stop_token token) { WorkerLoop(token); }) {}

HwRecorder::~HwRecorder() {
    StopRecording();
    SetInstantReplayEnabled(false);
    worker.request_stop();
    cv.notify_all();
    if (worker.joinable()) {
        worker.join();
    }
}

void HwRecorder::RefreshActiveFlag() noexcept {
    active.store(recording_to_file.load(std::memory_order_relaxed) ||
                     replay_enabled.load(std::memory_order_relaxed),
                 std::memory_order_release);
}

std::string HwRecorder::ActiveEncoderName() const {
    std::scoped_lock lock{mutex};
    return encoder_name;
}

bool HwRecorder::StartRecording(const std::filesystem::path& output_path, u32 width, u32 height,
                                u32 fps) {
    (void)width;
    (void)height;
    (void)fps;
    std::scoped_lock lock{mutex};
    record_path = output_path;
    file_stream_buf.clear();
    recording_to_file.store(true, std::memory_order_release);
    RefreshActiveFlag();
    cv.notify_one();
    return true;
}

void HwRecorder::StopRecording() {
    std::filesystem::path dst;
    std::vector<u8> payload;
    {
        std::scoped_lock lock{mutex};
        if (!recording_to_file.load(std::memory_order_relaxed)) {
            return;
        }
        recording_to_file.store(false, std::memory_order_release);
        RefreshActiveFlag();
        dst = record_path;
        payload = std::move(file_stream_buf);
    }
    if (!dst.empty() && !payload.empty()) {
        (void)WriteAtomicBytes(dst, payload);
    }
}

void HwRecorder::SetInstantReplayEnabled(bool enabled, u32 window_seconds) {
    replay_window_sec.store(std::clamp(window_seconds, 10U, 60U), std::memory_order_relaxed);
    replay_enabled.store(enabled, std::memory_order_release);
    RefreshActiveFlag();
    if (!enabled) {
        std::scoped_lock lock{mutex};
        replay_ring.clear();
        replay_bytes = 0;
    }
    cv.notify_one();
}

void HwRecorder::StoreReplayPacket(EncodedPacket pkt) {
    std::scoped_lock lock{mutex};
    const u64 window_ms = static_cast<u64>(replay_window_sec.load(std::memory_order_relaxed)) * 1000ULL;
    replay_bytes += pkt.data.size();
    const u64 now_pts = pkt.pts_ms;
    replay_ring.push_back(std::move(pkt));
    while (!replay_ring.empty() &&
           (replay_bytes > MAX_REPLAY_BYTES ||
            (now_pts > replay_ring.front().pts_ms + window_ms))) {
        replay_bytes = replay_bytes > replay_ring.front().data.size()
                           ? (replay_bytes - replay_ring.front().data.size())
                           : 0;
        replay_ring.pop_front();
    }
}

bool HwRecorder::SaveInstantReplay(const std::filesystem::path& output_path) {
    std::vector<u8> stream;
    {
        std::scoped_lock lock{mutex};
        if (replay_ring.empty()) {
            return false;
        }
        size_t start_idx = 0;
        for (size_t i = 0; i < replay_ring.size(); ++i) {
            if (replay_ring[i].is_keyframe) {
                start_idx = i;
                break;
            }
        }
        stream.reserve(replay_bytes);
        for (size_t i = start_idx; i < replay_ring.size(); ++i) {
            stream.insert(stream.end(), replay_ring[i].data.begin(), replay_ring[i].data.end());
        }
    }
    return !stream.empty() && WriteAtomicBytes(output_path, stream);
}

void HwRecorder::SubmitFrame(const u8* rgba_data, u32 width, u32 height, u32 stride_bytes) {
    if (!IsActive() || !rgba_data || width < 16 || height < 16 || stride_bytes < width * 4U) {
        return;
    }
    RawFrame f{};
    f.width = width & ~1U;
    f.height = height & ~1U;
    f.rgba.resize(static_cast<size_t>(f.width) * f.height * 4U);
    for (u32 y = 0; y < f.height; ++y) {
        std::memcpy(f.rgba.data() + static_cast<size_t>(y) * f.width * 4U,
                    rgba_data + static_cast<size_t>(y) * stride_bytes,
                    static_cast<size_t>(f.width) * 4U);
    }
    f.pts_ms = static_cast<u64>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());

    std::scoped_lock lock{mutex};
    if (frame_queue.size() >= MAX_QUEUE_FRAMES) {
        frame_queue.pop_front(); // Drop-oldest so render thread never stalls.
    }
    frame_queue.push_back(std::move(f));
    cv.notify_one();
}

void HwRecorder::WorkerLoop(std::stop_token token) {
    Common::SetCurrentThreadName("HwRecorder");
    Common::SetCurrentThreadToEfficiencyCores();

    std::string probed_name;
    const AVCodec* codec = ProbeBestHardwareEncoder(probed_name);
    {
        std::scoped_lock lock{mutex};
        encoder_name = probed_name;
    }

    AVCodecContext* ctx = nullptr;
    SwsContext* sws = nullptr;
    AVFrame* yuv = nullptr;
    AVPacket* pkt = nullptr;
    u32 cur_w = 0, cur_h = 0;
    s64 frame_idx = 0;

    auto cleanup = [&] {
        if (pkt) { av_packet_free(&pkt); }
        if (yuv) { av_frame_free(&yuv); }
        if (sws) { sws_freeContext(sws); sws = nullptr; }
        if (ctx) { avcodec_free_context(&ctx); }
        cur_w = 0; cur_h = 0; frame_idx = 0;
    };

    while (!token.stop_requested()) {
        RawFrame frame;
        {
            std::unique_lock lock{mutex};
            cv.wait(lock, token, [this] { return !frame_queue.empty(); });
            if (token.stop_requested()) break;
            if (frame_queue.empty()) continue;
            frame = std::move(frame_queue.front());
            frame_queue.pop_front();
        }
        if (!codec) continue;
        if (cur_w != frame.width || cur_h != frame.height || !ctx) {
            cleanup();
            ctx = avcodec_alloc_context3(codec);
            if (!ctx) continue;
            ctx->width = static_cast<int>(frame.width);
            ctx->height = static_cast<int>(frame.height);
            ctx->time_base = AVRational{1, 60};
            ctx->framerate = AVRational{60, 1};
            ctx->gop_size = 60;
            ctx->bit_rate = 12'000'000;
            ctx->pix_fmt = AV_PIX_FMT_YUV420P;
            if (avcodec_open2(ctx, codec, nullptr) < 0) {
                cleanup();
                continue;
            }
            sws = sws_getContext(ctx->width, ctx->height, AV_PIX_FMT_BGRA,
                                 ctx->width, ctx->height, AV_PIX_FMT_YUV420P,
                                 SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
            yuv = av_frame_alloc();
            pkt = av_packet_alloc();
            if (!sws || !yuv || !pkt) {
                cleanup();
                continue;
            }
            yuv->format = AV_PIX_FMT_YUV420P;
            yuv->width = ctx->width;
            yuv->height = ctx->height;
            if (av_frame_get_buffer(yuv, 32) < 0) {
                cleanup();
                continue;
            }
            cur_w = frame.width;
            cur_h = frame.height;
        }
        const uint8_t* src_slices[1] = {frame.rgba.data()};
        const int src_stride[1] = {static_cast<int>(frame.width * 4U)};
        (void)sws_scale(sws, src_slices, src_stride, 0, ctx->height, yuv->data, yuv->linesize);
        yuv->pts = frame_idx++;
        if (avcodec_send_frame(ctx, yuv) == 0) {
            while (avcodec_receive_packet(ctx, pkt) == 0) {
                const bool is_kf = (pkt->flags & AV_PKT_FLAG_KEY) != 0;
                if (recording_to_file.load(std::memory_order_relaxed)) {
                    std::scoped_lock lock{mutex};
                    if (file_stream_buf.size() < 256ULL * 1024ULL * 1024ULL) {
                        file_stream_buf.insert(file_stream_buf.end(), pkt->data, pkt->data + pkt->size);
                    }
                }
                if (replay_enabled.load(std::memory_order_relaxed)) {
                    StoreReplayPacket(EncodedPacket{
                        std::vector<u8>(pkt->data, pkt->data + pkt->size), frame.pts_ms, is_kf});
                }
                av_packet_unref(pkt);
            }
        }
    }
    cleanup();
}

bool HwRecorder::SaveHdrScreenshot(const std::filesystem::path& output_path, const u8* rgba_data,
                                   u32 width, u32 height, u32 stride_bytes, bool is_hdr10) {
    if (!rgba_data || width == 0 || height == 0 || stride_bytes < width * 4U) {
        return false;
    }
    // Write lossless binary PPM (P6) plus HDR10 ST.2084/BT.2020 metadata sidecar.
    std::string header = "P6\n" + std::to_string(width) + " " + std::to_string(height) + "\n255\n";
    std::vector<u8> out;
    out.reserve(header.size() + static_cast<size_t>(width) * height * 3U);
    out.insert(out.end(), header.begin(), header.end());
    for (u32 y = 0; y < height; ++y) {
        const u8* row = rgba_data + static_cast<size_t>(y) * stride_bytes;
        for (u32 x = 0; x < width; ++x) {
            out.push_back(row[x * 4U]);
            out.push_back(row[x * 4U + 1U]);
            out.push_back(row[x * 4U + 2U]);
        }
    }
    if (!WriteAtomicBytes(output_path, out)) {
        return false;
    }
    if (is_hdr10) {
        auto meta = output_path;
        meta += ".hdr.json";
        const std::string meta_txt =
            "{\n  \"color_primaries\": \"BT.2020\",\n  \"transfer\": \"ST.2084 PQ\",\n"
            "  \"width\": " + std::to_string(width) + ",\n  \"height\": " +
            std::to_string(height) + "\n}\n";
        (void)WriteAtomicBytes(meta, std::vector<u8>(meta_txt.begin(), meta_txt.end()));
    }
    return true;
}

} // namespace VideoCore
