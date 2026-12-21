// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/common/storm_webp_decoder.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#include <QByteArray>
#include <QImage>
#include <QPixmap>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#endif

namespace StormImage {
namespace {

inline uint32_t ReadLe32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

bool IsWebpBuffer(const QByteArray& data) {
    return data.size() >= 16 && std::memcmp(data.constData(), "RIFF", 4) == 0 &&
           std::memcmp(data.constData() + 8, "WEBP", 4) == 0;
}

/// Extracts the raw VP8 bitstream payload from a RIFF/WEBP container (both simple VP8
/// and extended VP8X containers with an embedded VP8 chunk).
bool ExtractVp8Chunk(const QByteArray& data, const uint8_t*& out_ptr, size_t& out_size) {
    const auto* bytes = reinterpret_cast<const uint8_t*>(data.constData());
    const size_t total = static_cast<size_t>(data.size());
    size_t pos = 12;
    while (pos + 8 <= total) {
        const uint8_t* hdr = bytes + pos;
        const uint32_t chunk_sz = ReadLe32(hdr + 4);
        const size_t payload_pos = pos + 8;
        if (payload_pos > total || chunk_sz > total - payload_pos) {
            break;
        }
        if (std::memcmp(hdr, "VP8 ", 4) == 0 && chunk_sz >= 10) {
            out_ptr = bytes + payload_pos;
            out_size = chunk_sz;
            return true;
        }
        const size_t padded = static_cast<size_t>(chunk_sz) + (chunk_sz & 1U);
        if (padded > total - payload_pos) {
            break;
        }
        pos = payload_pos + padded;
    }
    return false;
}

QImage DecodeVp8WithFfmpeg(const uint8_t* vp8_data, size_t vp8_size) {
    const AVCodec* codec = avcodec_find_decoder(AV_CODEC_ID_VP8);
    if (!codec) {
        return {};
    }
    AVCodecContext* ctx = avcodec_alloc_context3(codec);
    if (!ctx) {
        return {};
    }
    ctx->thread_count = 1;

    AVFrame* frame = av_frame_alloc();
    AVPacket* pkt = av_packet_alloc();
    SwsContext* sws = nullptr;
    QImage result;

    auto cleanup = [&]() {
        if (sws) {
            sws_freeContext(sws);
        }
        if (pkt) {
            av_packet_free(&pkt);
        }
        if (frame) {
            av_frame_free(&frame);
        }
        if (ctx) {
            avcodec_free_context(&ctx);
        }
    };

    if (!frame || !pkt || avcodec_open2(ctx, codec, nullptr) < 0) {
        cleanup();
        return {};
    }

    // Allocate padded buffer per FFmpeg AV_INPUT_BUFFER_PADDING_SIZE requirement.
    std::vector<uint8_t> padded(vp8_size + AV_INPUT_BUFFER_PADDING_SIZE, 0);
    std::memcpy(padded.data(), vp8_data, vp8_size);
    pkt->data = padded.data();
    pkt->size = static_cast<int>(vp8_size);

    int ret = avcodec_send_packet(ctx, pkt);
    if (ret == 0) {
        ret = avcodec_receive_frame(ctx, frame);
    }
    if (ret != 0 || frame->width <= 0 || frame->height <= 0 || frame->width > 8192 ||
        frame->height > 8192) {
        cleanup();
        return {};
    }

    result = QImage(frame->width, frame->height, QImage::Format_RGBA8888);
    if (result.isNull()) {
        cleanup();
        return {};
    }

    sws = sws_getContext(frame->width, frame->height, static_cast<AVPixelFormat>(frame->format),
                         frame->width, frame->height, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr,
                         nullptr, nullptr);
    if (!sws) {
        cleanup();
        return {};
    }

    uint8_t* dst_data[4] = {result.bits(), nullptr, nullptr, nullptr};
    int dst_linesize[4] = {static_cast<int>(result.bytesPerLine()), 0, 0, 0};
    sws_scale(sws, frame->data, frame->linesize, 0, frame->height, dst_data, dst_linesize);

    cleanup();
    return result;
}

#ifdef _WIN32
QImage DecodeWebpWithWic(const QByteArray& data) {
    const HRESULT hr_co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool need_uninit = SUCCEEDED(hr_co);

    IWICImagingFactory* factory = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* converter = nullptr;
    QImage result;

    auto release_all = [&]() {
        if (converter) converter->Release();
        if (frame) frame->Release();
        if (decoder) decoder->Release();
        if (stream) stream->Release();
        if (factory) factory->Release();
        if (need_uninit) CoUninitialize();
    };

    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory))) ||
        !factory) {
        release_all();
        return {};
    }
    if (FAILED(factory->CreateStream(&stream)) || !stream) {
        release_all();
        return {};
    }
    if (FAILED(stream->InitializeFromMemory(
            reinterpret_cast<WICInProcPointer>(const_cast<char*>(data.constData())),
            static_cast<DWORD>(data.size())))) {
        release_all();
        return {};
    }
    if (FAILED(factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand,
                                                &decoder)) ||
        !decoder) {
        release_all();
        return {};
    }
    if (FAILED(decoder->GetFrame(0, &frame)) || !frame) {
        release_all();
        return {};
    }
    UINT w = 0, h = 0;
    if (FAILED(frame->GetSize(&w, &h)) || w == 0 || h == 0 || w > 8192 || h > 8192) {
        release_all();
        return {};
    }
    if (FAILED(factory->CreateFormatConverter(&converter)) || !converter) {
        release_all();
        return {};
    }
    if (FAILED(converter->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone,
                                     nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        release_all();
        return {};
    }

    result = QImage(static_cast<int>(w), static_cast<int>(h), QImage::Format_RGBA8888);
    if (!result.isNull()) {
        if (FAILED(converter->CopyPixels(nullptr, static_cast<UINT>(result.bytesPerLine()),
                                         static_cast<UINT>(result.sizeInBytes()), result.bits()))) {
            result = QImage();
        }
    }

    release_all();
    return result;
}
#endif

} // namespace

QImage DecodeImageBytes(const QByteArray& data) {
    if (data.size() < 16) {
        return {};
    }

    // Fast path: native Qt formats (JPEG, PNG, GIF, BMP, ICO)
    if (!IsWebpBuffer(data)) {
        QImage img;
        if (img.loadFromData(data)) {
            return img;
        }
    }

    // WebP path: 1) Try native Qt in case qwebp plugin is present on system
    {
        QImage img;
        if (img.loadFromData(data)) {
            return img;
        }
    }

    if (IsWebpBuffer(data)) {
        // 2) Cross-platform built-in FFmpeg VP8 decoder (handles all lossy VP8 WebP covers on 100% of PCs)
        const uint8_t* vp8_ptr = nullptr;
        size_t vp8_sz = 0;
        if (ExtractVp8Chunk(data, vp8_ptr, vp8_sz)) {
            QImage vp8_img = DecodeVp8WithFfmpeg(vp8_ptr, vp8_sz);
            if (!vp8_img.isNull()) {
                return vp8_img;
            }
        }
#ifdef _WIN32
        // 3) Windows WIC fallback (handles lossless VP8L / alpha VP8X when WebP Image Extension is installed)
        QImage wic_img = DecodeWebpWithWic(data);
        if (!wic_img.isNull()) {
            return wic_img;
        }
#endif
    }

    return {};
}

QPixmap DecodePixmapBytes(const QByteArray& data) {
    const QImage img = DecodeImageBytes(data);
    return img.isNull() ? QPixmap() : QPixmap::fromImage(img);
}

} // namespace StormImage
