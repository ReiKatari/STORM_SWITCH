// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <deque>
#include <mutex>
#include <span>
#include <vector>

#include "input_common/input_engine.h"

namespace InputCommon {

enum class UvcPixelFormat : u32 {
    None = 0,
    Rgb24 = 1,
    Rgba32 = 2,
    Nv12 = 3,
};

struct UvcCameraFrame {
    u32 width{};
    u32 height{};
    UvcPixelFormat format{UvcPixelFormat::None};
    u64 sequence{};
    u64 timestamp_ns{};
    std::vector<u8> data{};
};

/**
 * Handles both Switch 1 Joy-Con IR camera frames and Switch 2 UVC RGB/NV12 color camera frames.
 */
class Camera final : public InputEngine {
public:
    explicit Camera(std::string input_engine_);

    void SetCameraData(std::size_t width, std::size_t height, std::span<const u32> data);

    std::size_t getImageWidth() const;
    std::size_t getImageHeight() const;

    Common::Input::DriverResult SetCameraFormat(const PadIdentifier& identifier_,
                                                Common::Input::CameraFormat camera_format) override;

    void SetUvcFormat(u32 width, u32 height, UvcPixelFormat format);
    void SetUvcFrame(u32 width, u32 height, UvcPixelFormat format, std::span<const u8> data,
                     u64 timestamp_ns = 0);
    bool PopUvcFrame(UvcCameraFrame& out_frame);
    bool GetLatestUvcFrame(UvcCameraFrame& out_frame) const;
    void GenerateSyntheticUvcFrame(u32 width, u32 height, UvcPixelFormat format, u64 frame_index);

    u32 GetUvcWidth() const;
    u32 GetUvcHeight() const;
    UvcPixelFormat GetUvcFormat() const;

    static std::size_t CalculateUvcFrameByteSize(u32 width, u32 height, UvcPixelFormat format);

private:
    static constexpr std::size_t MaxUvcRingFrames = 4;

    Common::Input::CameraStatus status{};
    mutable std::mutex uvc_mutex{};
    u32 uvc_width{1280};
    u32 uvc_height{720};
    UvcPixelFormat uvc_format{UvcPixelFormat::Nv12};
    u64 uvc_sequence{0};
    std::deque<UvcCameraFrame> uvc_ring{};
    UvcCameraFrame latest_uvc_frame{};
};

} // namespace InputCommon
