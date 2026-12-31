// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <chrono>
#include <cstring>
#include <string_view>
#include <thread>
#include <vector>

#include "common/assert.h"
#include "common/logging.h"
#include "common/scope_exit.h"
#include "common/settings.h"
#include "common/thread_worker.h"
#include "core/memory.h"
#include "video_core/host1x/ffmpeg.h"
#include "video_core/host1x/vk_video_decoder.h"
#include "video_core/memory_manager.h"

extern "C" {
#ifdef LIBVA_FOUND
// for querying VAAPI driver information
#include <libavutil/hwcontext_vaapi.h>
#endif

#include <libavutil/hwcontext.h>
}

namespace FFmpeg {

namespace {

AVCodecID ToAvCodecId(Tegra::Host1x::NvdecCommon::VideoCodec codec) {
    switch (codec) {
    case Tegra::Host1x::NvdecCommon::VideoCodec::H264:
        return AV_CODEC_ID_H264;
    case Tegra::Host1x::NvdecCommon::VideoCodec::VP8:
        return AV_CODEC_ID_VP8;
    case Tegra::Host1x::NvdecCommon::VideoCodec::H265:
        return AV_CODEC_ID_HEVC;
    case Tegra::Host1x::NvdecCommon::VideoCodec::VP9:
        return AV_CODEC_ID_VP9;
    case Tegra::Host1x::NvdecCommon::VideoCodec::AV1:
#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(58, 9, 100)
        return AV_CODEC_ID_AV1;
#else
        LOG_WARNING(Service_NVDRV, "FFmpeg built without AV1 support");
        return AV_CODEC_ID_NONE;
#endif
    default:
        LOG_ERROR(Service_NVDRV, "Unknown codec {}", codec);
        return AV_CODEC_ID_NONE;
    }
}

constexpr AVPixelFormat PreferredGpuFormat = AV_PIX_FMT_NV12;
constexpr AVPixelFormat PreferredCpuFormat = AV_PIX_FMT_YUV420P;
constexpr std::array PreferredGpuDecoders = {
#if defined(_WIN32)
    AV_HWDEVICE_TYPE_CUDA,
    AV_HWDEVICE_TYPE_D3D11VA,
    AV_HWDEVICE_TYPE_DXVA2,
    AV_HWDEVICE_TYPE_D3D12VA,
#elif defined(__FreeBSD__)
    AV_HWDEVICE_TYPE_VAAPI,
    AV_HWDEVICE_TYPE_VDPAU,
    AV_HWDEVICE_TYPE_DRM,
#elif defined(__APPLE__)
    AV_HWDEVICE_TYPE_VIDEOTOOLBOX,
#elif defined(__ANDROID__)
    AV_HWDEVICE_TYPE_MEDIACODEC,
#elif defined(__unix__)
    AV_HWDEVICE_TYPE_CUDA,
    AV_HWDEVICE_TYPE_VAAPI,
    AV_HWDEVICE_TYPE_VDPAU,
#endif
    AV_HWDEVICE_TYPE_VULKAN,
};

AVPixelFormat GetGpuFormat(AVCodecContext* codec_context, const AVPixelFormat* pix_fmts) {
    const auto desc = av_pix_fmt_desc_get(codec_context->pix_fmt);
    if (desc && !(desc->flags & AV_PIX_FMT_FLAG_HWACCEL)) {
        for (int i = 0;; i++) {
            const AVCodecHWConfig* config = avcodec_get_hw_config(codec_context->codec, i);
            if (!config) {
                break;
            }

            bool matched = false;
            for (const auto type : PreferredGpuDecoders) {
                if (config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX && config->device_type == type) {
                    codec_context->pix_fmt = config->pix_fmt;
                    matched = true;
                    break;
                }
            }
            if (matched) {
                break;
            }
        }
    }

    for (const AVPixelFormat* p = pix_fmts; *p != AV_PIX_FMT_NONE; ++p) {
        if (*p == codec_context->pix_fmt) {
            return codec_context->pix_fmt;
        }
    }

    LOG_INFO(HW_GPU, "Could not find supported GPU pixel format, falling back to CPU decoder");
    av_buffer_unref(&codec_context->hw_device_ctx);
    codec_context->pix_fmt = PreferredCpuFormat;
    return codec_context->pix_fmt;
}

std::string AVError(int errnum) {
    char errbuf[AV_ERROR_MAX_STRING_SIZE] = {};
    av_make_error_string(errbuf, sizeof(errbuf) - 1, errnum);
    return errbuf;
}

#if defined(__ANDROID__)
size_t FindNalStartCode(std::span<const u8> data, size_t i) {
    const size_t n = data.size();
    if (i + 3 < n && data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 0 && data[i + 3] == 1) {
        return 4;
    }
    if (i + 2 < n && data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) {
        return 3;
    }
    return 0;
}

std::vector<u8> ExtractH264ParameterSetExtradata(std::span<const u8> packet) {
    std::vector<u8> extradata;
    const size_t size = packet.size();
    size_t i = 0;
    while (i < size) {
        const size_t sc = FindNalStartCode(packet, i);
        if (sc == 0) {
            ++i;
            continue;
        }
        const size_t nal_start = i + sc;
        if (nal_start >= size) {
            break;
        }
        const u8 nal_type = packet[nal_start] & 0x1F;

        size_t j = nal_start + 1;
        while (j < size && FindNalStartCode(packet, j) == 0) {
            ++j;
        }

        if (nal_type == 7 || nal_type == 8) {
            constexpr u8 start[4] = {0, 0, 0, 1};
            extradata.insert(extradata.end(), start, start + sizeof(start));
            extradata.insert(extradata.end(), packet.begin() + nal_start, packet.begin() + j);
        } else if (nal_type == 1 || nal_type == 5) {
            break;
        }
        i = j;
    }
    return extradata;
}
#endif

}

Packet::Packet(std::span<const u8> data) {
    m_packet = av_packet_alloc();
    m_packet->data = const_cast<u8*>(data.data());
    m_packet->size = static_cast<s32>(data.size());
}

Packet::~Packet() {
    av_packet_free(&m_packet);
}

Frame::Frame() {
    m_frame = av_frame_alloc();
}

Frame::~Frame() {
    av_frame_free(&m_frame);
}

Decoder::Decoder(Tegra::Host1x::NvdecCommon::VideoCodec codec) {
    const AVCodecID av_codec = ToAvCodecId(codec);

#if defined(__ANDROID__)
    const auto nvdec_mode = Settings::values.nvdec_emulation.GetValue();
    if (nvdec_mode == Settings::NvdecEmulation::Gpu || nvdec_mode == Settings::NvdecEmulation::Hybrid) {
        const char* mc_name = nullptr;
        switch (av_codec) {
        // Disabled: h264_mediacodec without zero-copy hardware surface buffers frames in async EAGAIN (10s black startup in Absolum)
        // case AV_CODEC_ID_H264: mc_name = "h264_mediacodec"; break;
        // Disabled: causes crashes in Diablo II
        // case AV_CODEC_ID_VP8:  mc_name = "vp8_mediacodec";  break;
        case AV_CODEC_ID_VP9:  mc_name = "vp9_mediacodec";  break;
#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(58, 9, 100)
        case AV_CODEC_ID_AV1:  mc_name = "av1_mediacodec";  break;
#endif
        default: break;
        }
        if (mc_name) {
            m_codec = avcodec_find_decoder_by_name(mc_name);
        }
    }
#endif
    if (!m_codec) {
        m_codec = FindSoftwareDecoder(codec);
    }
}

const AVCodec* Decoder::FindSoftwareDecoder(Tegra::Host1x::NvdecCommon::VideoCodec codec) {
    const AVCodecID av_codec = ToAvCodecId(codec);
    if (av_codec == AV_CODEC_ID_NONE) {
        return nullptr;
    }
#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(58, 9, 100)
    if (av_codec == AV_CODEC_ID_AV1) {
        if (const AVCodec* dav1d = avcodec_find_decoder_by_name("libdav1d")) {
            return dav1d;
        }
    }
#endif
    return avcodec_find_decoder(av_codec);
}

Decoder::Decoder(const AVCodec* codec) : m_codec{codec} {}

bool Decoder::SupportsDecodingOnDevice(AVPixelFormat* out_pix_fmt, AVHWDeviceType type) const {
    for (int i = 0;; i++) {
        const AVCodecHWConfig* config = avcodec_get_hw_config(m_codec, i);
        if (!config) {
            LOG_DEBUG(HW_GPU, "{} decoder does not support device type {}", m_codec->name, av_hwdevice_get_type_name(type));
            break;
        }

        if (config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX && config->device_type == type) {
            *out_pix_fmt = config->pix_fmt;
            return true;
        }
    }

    return false;
}

std::vector<AVHWDeviceType> HardwareContext::GetSupportedDeviceTypes() {
    std::vector<AVHWDeviceType> types;
    AVHWDeviceType current_device_type = AV_HWDEVICE_TYPE_NONE;

    while (true) {
        current_device_type = av_hwdevice_iterate_types(current_device_type);
        if (current_device_type == AV_HWDEVICE_TYPE_NONE) {
            return types;
        }

        types.push_back(current_device_type);
    }
}

HardwareContext::~HardwareContext() {
    av_buffer_unref(&m_gpu_decoder);
}

bool HardwareContext::InitializeForDecoder(DecoderContext& decoder_context, const Decoder& decoder) {
#if defined(__ANDROID__)
    if (Settings::values.nvdec_emulation.GetValue() == Settings::NvdecEmulation::Hybrid) {
        // Hybrid mode offloads video decoding to multi-threaded CPU on mobile to alleviate GPU load
        return false;
    }
#endif
    const auto supported_types = GetSupportedDeviceTypes();
    if (Settings::values.use_vulkan_video_decode.GetValue() &&
        std::ranges::find(supported_types, AV_HWDEVICE_TYPE_VULKAN) != supported_types.end()) {
        AVPixelFormat vk_pix_fmt{};
        if (decoder.SupportsDecodingOnDevice(&vk_pix_fmt, AV_HWDEVICE_TYPE_VULKAN)) {
            if (AVBufferRef* shared_ctx = VideoCore::VulkanVideoBridge::CreateSharedAvVulkanDeviceCtx()) {
                av_buffer_unref(&m_gpu_decoder);
                m_gpu_decoder = shared_ctx;
                LOG_INFO(HW_GPU, "Using shared live Vulkan Video GPU decoder");
                decoder_context.InitializeHardwareDecoder(*this, vk_pix_fmt);
                return true;
            }
        }
    }
    for (const auto type : PreferredGpuDecoders) {
        AVPixelFormat hw_pix_fmt;

        if (std::ranges::find(supported_types, type) == supported_types.end()) {
            LOG_DEBUG(HW_GPU, "{} explicitly unsupported", av_hwdevice_get_type_name(type));
            continue;
        }

        // Creating a device is slow (CUDA, Vulkan): only create the ones the decoder can use.
        if (!decoder.SupportsDecodingOnDevice(&hw_pix_fmt, type)) {
            continue;
        }

        if (this->InitializeWithType(type)) {
            LOG_INFO(HW_GPU, "Using {} GPU decoder", av_hwdevice_get_type_name(type));
            decoder_context.InitializeHardwareDecoder(*this, hw_pix_fmt);
            return true;
        }
    }

    return false;
}

bool HardwareContext::InitializeWithType(AVHWDeviceType type) {
    av_buffer_unref(&m_gpu_decoder);

    if (const int ret = av_hwdevice_ctx_create(&m_gpu_decoder, type, nullptr, nullptr, 0); ret < 0) {
        LOG_DEBUG(HW_GPU, "av_hwdevice_ctx_create({}) failed: {}", av_hwdevice_get_type_name(type), AVError(ret));
        return false;
    }

#ifdef LIBVA_FOUND
    if (type == AV_HWDEVICE_TYPE_VAAPI) {
        // We need to determine if this is an impersonated VAAPI driver.
        auto* hwctx = reinterpret_cast<AVHWDeviceContext*>(m_gpu_decoder->data);
        auto* vactx = static_cast<AVVAAPIDeviceContext*>(hwctx->hwctx);
        const char* vendor_name = vaQueryVendorString(vactx->display);
        if (strstr(vendor_name, "VDPAU backend")) {
            // VDPAU impersonated VAAPI impls are super buggy, we need to skip them.
            LOG_DEBUG(HW_GPU, "Skipping VDPAU impersonated VAAPI driver");
            return false;
        } else {
            // According to some user testing, certain VAAPI drivers (Intel?) could be buggy.
            // Log the driver name just in case.
            LOG_DEBUG(HW_GPU, "Using VAAPI driver: {}", vendor_name);
        }
    }
#endif

    return true;
}

DecoderContext::DecoderContext(const Decoder& decoder) : m_decoder{decoder} {
    m_codec_context = avcodec_alloc_context3(m_decoder.GetCodec());
    if (m_codec_context->priv_data) {
        av_opt_set(m_codec_context->priv_data, "tune", "zerolatency", 0);
    }
    // G-04: Respect unified host CPU thread budget so software video decode never oversubscribes
    // emulation cores; hardware-accelerated decoders reduce thread_count to 1 below.
    m_codec_context->thread_count = Common::ThreadBudget::VideoDecodeThreads(false);
    m_codec_context->thread_type = FF_THREAD_SLICE;
    m_codec_context->flags |= AV_CODEC_FLAG_LOW_DELAY;
    m_codec_context->flags2 |= AV_CODEC_FLAG2_FAST;
    m_codec_context->delay = 0;
}

DecoderContext::~DecoderContext() {
    av_buffer_unref(&m_codec_context->hw_device_ctx);
    avcodec_free_context(&m_codec_context);
}

void DecoderContext::InitializeHardwareDecoder(const HardwareContext& context, AVPixelFormat hw_pix_fmt) {
    m_codec_context->hw_device_ctx = av_buffer_ref(context.GetBufferRef());
    m_codec_context->get_format = GetGpuFormat;
    m_codec_context->pix_fmt = hw_pix_fmt;
    // Hardware GPU decoding runs on fixed-function ASICs and does not need a multi-thread CPU slice pool.
    m_codec_context->thread_count = 1;
}

bool DecoderContext::OpenContext(const Decoder& decoder, std::span<const u8> extradata) {
    if (!extradata.empty()) {
        av_freep(&m_codec_context->extradata);
        m_codec_context->extradata = static_cast<u8*>(
            av_mallocz(extradata.size() + AV_INPUT_BUFFER_PADDING_SIZE));
        if (!m_codec_context->extradata) {
            LOG_ERROR(HW_GPU, "Failed to allocate extradata");
            return false;
        }
        std::memcpy(m_codec_context->extradata, extradata.data(), extradata.size());
        m_codec_context->extradata_size = static_cast<int>(extradata.size());
    }

    m_codec_context->delay = 0;
    if (m_codec_context->priv_data) {
        av_opt_set(m_codec_context->priv_data, "tune", "zerolatency", 0);
    }
    if (const int ret = avcodec_open2(m_codec_context, decoder.GetCodec(), nullptr); ret < 0) {
        LOG_ERROR(HW_GPU, "avcodec_open2 error: {}", AVError(ret));
        return false;
    }
    if (m_codec_context->priv_data) {
        av_opt_set(m_codec_context->priv_data, "tune", "zerolatency", 0);
    }

    LOG_INFO(HW_GPU, "Using decoder {}", decoder.GetCodec()->name);

    return true;
}

bool DecoderContext::SendPacket(const Packet& packet) {
    if (!packet.GetPacket() || packet.GetPacket()->size <= 0) {
        return false;
    }
    if (const int ret = avcodec_send_packet(m_codec_context, packet.GetPacket()); ret < 0 && ret != AVERROR_EOF && ret != AVERROR(EAGAIN)) {
        if (ret == AVERROR_INVALIDDATA) {
            LOG_DEBUG(HW_GPU, "avcodec_send_packet: Invalid bitstream data in packet (dropped)");
        } else {
            LOG_ERROR(HW_GPU, "avcodec_send_packet error: {}", AVError(ret));
        }
        return false;
    }

    return true;
}

std::shared_ptr<Frame> DecoderContext::ReceiveFrame() {
    auto ReceiveImpl = [&](AVFrame* frame) -> int {
        int ret = avcodec_receive_frame(m_codec_context, frame);
#if defined(__ANDROID__)
        // Do not block/sleep on EAGAIN: decoder.cpp drains frames in a while loop until EAGAIN,
        // so sleeping on EAGAIN adds a 40ms blocking stall after EVERY decoded video frame (~10s lag in Absolum).
#endif
        if (ret < 0 && ret != AVERROR_EOF && ret != AVERROR(EAGAIN)) {
            LOG_ERROR(HW_GPU, "avcodec_receive_frame error: {}", AVError(ret));
        }
        return ret;
    };

    std::shared_ptr<Frame> intermediate_frame = std::make_shared<Frame>();
    if (ReceiveImpl(intermediate_frame->GetFrame()) < 0) {
        return {};
    }

    m_final_frame = std::make_shared<Frame>();
    if (m_codec_context->hw_device_ctx) {
        m_final_frame->SetFormat(PreferredGpuFormat);
        if (const int ret = av_hwframe_transfer_data(m_final_frame->GetFrame(), intermediate_frame->GetFrame(), 0); ret < 0) {
            LOG_WARNING(HW_GPU, "av_hwframe_transfer_data failed ({}), falling back to software copy", AVError(ret));
            // Fallback: use software frame directly if it has valid data
            AVFrame* hw_frame = intermediate_frame->GetFrame();
            if (hw_frame->format != AV_PIX_FMT_NONE && hw_frame->width > 0 && hw_frame->height > 0) {
                // Try SW fallback via sws_scale or direct format use
                m_final_frame = std::move(intermediate_frame);
                LOG_INFO(HW_GPU, "NVDEC fallback: using intermediate frame directly (format={})", hw_frame->format);
            } else {
                LOG_ERROR(HW_GPU, "NVDEC fallback: intermediate frame has no usable data, dropping frame");
                return {};
            }
        }
    } else {
        m_final_frame = std::move(intermediate_frame);
    }

    return std::move(m_final_frame);
}

void DecodeApi::Reset() {
    m_codec = Tegra::Host1x::NvdecCommon::VideoCodec::None;
    m_cached_extradata.clear();
    m_hardware_context.reset();
    m_decoder_context.reset();
    m_decoder.reset();
    m_opened = false;
    m_defer_android_mediacodec_open = false;
    m_needs_h264_extradata = false;
    m_next_pts = 0;
    while (!m_pending_offsets.empty()) {
        m_pending_offsets.pop();
    }
    m_last_offsets = {};
    m_deferred_packets.clear();
}

bool DecodeApi::Initialize(Tegra::Host1x::NvdecCommon::VideoCodec codec) {
    this->Reset();
    m_codec = codec;
    m_decoder.emplace(codec);
    m_decoder_context.emplace(*m_decoder);

    bool is_mediacodec = false;
#if defined(__ANDROID__)
    const std::string_view decoder_name = m_decoder->GetCodec() ? m_decoder->GetCodec()->name : "";
    is_mediacodec = decoder_name == "h264_mediacodec" ||
                    decoder_name == "vp8_mediacodec" ||
                    decoder_name == "vp9_mediacodec"
#ifdef AV_CODEC_ID_AV1
                    || decoder_name == "av1_mediacodec"
#endif
                    ;
#endif

#if !defined(__ANDROID__)
    // Enable GPU decoding if requested.
    if (!is_mediacodec &&
        (Settings::values.nvdec_emulation.GetValue() == Settings::NvdecEmulation::Gpu ||
         Settings::values.nvdec_emulation.GetValue() == Settings::NvdecEmulation::Hybrid)) {
        m_hardware_context.emplace();
        if (!m_hardware_context->InitializeForDecoder(*m_decoder_context, *m_decoder)) {
            LOG_WARNING(HW_GPU, "Hardware decoder initialization failed, falling back to software decoding");
            m_hardware_context.reset();
        }
    }
#endif

#if defined(__ANDROID__)
    m_defer_android_mediacodec_open = is_mediacodec;
    m_needs_h264_extradata = decoder_name == "h264_mediacodec";
    if (m_defer_android_mediacodec_open) {
        return true;
    }
#endif

    // Open the decoder context.
    if (!m_decoder_context->OpenContext(*m_decoder)) {
        this->Reset();
        return false;
    }
    m_opened = true;

    return true;
}

bool DecodeApi::SendPacket(std::span<const u8> packet_data, const FrameOffsets& offsets,
                           std::optional<FrameDimensions> dimensions) {
    if (!m_opened) {
#if defined(__ANDROID__)
        if (m_needs_h264_extradata) {
            auto extracted = ExtractH264ParameterSetExtradata(packet_data);
            if (!extracted.empty()) {
                m_cached_extradata = std::move(extracted);
            }
        }

        if (m_defer_android_mediacodec_open) {
            if (!dimensions) {
                m_deferred_packets.push_back(DeferredPacket{
                    .data = std::vector<u8>(packet_data.begin(), packet_data.end()),
                    .offsets = offsets,
                });
                return true;
            }

            auto* ctx = m_decoder_context->GetCodecContext();
            ctx->width = dimensions->width;
            ctx->height = dimensions->height;
            ctx->coded_width = dimensions->width;
            ctx->coded_height = dimensions->height;
        }

        const std::span<const u8> extradata_span = m_cached_extradata;
#else
        const std::span<const u8> extradata_span{};
#endif
        const auto drain_deferred = [&] {
            std::vector<DeferredPacket> queued = std::move(m_deferred_packets);
            m_deferred_packets.clear();
            for (const auto& qp : queued) {
                if (qp.data.empty()) {
                    continue;
                }
                FFmpeg::Packet q_packet(qp.data);
                q_packet.GetPacket()->pts = m_next_pts;
                q_packet.GetPacket()->dts = m_next_pts;
                ++m_next_pts;
                if (m_decoder_context->SendPacket(q_packet)) {
                    if (!qp.offsets.hidden) {
                        m_pending_offsets.push(qp.offsets);
                    }
                } else {
                    --m_next_pts;
                }
            }
        };

        if (!m_decoder_context->OpenContext(*m_decoder, extradata_span)) {
#if defined(__ANDROID__)
            if (m_defer_android_mediacodec_open) {
                LOG_WARNING(HW_GPU, "MediaCodec OpenContext failed for codec {}, falling back to software decoder",
                            static_cast<u32>(m_codec));
                const AVCodec* sw_codec = Decoder::FindSoftwareDecoder(m_codec);
                if (sw_codec) {
                    m_decoder.emplace(sw_codec);
                    m_decoder_context.emplace(*m_decoder);
                    m_defer_android_mediacodec_open = false;
                    m_needs_h264_extradata = false;
                    if (m_decoder_context->OpenContext(*m_decoder, extradata_span)) {
                        m_opened = true;
                        drain_deferred();
                    } else {
                        this->Reset();
                        return false;
                    }
                } else {
                    this->Reset();
                    return false;
                }
            } else {
                this->Reset();
                return false;
            }
#else
            this->Reset();
            return false;
#endif
        } else {
            m_opened = true;
            drain_deferred();
        }
    }
    if (packet_data.empty()) {
        return false;
    }
    FFmpeg::Packet packet(packet_data);
    packet.GetPacket()->pts = m_next_pts;
    packet.GetPacket()->dts = m_next_pts;
    ++m_next_pts;
    const bool success = m_decoder_context->SendPacket(packet);
    if (success) {
        if (!offsets.hidden) {
            m_pending_offsets.push(offsets);
        }
    } else {
        --m_next_pts;
    }
    return success;
}

std::optional<DecodeApi::DecodedFrame> DecodeApi::ReceiveFrame() {
    auto frame = m_decoder_context->ReceiveFrame();
    if (!frame) {
        return std::nullopt;
    }
    FrameOffsets offsets{};
    if (!m_pending_offsets.empty()) {
        offsets = m_pending_offsets.front();
        m_pending_offsets.pop();
        m_last_offsets = offsets;
    } else {
        offsets = m_last_offsets;
    }
    return DecodedFrame{std::move(frame), offsets};
}

}
