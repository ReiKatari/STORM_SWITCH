// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <set>
#include <thread>

#if defined(__ANDROID__) || defined(ANDROID)
#include <dlfcn.h>
#endif

#include "common/logging.h"
#include "common/settings.h"
#include "common/thread_worker.h"
#include "video_core/host1x/ffmpeg.h"
#include "video_core/host1x/h264_packet.h"
#include "video_core/host1x/nx2_video_decoder.h"

extern "C" {
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#endif

#include <libswscale/swscale.h>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif
}

namespace Tegra::Host1x {

namespace {

std::optional<NvdecCommon::VideoCodec> CodecFromMime(std::string_view mime) {
    if (mime.find("av01") != std::string_view::npos || mime.find("av1") != std::string_view::npos) {
        return NvdecCommon::VideoCodec::AV1;
    }
    if (mime.find("hevc") != std::string_view::npos || mime.find("265") != std::string_view::npos ||
        mime.find("hev1") != std::string_view::npos || mime.find("hvc1") != std::string_view::npos) {
        return NvdecCommon::VideoCodec::H265;
    }
    if (mime.find("vp9") != std::string_view::npos) {
        return NvdecCommon::VideoCodec::VP9;
    }
    if (mime.find("vp8") != std::string_view::npos) {
        return NvdecCommon::VideoCodec::VP8;
    }
    if (mime.find("avc") != std::string_view::npos || mime.find("264") != std::string_view::npos) {
        return NvdecCommon::VideoCodec::H264;
    }
    return std::nullopt;
}

// dav1d defaults to a thread per host thread. Budget within the unified G-04 background
// thread cap so 1080p60 AV1 cutscenes stay smooth without oversubscribing emulation cores.
int Dav1dThreads() {
    return Common::ThreadBudget::VideoDecodeThreads(true);
}

#if defined(__ANDROID__) || defined(ANDROID)
class AndroidMediaCodecAv1 {
public:
    struct AMediaCodec;
    struct AMediaFormat;
    struct ANativeWindow;
    struct AMediaCrypto;
    using media_status_t = int32_t;

    struct AMediaCodecBufferInfo {
        int32_t offset;
        int32_t size;
        int64_t presentationTimeUs;
        uint32_t flags;
    };

    static constexpr media_status_t MediaOk = 0;
    static constexpr ssize_t InfoOutputBuffersChanged = -3;
    static constexpr ssize_t InfoOutputFormatChanged = -2;
    static constexpr ssize_t InfoTryAgainLater = -1;
    static constexpr uint32_t BufferFlagEndOfStream = 4;

    static constexpr int32_t ColorFormatYuv420Planar = 19;
    static constexpr int32_t ColorFormatYuv420PackedPlanar = 20;
    static constexpr int32_t ColorFormatYuv420SemiPlanar = 21;
    static constexpr int32_t ColorFormatYuv420PackedSemiPlanar = 39;
    static constexpr int32_t ColorTiFormatYuv420PackedSemiPlanar = 0x7F000100;
    static constexpr int32_t ColorFormatYuvP010 = 54;
    static constexpr int32_t ColorFormatYuv420Flexible = 0x7F420888;

    ~AndroidMediaCodecAv1() {
        Close();
    }

    bool Open(u32 width, u32 height) {
        Close();
        lib_ = dlopen("libmediandk.so", RTLD_NOW);
        if (!lib_) {
            LOG_WARNING(HW_GPU, "nx2 video: dlopen(libmediandk.so) failed: {}",
                        dlerror() ? dlerror() : "unknown");
            return false;
        }
        if (!LoadSymbols()) {
            LOG_WARNING(HW_GPU, "nx2 video: missing required libmediandk.so symbols for AV1");
            Close();
            return false;
        }

        const u32 cfg_w = width > 0 ? width : 1920U;
        const u32 cfg_h = height > 0 ? height : 1080U;
        out_width_ = cfg_w;
        out_height_ = cfg_h;
        out_stride_ = cfg_w;
        out_slice_height_ = cfg_h;

        const bool prefer_sw =
            Settings::values.nvdec_emulation.GetValue() == Settings::NvdecEmulation::Cpu;

        auto try_start_codec = [&](AMediaCodec* cand, bool with_flexible_fmt) -> bool {
            if (!cand) {
                return false;
            }
            AMediaFormat* fmt = fn_format_new_();
            if (!fmt) {
                fn_codec_delete_(cand);
                return false;
            }
            fn_format_set_string_(fmt, "mime", "video/av01");
            fn_format_set_int32_(fmt, "width", static_cast<int32_t>(cfg_w));
            fn_format_set_int32_(fmt, "height", static_cast<int32_t>(cfg_h));
            if (with_flexible_fmt) {
                fn_format_set_int32_(fmt, "color-format", ColorFormatYuv420Flexible);
            }
            const media_status_t cfg_status =
                fn_codec_configure_(cand, fmt, nullptr, nullptr, 0);
            fn_format_delete_(fmt);
            if (cfg_status != MediaOk) {
                fn_codec_delete_(cand);
                return false;
            }
            if (fn_codec_start_(cand) != MediaOk) {
                fn_codec_delete_(cand);
                return false;
            }
            codec_ = cand;
            started_ = true;
            return true;
        };

        auto try_by_name = [&](const char* name) -> bool {
            if (try_start_codec(fn_codec_create_by_name_(name), true)) {
                return true;
            }
            return try_start_codec(fn_codec_create_by_name_(name), false);
        };
        auto try_by_type = [&]() -> bool {
            if (try_start_codec(fn_codec_create_decoder_by_type_("video/av01"), true)) {
                return true;
            }
            return try_start_codec(fn_codec_create_decoder_by_type_("video/av01"), false);
        };

        bool ok = false;
        if (prefer_sw) {
            ok = try_by_name("c2.android.av1.decoder") ||
                 try_by_name("c2.android.av1-dav1d.decoder") ||
                 try_by_type();
        } else {
            ok = try_by_type() ||
                 try_by_name("c2.android.av1.decoder") ||
                 try_by_name("c2.android.av1-dav1d.decoder");
        }
        if (!ok) {
            LOG_ERROR(HW_GPU, "nx2 video: failed to initialize Android AMediaCodec for video/av01");
            Close();
            return false;
        }
        LOG_INFO(HW_GPU, "nx2 video: opened Android AMediaCodec AV1 decoder ({}x{}, pref_sw={})",
                 cfg_w, cfg_h, prefer_sw);
        return true;
    }

    void Close() {
        if (codec_) {
            if (started_ && fn_codec_stop_) {
                fn_codec_stop_(codec_);
            }
            started_ = false;
            if (fn_codec_delete_) {
                fn_codec_delete_(codec_);
            }
            codec_ = nullptr;
        }
        if (output_format_ && fn_format_delete_) {
            fn_format_delete_(output_format_);
            output_format_ = nullptr;
        }
        if (lib_) {
            dlclose(lib_);
            lib_ = nullptr;
        }
    }

    bool IsOpen() const {
        return codec_ != nullptr && started_;
    }

    void Decode(std::span<const u8> data, u64 pts, std::vector<Nx2Picture>& pictures,
                std::multiset<u64>& pending_pts) {
        if (!IsOpen() || data.empty()) {
            return;
        }
        ssize_t in_idx = -1;
        for (int attempt = 0; attempt < 8; ++attempt) {
            in_idx = fn_codec_dequeue_input_(codec_, 25000);
            if (in_idx >= 0) {
                break;
            }
            DrainOutputs(pictures, pending_pts, 0);
        }
        if (in_idx < 0) {
            LOG_WARNING(HW_GPU, "nx2 video: AMediaCodec AV1 dequeueInputBuffer timed out");
            return;
        }
        size_t buf_cap = 0;
        uint8_t* in_buf = fn_codec_get_input_buf_(codec_, static_cast<size_t>(in_idx), &buf_cap);
        if (!in_buf || buf_cap < data.size()) {
            LOG_ERROR(HW_GPU, "nx2 video: AMediaCodec AV1 input buffer too small ({} < {})",
                      buf_cap, data.size());
            fn_codec_queue_input_(codec_, static_cast<size_t>(in_idx), 0, 0, pts, 0);
            return;
        }
        std::memcpy(in_buf, data.data(), data.size());
        if (pending_pts.size() >= 64) {
            pending_pts.erase(pending_pts.begin());
        }
        pending_pts.insert(pts);
        const media_status_t q_status = fn_codec_queue_input_(
            codec_, static_cast<size_t>(in_idx), 0, data.size(), pts, 0);
        if (q_status != MediaOk) {
            LOG_WARNING(HW_GPU, "nx2 video: AMediaCodec AV1 queueInputBuffer failed ({})", q_status);
            return;
        }
        DrainOutputs(pictures, pending_pts, 2000);
    }

    void Drain(std::vector<Nx2Picture>& pictures, std::multiset<u64>& pending_pts) {
        if (!IsOpen()) {
            return;
        }
        ssize_t in_idx = fn_codec_dequeue_input_(codec_, 50000);
        if (in_idx >= 0) {
            fn_codec_queue_input_(codec_, static_cast<size_t>(in_idx), 0, 0, 0,
                                  BufferFlagEndOfStream);
            for (int iter = 0; iter < 60; ++iter) {
                if (DrainOutputs(pictures, pending_pts, 10000)) {
                    break;
                }
            }
        } else {
            DrainOutputs(pictures, pending_pts, 5000);
        }
        Reset();
    }

    void Reset() {
        if (IsOpen() && fn_codec_flush_) {
            fn_codec_flush_(codec_);
        }
    }

private:
    bool LoadSymbols() {
        auto load = [&](auto& fn, const char* sym) -> bool {
            fn = reinterpret_cast<std::decay_t<decltype(fn)>>(dlsym(lib_, sym));
            return fn != nullptr;
        };
        bool ok = true;
        ok &= load(fn_format_new_, "AMediaFormat_new");
        ok &= load(fn_format_delete_, "AMediaFormat_delete");
        ok &= load(fn_format_set_string_, "AMediaFormat_setString");
        ok &= load(fn_format_set_int32_, "AMediaFormat_setInt32");
        ok &= load(fn_format_get_int32_, "AMediaFormat_getInt32");
        fn_format_get_rect_ = reinterpret_cast<decltype(fn_format_get_rect_)>(
            dlsym(lib_, "AMediaFormat_getRect"));
        ok &= load(fn_codec_create_decoder_by_type_, "AMediaCodec_createDecoderByType");
        ok &= load(fn_codec_create_by_name_, "AMediaCodec_createCodecByName");
        ok &= load(fn_codec_delete_, "AMediaCodec_delete");
        ok &= load(fn_codec_configure_, "AMediaCodec_configure");
        ok &= load(fn_codec_start_, "AMediaCodec_start");
        ok &= load(fn_codec_stop_, "AMediaCodec_stop");
        ok &= load(fn_codec_flush_, "AMediaCodec_flush");
        ok &= load(fn_codec_get_input_buf_, "AMediaCodec_getInputBuffer");
        ok &= load(fn_codec_get_output_buf_, "AMediaCodec_getOutputBuffer");
        ok &= load(fn_codec_dequeue_input_, "AMediaCodec_dequeueInputBuffer");
        ok &= load(fn_codec_queue_input_, "AMediaCodec_queueInputBuffer");
        ok &= load(fn_codec_dequeue_output_, "AMediaCodec_dequeueOutputBuffer");
        ok &= load(fn_codec_get_output_format_, "AMediaCodec_getOutputFormat");
        ok &= load(fn_codec_release_output_, "AMediaCodec_releaseOutputBuffer");
        return ok;
    }

    void UpdateOutputFormat() {
        AMediaFormat* fmt = fn_codec_get_output_format_(codec_);
        if (!fmt) {
            return;
        }
        if (output_format_) {
            fn_format_delete_(output_format_);
        }
        output_format_ = fmt;

        int32_t v = 0;
        if (fn_format_get_int32_(fmt, "width", &v) && v > 0) {
            out_width_ = static_cast<u32>(v);
        }
        if (fn_format_get_int32_(fmt, "height", &v) && v > 0) {
            out_height_ = static_cast<u32>(v);
        }
        if (fn_format_get_int32_(fmt, "stride", &v) && v > 0) {
            out_stride_ = static_cast<u32>(v);
        } else {
            out_stride_ = out_width_;
        }
        if (fn_format_get_int32_(fmt, "slice-height", &v) && v > 0) {
            out_slice_height_ = static_cast<u32>(v);
        } else {
            out_slice_height_ = out_height_;
        }
        if (fn_format_get_int32_(fmt, "color-format", &v)) {
            out_color_format_ = v;
        }
        if (fn_format_get_int32_(fmt, "color-standard", &v)) {
            color_standard_ = v;
        }
        if (fn_format_get_int32_(fmt, "color-range", &v)) {
            color_range_ = v;
        }

        has_crop_ = false;
        int32_t cl = 0, ct = 0, cr = -1, cb = -1;
        if (fn_format_get_int32_(fmt, "crop-left", &cl) &&
            fn_format_get_int32_(fmt, "crop-top", &ct) &&
            fn_format_get_int32_(fmt, "crop-right", &cr) &&
            fn_format_get_int32_(fmt, "crop-bottom", &cb) && cr >= cl && cb >= ct) {
            crop_left_ = static_cast<u32>((std::max<int32_t>)(0, cl));
            crop_top_ = static_cast<u32>((std::max<int32_t>)(0, ct));
            crop_right_ = static_cast<u32>(cr);
            crop_bottom_ = static_cast<u32>(cb);
            has_crop_ = true;
        } else if (fn_format_get_rect_ &&
                   fn_format_get_rect_(fmt, "crop", &cl, &ct, &cr, &cb) && cr >= cl && cb >= ct) {
            crop_left_ = static_cast<u32>((std::max<int32_t>)(0, cl));
            crop_top_ = static_cast<u32>((std::max<int32_t>)(0, ct));
            crop_right_ = static_cast<u32>(cr);
            crop_bottom_ = static_cast<u32>(cb);
            has_crop_ = true;
        }
    }

    bool DrainOutputs(std::vector<Nx2Picture>& pictures, std::multiset<u64>& pending_pts,
                      int64_t initial_wait_us) {
        int64_t wait_us = initial_wait_us;
        for (;;) {
            AMediaCodecBufferInfo info{};
            const ssize_t out_idx = fn_codec_dequeue_output_(codec_, &info, wait_us);
            wait_us = 0;
            if (out_idx == InfoTryAgainLater) {
                return false;
            }
            if (out_idx == InfoOutputBuffersChanged) {
                continue;
            }
            if (out_idx == InfoOutputFormatChanged) {
                UpdateOutputFormat();
                continue;
            }
            if (out_idx < 0) {
                return false;
            }
            const bool saw_eos = (info.flags & BufferFlagEndOfStream) != 0;
            if (info.size > 0) {
                size_t buf_cap = 0;
                const uint8_t* raw =
                    fn_codec_get_output_buf_(codec_, static_cast<size_t>(out_idx), &buf_cap);
                if (raw && info.offset >= 0 &&
                    static_cast<size_t>(info.offset) + static_cast<size_t>(info.size) <= buf_cap) {
                    if (auto frame = CopyToFrame(raw + info.offset, static_cast<size_t>(info.size))) {
                        u64 pts = info.presentationTimeUs >= 0
                                      ? static_cast<u64>(info.presentationTimeUs)
                                      : 0ULL;
                        if (const auto it = pending_pts.find(pts); it != pending_pts.end()) {
                            pending_pts.erase(it);
                        } else if (pts == 0 && !pending_pts.empty()) {
                            pts = *pending_pts.begin();
                            pending_pts.erase(pending_pts.begin());
                        }
                        const AVFrame* af = frame->GetFrame();
                        pictures.push_back({static_cast<u32>(af->width),
                                            static_cast<u32>(af->height), pts, std::move(frame)});
                    }
                }
            }
            fn_codec_release_output_(codec_, static_cast<size_t>(out_idx), false);
            if (saw_eos) {
                return true;
            }
        }
    }

    std::shared_ptr<FFmpeg::Frame> CopyToFrame(const uint8_t* buf, size_t size) const {
        const u32 stride = (std::max<u32>)(out_stride_, out_width_);
        const u32 slice_h = (std::max<u32>)(out_slice_height_, out_height_);
        u32 crop_x = 0;
        u32 crop_y = 0;
        u32 vis_w = out_width_;
        u32 vis_h = out_height_;
        if (has_crop_ && crop_right_ >= crop_left_ && crop_bottom_ >= crop_top_) {
            const u32 cw = crop_right_ - crop_left_ + 1U;
            const u32 ch = crop_bottom_ - crop_top_ + 1U;
            if (crop_left_ + cw <= stride && crop_top_ + ch <= slice_h) {
                crop_x = crop_left_;
                crop_y = crop_top_;
                vis_w = cw;
                vis_h = ch;
            }
        }
        if (vis_w == 0 || vis_h == 0 || stride == 0 || slice_h == 0) {
            return {};
        }

        const bool is_i420 = out_color_format_ == ColorFormatYuv420Planar ||
                             out_color_format_ == ColorFormatYuv420PackedPlanar;
        const bool is_p010 = out_color_format_ == ColorFormatYuvP010;
        const AVPixelFormat pix_fmt = is_p010 ? AV_PIX_FMT_P010LE
                                    : is_i420 ? AV_PIX_FMT_YUV420P
                                              : AV_PIX_FMT_NV12;

        auto frame = std::make_shared<FFmpeg::Frame>();
        AVFrame* f = frame->GetFrame();
        if (!f) {
            return {};
        }
        f->format = pix_fmt;
        f->width = static_cast<int>(vis_w);
        f->height = static_cast<int>(vis_h);
        if (color_standard_ == 1) {
            f->colorspace = AVCOL_SPC_BT709;
        } else if (color_standard_ == 4) {
            f->colorspace = AVCOL_SPC_SMPTE170M;
        } else if (color_standard_ == 6) {
            f->colorspace = AVCOL_SPC_BT2020_NCL;
        }
        if (color_range_ == 1) {
            f->color_range = AVCOL_RANGE_JPEG;
        } else if (color_range_ == 2) {
            f->color_range = AVCOL_RANGE_MPEG;
        }
        if (av_frame_get_buffer(f, 32) < 0) {
            return {};
        }

        const size_t uv_h = (static_cast<size_t>(vis_h) + 1U) / 2U;
        if (is_p010) {
            const size_t y_plane_bytes = static_cast<size_t>(stride) * slice_h * 2U;
            const size_t row_bytes = static_cast<size_t>(vis_w) * 2U;
            if (size < y_plane_bytes + static_cast<size_t>(stride) * uv_h * 2U) {
                return {};
            }
            for (u32 y = 0; y < vis_h; ++y) {
                const size_t src_off =
                    (static_cast<size_t>(crop_y + y) * stride + crop_x) * 2U;
                if (src_off + row_bytes > size) {
                    break;
                }
                std::memcpy(f->data[0] + static_cast<size_t>(y) * f->linesize[0],
                            buf + src_off, row_bytes);
            }
            const u32 uv_crop_x = crop_x & ~1U;
            const u32 uv_crop_y = crop_y / 2U;
            for (size_t y = 0; y < uv_h; ++y) {
                const size_t src_off =
                    y_plane_bytes + ((uv_crop_y + y) * stride + uv_crop_x) * 2U;
                if (src_off + row_bytes > size) {
                    break;
                }
                std::memcpy(f->data[1] + y * static_cast<size_t>(f->linesize[1]),
                            buf + src_off, row_bytes);
            }
        } else if (is_i420) {
            const size_t y_plane_bytes = static_cast<size_t>(stride) * slice_h;
            const size_t uv_stride = (static_cast<size_t>(stride) + 1U) / 2U;
            const size_t uv_slice_h = (static_cast<size_t>(slice_h) + 1U) / 2U;
            const size_t u_plane_bytes = uv_stride * uv_slice_h;
            const size_t uv_row_bytes = (static_cast<size_t>(vis_w) + 1U) / 2U;
            if (size < y_plane_bytes + u_plane_bytes * 2U) {
                return {};
            }
            for (u32 y = 0; y < vis_h; ++y) {
                const size_t src_off = static_cast<size_t>(crop_y + y) * stride + crop_x;
                if (src_off + vis_w > size) {
                    break;
                }
                std::memcpy(f->data[0] + static_cast<size_t>(y) * f->linesize[0],
                            buf + src_off, vis_w);
            }
            const size_t uv_crop_x = crop_x / 2U;
            const size_t uv_crop_y = crop_y / 2U;
            for (size_t y = 0; y < uv_h; ++y) {
                const size_t u_off = y_plane_bytes + (uv_crop_y + y) * uv_stride + uv_crop_x;
                const size_t v_off =
                    y_plane_bytes + u_plane_bytes + (uv_crop_y + y) * uv_stride + uv_crop_x;
                if (u_off + uv_row_bytes <= size) {
                    std::memcpy(f->data[1] + y * static_cast<size_t>(f->linesize[1]),
                                buf + u_off, uv_row_bytes);
                }
                if (v_off + uv_row_bytes <= size) {
                    std::memcpy(f->data[2] + y * static_cast<size_t>(f->linesize[2]),
                                buf + v_off, uv_row_bytes);
                }
            }
        } else {
            // NV12 / semi-planar
            const size_t y_plane_bytes = static_cast<size_t>(stride) * slice_h;
            const size_t uv_row_bytes = ((static_cast<size_t>(vis_w) + 1U) / 2U) * 2U;
            if (size < y_plane_bytes + static_cast<size_t>(stride) * uv_h) {
                return {};
            }
            for (u32 y = 0; y < vis_h; ++y) {
                const size_t src_off = static_cast<size_t>(crop_y + y) * stride + crop_x;
                if (src_off + vis_w > size) {
                    break;
                }
                std::memcpy(f->data[0] + static_cast<size_t>(y) * f->linesize[0],
                            buf + src_off, vis_w);
            }
            const size_t uv_crop_x = crop_x & ~1U;
            const size_t uv_crop_y = crop_y / 2U;
            for (size_t y = 0; y < uv_h; ++y) {
                const size_t src_off = y_plane_bytes + (uv_crop_y + y) * stride + uv_crop_x;
                if (src_off + uv_row_bytes > size) {
                    break;
                }
                std::memcpy(f->data[1] + y * static_cast<size_t>(f->linesize[1]),
                            buf + src_off, uv_row_bytes);
            }
        }
        return frame;
    }

    void* lib_{};
    AMediaCodec* codec_{};
    AMediaFormat* output_format_{};
    bool started_{false};

    u32 out_width_{};
    u32 out_height_{};
    u32 out_stride_{};
    u32 out_slice_height_{};
    int32_t out_color_format_{ColorFormatYuv420SemiPlanar};
    int32_t color_standard_{0};
    int32_t color_range_{0};
    bool has_crop_{false};
    u32 crop_left_{};
    u32 crop_top_{};
    u32 crop_right_{};
    u32 crop_bottom_{};

    AMediaFormat* (*fn_format_new_)(){};
    media_status_t (*fn_format_delete_)(AMediaFormat*){};
    void (*fn_format_set_string_)(AMediaFormat*, const char*, const char*){};
    void (*fn_format_set_int32_)(AMediaFormat*, const char*, int32_t){};
    bool (*fn_format_get_int32_)(AMediaFormat*, const char*, int32_t*){};
    bool (*fn_format_get_rect_)(AMediaFormat*, const char*, int32_t*, int32_t*, int32_t*, int32_t*){};

    AMediaCodec* (*fn_codec_create_decoder_by_type_)(const char*){};
    AMediaCodec* (*fn_codec_create_by_name_)(const char*){};
    media_status_t (*fn_codec_delete_)(AMediaCodec*){};
    media_status_t (*fn_codec_configure_)(AMediaCodec*, const AMediaFormat*, ANativeWindow*,
                                          AMediaCrypto*, uint32_t){};
    media_status_t (*fn_codec_start_)(AMediaCodec*){};
    media_status_t (*fn_codec_stop_)(AMediaCodec*){};
    media_status_t (*fn_codec_flush_)(AMediaCodec*){};
    uint8_t* (*fn_codec_get_input_buf_)(AMediaCodec*, size_t, size_t*){};
    uint8_t* (*fn_codec_get_output_buf_)(AMediaCodec*, size_t, size_t*){};
    ssize_t (*fn_codec_dequeue_input_)(AMediaCodec*, int64_t){};
    media_status_t (*fn_codec_queue_input_)(AMediaCodec*, size_t, long, size_t, uint64_t, uint32_t){};
    ssize_t (*fn_codec_dequeue_output_)(AMediaCodec*, AMediaCodecBufferInfo*, int64_t){};
    AMediaFormat* (*fn_codec_get_output_format_)(AMediaCodec*){};
    media_status_t (*fn_codec_release_output_)(AMediaCodec*, size_t, bool){};
};
#endif

} // namespace

struct Nx2VideoDecoder::Impl {
    std::string name;
    std::optional<FFmpeg::Decoder> decoder;
    std::optional<FFmpeg::HardwareContext> hardware;
    std::optional<FFmpeg::DecoderContext> context;
#if defined(__ANDROID__) || defined(ANDROID)
    std::optional<AndroidMediaCodecAv1> android_av1;
#endif
    SwsContext* scaler{};
    bool open{};
    H264PacketConverter h264_packets;
    /// Timestamps of submitted frames not yet output. Frames copied back from a host GPU decoder
    /// lose theirs and take the earliest one instead.
    std::multiset<u64> pending_pts;
    std::vector<u8> packet; ///< FFmpeg reads up to AV_INPUT_BUFFER_PADDING_SIZE past the data

    ~Impl() {
        sws_freeContext(scaler);
#if defined(__ANDROID__) || defined(ANDROID)
        android_av1.reset();
#endif
        context.reset();
        hardware.reset();
    }

    void Receive(std::vector<Nx2Picture>& pictures) {
        while (auto frame = context->ReceiveFrame()) {
            const AVFrame* f = frame->GetFrame();
            const s64 stamp = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp
                                                                         : f->pts;
            u64 pts{};
            if (stamp != AV_NOPTS_VALUE) {
                pts = static_cast<u64>(stamp);
                if (const auto it = pending_pts.find(pts); it != pending_pts.end()) {
                    pending_pts.erase(it);
                }
            } else if (!pending_pts.empty()) {
                pts = *pending_pts.begin();
                pending_pts.erase(pending_pts.begin());
            }
            pictures.push_back({static_cast<u32>(f->width), static_cast<u32>(f->height), pts,
                                std::move(frame)});
        }
    }
};

Nx2VideoDecoder::Nx2VideoDecoder(std::string_view mime, u32 width, u32 height)
    : impl{std::make_unique<Impl>()} {
    impl->name = std::string{mime};
    const auto codec = CodecFromMime(mime);
    if (!codec) {
        LOG_ERROR(HW_GPU, "nx2 video: no decoder for codec \"{}\"", mime);
        return;
    }

    auto configure_context = [&](FFmpeg::DecoderContext& ctx, const FFmpeg::Decoder& dec) {
        if (width > 0 && height > 0) {
            auto* av_ctx = ctx.GetCodecContext();
            av_ctx->width = static_cast<int>(width);
            av_ctx->height = static_cast<int>(height);
            av_ctx->coded_width = static_cast<int>(width);
            av_ctx->coded_height = static_cast<int>(height);
        }
        if (dec.GetCodec() && dec.GetCodec()->name != nullptr &&
            std::string_view{dec.GetCodec()->name} == "libdav1d") {
            ctx.GetCodecContext()->thread_count = Dav1dThreads();
        }
    };

    impl->decoder.emplace(*codec);
    if (impl->decoder->GetCodec() != nullptr) {
        impl->context.emplace(*impl->decoder);
        configure_context(*impl->context, *impl->decoder);
        // For Switch 2 VP8/VP9 video streams (e.g. looping 960x540 tutorial videos), Windows D3D11VA
        // hardware decode frequently corrupts DPB reference frames across avcodec_flush_buffers() loops
        // (causing black macroblocks & missing timestamps). FFmpeg software VP8/VP9 runs on the dedicated
        // nx2:vdec host thread at >1000 FPS with <1% CPU and exact PTS/frame fidelity.
        static const bool force_hw_vpx = [] {
            const char* v = Settings::GetDebugOverride("EDEN_NX2_VDEC_HW");
            return v != nullptr && v[0] == '1';
        }();
        const bool use_hw =
            force_hw_vpx || (*codec != NvdecCommon::VideoCodec::VP9 && *codec != NvdecCommon::VideoCodec::VP8);
        const auto nvdec_mode = Settings::values.nvdec_emulation.GetValue();
        if (use_hw &&
            (nvdec_mode == Settings::NvdecEmulation::Gpu || nvdec_mode == Settings::NvdecEmulation::Hybrid)) {
            try {
                impl->hardware.emplace();
                if (!impl->hardware->InitializeForDecoder(*impl->context, *impl->decoder)) {
                    impl->hardware.reset();
                }
            } catch (const std::exception& e) {
                LOG_WARNING(HW_GPU,
                            "NX2 hardware video decoder initialization failed ({}); falling back to software",
                            e.what());
                impl->hardware.reset();
            } catch (...) {
                LOG_WARNING(HW_GPU,
                            "NX2 hardware video decoder initialization failed (unknown exception); falling back to software");
                impl->hardware.reset();
            }
        }
        impl->open = impl->context->OpenContext(*impl->decoder);
        if (!impl->open) {
            // Always try pure software FFmpeg fallback even in Hybrid mode or when InitializeForDecoder
            // returned false (e.g. Android MediaCodec selected in FFmpeg::Decoder without dimensions).
            const AVCodec* sw_codec = FFmpeg::Decoder::FindSoftwareDecoder(*codec);
            if (sw_codec != nullptr &&
                (impl->hardware.has_value() || sw_codec != impl->decoder->GetCodec())) {
                LOG_WARNING(HW_GPU,
                            "nx2 video: Hardware/primary decode failed to open for {}, retrying with CPU software fallback ({})",
                            mime, sw_codec->name ? sw_codec->name : "sw");
                impl->hardware.reset();
                impl->context.reset();
                impl->decoder.emplace(sw_codec);
                impl->context.emplace(*impl->decoder);
                configure_context(*impl->context, *impl->decoder);
                impl->open = impl->context->OpenContext(*impl->decoder);
            }
        }
    } else {
        LOG_WARNING(HW_GPU, "nx2 video: FFmpeg has no decoder for \"{}\"", mime);
    }

#if defined(__ANDROID__) || defined(ANDROID)
    if (!impl->open && *codec == NvdecCommon::VideoCodec::AV1) {
        impl->context.reset();
        impl->hardware.reset();
        impl->decoder.reset();
        impl->android_av1.emplace();
        if (impl->android_av1->Open(width, height)) {
            impl->open = true;
        } else {
            impl->android_av1.reset();
        }
    }
#endif
    LOG_INFO(HW_GPU, "nx2 video: decoder for \"{}\" {}", mime, impl->open ? "open" : "failed to open");
}

Nx2VideoDecoder::~Nx2VideoDecoder() = default;

bool Nx2VideoDecoder::IsOpen() const {
    return impl->open;
}

const std::string& Nx2VideoDecoder::Name() const {
    return impl->name;
}

void Nx2VideoDecoder::Decode(std::span<const u8> data, u64 pts, std::vector<Nx2Picture>& pictures) {
    if (!impl->open || data.empty()) {
        return;
    }
#if defined(__ANDROID__) || defined(ANDROID)
    if (impl->android_av1 && impl->android_av1->IsOpen()) {
        impl->android_av1->Decode(data, pts, pictures, impl->pending_pts);
        return;
    }
#endif
    impl->packet.assign(data.size() + AV_INPUT_BUFFER_PADDING_SIZE, 0);
    std::memcpy(impl->packet.data(), data.data(), data.size());
    if (impl->name.find("avc") != std::string::npos || impl->name.find("264") != std::string::npos) {
        impl->h264_packets.Convert(std::span<u8>{impl->packet.data(), data.size()});
    }
    FFmpeg::Packet packet{std::span<const u8>{impl->packet.data(), data.size()}};
    packet.GetPacket()->pts = static_cast<s64>(pts);
    // Hidden VP9 frames never come out: keep the set from growing over a long movie.
    if (impl->pending_pts.size() >= 64) {
        impl->pending_pts.erase(impl->pending_pts.begin());
    }
    impl->pending_pts.insert(pts);
    int send_ret = avcodec_send_packet(impl->context->GetCodecContext(), packet.GetPacket());
    if (send_ret == AVERROR(EAGAIN)) {
        impl->Receive(pictures);
        send_ret = avcodec_send_packet(impl->context->GetCodecContext(), packet.GetPacket());
    }
    if (send_ret < 0 && send_ret != AVERROR_EOF && send_ret != AVERROR(EAGAIN)) {
        LOG_DEBUG(HW_GPU, "nx2 video: avcodec_send_packet returned {}", send_ret);
    }
    impl->Receive(pictures);
}

void Nx2VideoDecoder::Drain(std::vector<Nx2Picture>& pictures) {
    if (!impl->open) {
        return;
    }
#if defined(__ANDROID__) || defined(ANDROID)
    if (impl->android_av1 && impl->android_av1->IsOpen()) {
        impl->android_av1->Drain(pictures, impl->pending_pts);
        impl->pending_pts.clear();
        return;
    }
#endif
    avcodec_send_packet(impl->context->GetCodecContext(), nullptr);
    impl->Receive(pictures);
    Reset();
}

void Nx2VideoDecoder::Reset() {
    if (impl->open) {
#if defined(__ANDROID__) || defined(ANDROID)
        if (impl->android_av1 && impl->android_av1->IsOpen()) {
            impl->android_av1->Reset();
        } else if (impl->context) {
            avcodec_flush_buffers(impl->context->GetCodecContext());
        }
#else
        avcodec_flush_buffers(impl->context->GetCodecContext());
#endif
    }
    impl->pending_pts.clear();
}

bool Nx2VideoDecoder::Render(const Nx2Picture& picture, Nx2PictureFormat format, u32 width,
                             u32 height, u64 pitch, u64 chroma_offset, std::span<u8> out) {
    const AVFrame* f = picture.frame->GetFrame();
    if (f == nullptr || f->format == AV_PIX_FMT_NONE) {
        return false;
    }
    // S2-GPU-15: If hardware frame survived to Render, transfer to CPU memory instead of failing.
    AVFrame* sw_tmp = nullptr;
    if (f->hw_frames_ctx != nullptr || f->format == AV_PIX_FMT_D3D11 ||
        f->format == AV_PIX_FMT_D3D12 || f->format == AV_PIX_FMT_VULKAN ||
        f->format == AV_PIX_FMT_DXVA2_VLD || f->format == AV_PIX_FMT_CUDA ||
        f->format == AV_PIX_FMT_VAAPI || f->format == AV_PIX_FMT_VIDEOTOOLBOX) {
        sw_tmp = av_frame_alloc();
        if (sw_tmp == nullptr || av_hwframe_transfer_data(sw_tmp, f, 0) < 0) {
            if (sw_tmp) av_frame_free(&sw_tmp);
            return false;
        }
        sw_tmp->colorspace = f->colorspace;
        sw_tmp->color_range = f->color_range;
        sw_tmp->color_trc = f->color_trc;
        f = sw_tmp;
    }
    struct SwFrameGuard { AVFrame** p; ~SwFrameGuard() { if (p && *p) av_frame_free(p); } } guard{&sw_tmp};
    const bool is_semiplanar = (format == Nx2PictureFormat::Nv12 || format == Nx2PictureFormat::P010);
    const u64 needed = is_semiplanar ? chroma_offset + pitch * ((u64{height} + 1) / 2) : pitch * height;
    if (width == 0 || height == 0 || out.size() < needed) {
        return false;
    }
    const AVPixelFormat target = format == Nx2PictureFormat::Nv12    ? AV_PIX_FMT_NV12
                                 : format == Nx2PictureFormat::P010  ? AV_PIX_FMT_P010LE
                                 : format == Nx2PictureFormat::Rgba8 ? AV_PIX_FMT_RGBA
                                 : format == Nx2PictureFormat::Rgb10A2 ? AV_PIX_FMT_X2BGR10LE
                                                                     : AV_PIX_FMT_BGRA;
    impl->scaler = sws_getCachedContext(impl->scaler, f->width, f->height,
                                        static_cast<AVPixelFormat>(f->format),
                                        static_cast<int>(width), static_cast<int>(height), target,
                                        SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (impl->scaler == nullptr) {
        LOG_ERROR(HW_GPU, "nx2 video: cannot convert {} to {}",
                  av_get_pix_fmt_name(static_cast<AVPixelFormat>(f->format)),
                  av_get_pix_fmt_name(target));
        return false;
    }
    if (!is_semiplanar) {
        // The stream's matrix and range; untagged HD video is BT.709.
        int space = SWS_CS_ITU601;
        if (f->colorspace == AVCOL_SPC_BT709 ||
            (f->colorspace == AVCOL_SPC_UNSPECIFIED && f->height >= 720)) {
            space = SWS_CS_ITU709;
        } else if (f->colorspace == AVCOL_SPC_BT2020_NCL || f->colorspace == AVCOL_SPC_BT2020_CL) {
            space = SWS_CS_BT2020;
        }
        const int* coefficients = sws_getCoefficients(space);
        sws_setColorspaceDetails(impl->scaler, coefficients, f->color_range == AVCOL_RANGE_JPEG,
                                 coefficients, 1, 0, 1 << 16, 1 << 16);
    }
    std::array<u8*, 4> planes{out.data(), nullptr, nullptr, nullptr};
    std::array<int, 4> strides{static_cast<int>(pitch), 0, 0, 0};
    if (is_semiplanar) {
        planes[1] = out.data() + chroma_offset;
        strides[1] = static_cast<int>(pitch);
    }
    sws_scale(impl->scaler, f->data, f->linesize, 0, f->height, planes.data(), strides.data());
    return true;
}

} // namespace Tegra::Host1x
