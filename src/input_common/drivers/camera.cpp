// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstring>
#include <fmt/ranges.h>

#include "common/param_package.h"
#include "input_common/drivers/camera.h"

namespace InputCommon {
constexpr PadIdentifier identifier = {
    .guid = Common::UUID{},
    .port = 0,
    .pad = 0,
};

Camera::Camera(std::string input_engine_) : InputEngine(std::move(input_engine_)) {
    PreSetController(identifier);
}

void Camera::SetCameraData(std::size_t width, std::size_t height, std::span<const u32> data) {
    const std::size_t desired_width = getImageWidth();
    const std::size_t desired_height = getImageHeight();
    status.data.resize(desired_width * desired_height);

    // Resize image to desired format
    for (std::size_t y = 0; y < desired_height; y++) {
        for (std::size_t x = 0; x < desired_width; x++) {
            const std::size_t pixel_index = y * desired_width + x;
            const std::size_t old_x = width * x / desired_width;
            const std::size_t old_y = height * y / desired_height;
            const std::size_t data_pixel_index = old_y * width + old_x;
            status.data[pixel_index] = static_cast<u8>(data[data_pixel_index] & 0xFF);
        }
    }

    SetCamera(identifier, status);
}

std::size_t Camera::getImageWidth() const {
    switch (status.format) {
    case Common::Input::CameraFormat::Size320x240:
        return 320;
    case Common::Input::CameraFormat::Size160x120:
        return 160;
    case Common::Input::CameraFormat::Size80x60:
        return 80;
    case Common::Input::CameraFormat::Size40x30:
        return 40;
    case Common::Input::CameraFormat::Size20x15:
        return 20;
    case Common::Input::CameraFormat::None:
    default:
        return 0;
    }
}

std::size_t Camera::getImageHeight() const {
    switch (status.format) {
    case Common::Input::CameraFormat::Size320x240:
        return 240;
    case Common::Input::CameraFormat::Size160x120:
        return 120;
    case Common::Input::CameraFormat::Size80x60:
        return 60;
    case Common::Input::CameraFormat::Size40x30:
        return 30;
    case Common::Input::CameraFormat::Size20x15:
        return 15;
    case Common::Input::CameraFormat::None:
    default:
        return 0;
    }
}

Common::Input::DriverResult Camera::SetCameraFormat(
    [[maybe_unused]] const PadIdentifier& identifier_,
    const Common::Input::CameraFormat camera_format) {
    status.format = camera_format;
    return Common::Input::DriverResult::Success;
}

std::size_t Camera::CalculateUvcFrameByteSize(u32 width, u32 height, UvcPixelFormat format) {
    const std::size_t pixels = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    switch (format) {
    case UvcPixelFormat::Rgb24:
        return pixels * 3;
    case UvcPixelFormat::Rgba32:
        return pixels * 4;
    case UvcPixelFormat::Nv12:
        return pixels + (pixels / 2);
    case UvcPixelFormat::None:
    default:
        return 0;
    }
}

void Camera::SetUvcFormat(u32 width, u32 height, UvcPixelFormat format) {
    std::scoped_lock lk{uvc_mutex};
    uvc_width = width > 0 ? width : 1280;
    uvc_height = height > 0 ? height : 720;
    uvc_format = format != UvcPixelFormat::None ? format : UvcPixelFormat::Nv12;
}

void Camera::SetUvcFrame(u32 width, u32 height, UvcPixelFormat format, std::span<const u8> data,
                         u64 timestamp_ns) {
    const std::size_t expected = CalculateUvcFrameByteSize(width, height, format);
    if (expected == 0 || data.size() < expected) {
        return;
    }

    std::scoped_lock lk{uvc_mutex};
    uvc_width = width;
    uvc_height = height;
    uvc_format = format;

    UvcCameraFrame frame{};
    frame.width = width;
    frame.height = height;
    frame.format = format;
    frame.sequence = ++uvc_sequence;
    frame.timestamp_ns = timestamp_ns;
    frame.data.assign(data.begin(), data.begin() + static_cast<std::ptrdiff_t>(expected));

    latest_uvc_frame = frame;
    if (uvc_ring.size() >= MaxUvcRingFrames) {
        uvc_ring.pop_front();
    }
    uvc_ring.push_back(std::move(frame));
}

bool Camera::PopUvcFrame(UvcCameraFrame& out_frame) {
    std::scoped_lock lk{uvc_mutex};
    if (uvc_ring.empty()) {
        return false;
    }
    out_frame = std::move(uvc_ring.front());
    uvc_ring.pop_front();
    return true;
}

bool Camera::GetLatestUvcFrame(UvcCameraFrame& out_frame) const {
    std::scoped_lock lk{uvc_mutex};
    if (latest_uvc_frame.data.empty()) {
        return false;
    }
    out_frame = latest_uvc_frame;
    return true;
}

void Camera::GenerateSyntheticUvcFrame(u32 width, u32 height, UvcPixelFormat format,
                                       u64 frame_index) {
    if (width == 0 || height == 0 || format == UvcPixelFormat::None) {
        return;
    }
    const std::size_t byte_size = CalculateUvcFrameByteSize(width, height, format);
    std::vector<u8> buffer(byte_size);

    if (format == UvcPixelFormat::Nv12) {
        const std::size_t y_size = static_cast<std::size_t>(width) * height;
        const u8 y_val = static_cast<u8>(64 + ((frame_index * 3) % 128));
        std::fill_n(buffer.begin(), y_size, y_val);
        u8* uv = buffer.data() + y_size;
        const u32 uv_h = height / 2;
        const u32 uv_w = width / 2;
        for (u32 row = 0; row < uv_h; ++row) {
            for (u32 col = 0; col < uv_w; ++col) {
                const std::size_t idx = (static_cast<std::size_t>(row) * uv_w + col) * 2;
                uv[idx] = static_cast<u8>(96 + ((col + frame_index) % 64));
                uv[idx + 1] = static_cast<u8>(144 - ((row + frame_index) % 48));
            }
        }
    } else {
        const std::size_t stride = format == UvcPixelFormat::Rgba32 ? 4 : 3;
        const u32 shift = static_cast<u32>(frame_index * 4);
        for (u32 y = 0; y < height; ++y) {
            for (u32 x = 0; x < width; ++x) {
                const std::size_t idx = (static_cast<std::size_t>(y) * width + x) * stride;
                const u32 bar = ((x + shift) * 6) / width;
                buffer[idx + 0] = (bar % 3 == 0) ? 200 : 40;
                buffer[idx + 1] = (bar % 3 == 1) ? 200 : 40;
                buffer[idx + 2] = (bar % 3 == 2) ? 200 : 40;
                if (stride == 4) {
                    buffer[idx + 3] = 255;
                }
            }
        }
    }

    SetUvcFrame(width, height, format, buffer, frame_index * 33'333'333ULL);
}

u32 Camera::GetUvcWidth() const {
    std::scoped_lock lk{uvc_mutex};
    return uvc_width;
}

u32 Camera::GetUvcHeight() const {
    std::scoped_lock lk{uvc_mutex};
    return uvc_height;
}

UvcPixelFormat Camera::GetUvcFormat() const {
    std::scoped_lock lk{uvc_mutex};
    return uvc_format;
}

} // namespace InputCommon
