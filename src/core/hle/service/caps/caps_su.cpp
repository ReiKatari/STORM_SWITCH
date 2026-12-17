// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstring>
#include <span>

#include "common/logging.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/hle/service/caps/caps_manager.h"
#include "core/hle/service/caps/caps_su.h"
#include "core/hle/service/caps/caps_types.h"
#include "core/hle/service/cmif_serialization.h"
#include "core/hle/service/ipc_helpers.h"
#include "video_core/renderer_base.h"

namespace Service::Capture {

namespace {

std::pair<std::size_t, std::size_t> InferImageDimensionsFromBuffer(std::size_t byte_size) {
    struct ResolutionCandidate {
        std::size_t width;
        std::size_t height;
    };
    static constexpr ResolutionCandidate candidates[] = {
        {1280, 720},
        {1920, 1080},
        {2560, 1440},
        {3840, 2160},
    };
    for (const auto& candidate : candidates) {
        if (byte_size == candidate.width * candidate.height * 4) {
            return {candidate.width, candidate.height};
        }
    }
    return {1280, 720};
}

void DownscaleRgbaToAlbum720p(std::span<const u8> src, std::size_t src_w, std::size_t src_h,
                              std::vector<u8>& dst) {
    constexpr std::size_t dst_w = 1280;
    constexpr std::size_t dst_h = 720;
    dst.resize(dst_w * dst_h * 4);
    if (src.size() < src_w * src_h * 4 || src_w == 0 || src_h == 0) {
        std::memset(dst.data(), 0, dst.size());
        return;
    }
    for (std::size_t y = 0; y < dst_h; ++y) {
        const std::size_t sy = (y * src_h) / dst_h;
        for (std::size_t x = 0; x < dst_w; ++x) {
            const std::size_t sx = (x * src_w) / dst_w;
            const std::size_t s_idx = (sy * src_w + sx) * 4;
            const std::size_t d_idx = (y * dst_w + x) * 4;
            std::memcpy(dst.data() + d_idx, src.data() + s_idx, 4);
        }
    }
}

} // namespace

IScreenShotApplicationService::IScreenShotApplicationService(
    Core::System& system_, std::shared_ptr<AlbumManager> album_manager)
    : ServiceFramework{system_, "caps:su"}, manager{album_manager} {
    // clang-format off
    static const FunctionInfo functions[] = {
        {32, C<&IScreenShotApplicationService::SetShimLibraryVersion>, "SetShimLibraryVersion"},
        {201, nullptr, "SaveScreenShot"},
        {203, C<&IScreenShotApplicationService::SaveScreenShotEx0>, "SaveScreenShotEx0"},
        {205, C<&IScreenShotApplicationService::SaveScreenShotEx1>, "SaveScreenShotEx1"},
        {210, &IScreenShotApplicationService::SaveScreenShotEx2, "SaveScreenShotEx2"},
    };
    // clang-format on

    RegisterHandlers(functions);
}

IScreenShotApplicationService::~IScreenShotApplicationService() = default;

std::pair<std::size_t, std::size_t> IScreenShotApplicationService::GetScreenshotDimensions() const {
    if (!Settings::IsCurrentProgramSwitch2()) {
        return {base_screenshot_width, base_screenshot_height};
    }
    if (!Settings::IsDockedMode()) {
        return {1920, 1080};
    }
    std::string mode_str;
    if (const char* forced = Settings::GetDebugOverride("EDEN_VI2_MAX_RESOLUTION_MODE")) {
        mode_str = forced;
    } else {
        mode_str = Settings::values.nx2_vi2_max_resolution_mode.GetValue();
    }
    if (mode_str == "4" || mode_str == "1440p") {
        return {2560, 1440};
    }
    if (mode_str == "2" || mode_str == "1080p") {
        return {1920, 1080};
    }
    if (mode_str == "1" || mode_str == "720p") {
        return {1280, 720};
    }
    return {3840, 2160};
}

Result IScreenShotApplicationService::SetShimLibraryVersion(ShimLibraryVersion library_version,
                                                            ClientAppletResourceUserId aruid) {
    LOG_WARNING(Service_Capture, "(STUBBED) called. library_version={}, applet_resource_user_id={}",
                library_version, aruid.pid);
    R_SUCCEED();
}

Result IScreenShotApplicationService::SaveScreenShotEx0(
    Out<ApplicationAlbumEntry> out_entry, const ScreenShotAttribute& attribute,
    AlbumReportOption report_option, ClientAppletResourceUserId aruid,
    InBuffer<BufferAttr_HipcMapTransferAllowsNonSecure | BufferAttr_HipcMapAlias>
        image_data_buffer) {
    LOG_INFO(Service_Capture,
             "called, report_option={}, image_data_buffer_size={}, applet_resource_user_id={}",
             report_option, image_data_buffer.size(), aruid.pid);

    manager->FlipVerticallyOnWrite(false);
    const auto [src_w, src_h] = InferImageDimensionsFromBuffer(image_data_buffer.size());
    if (src_w != base_screenshot_width || src_h != base_screenshot_height) {
        std::vector<u8> scaled;
        DownscaleRgbaToAlbum720p(image_data_buffer, src_w, src_h, scaled);
        R_RETURN(manager->SaveScreenShot(*out_entry, attribute, report_option, scaled, aruid.pid));
    }
    R_RETURN(manager->SaveScreenShot(*out_entry, attribute, report_option, image_data_buffer,
                                     aruid.pid));
}

Result IScreenShotApplicationService::SaveScreenShotEx1(
    Out<ApplicationAlbumEntry> out_entry, const ScreenShotAttribute& attribute,
    AlbumReportOption report_option, ClientAppletResourceUserId aruid,
    const InLargeData<ApplicationData, BufferAttr_HipcMapAlias> app_data_buffer,
    const InBuffer<BufferAttr_HipcMapTransferAllowsNonSecure | BufferAttr_HipcMapAlias>
        image_data_buffer) {
    LOG_INFO(Service_Capture,
             "called, report_option={}, image_data_buffer_size={}, applet_resource_user_id={}",
             report_option, image_data_buffer.size(), aruid.pid);

    manager->FlipVerticallyOnWrite(false);
    const auto [src_w, src_h] = InferImageDimensionsFromBuffer(image_data_buffer.size());
    if (src_w != base_screenshot_width || src_h != base_screenshot_height) {
        std::vector<u8> scaled;
        DownscaleRgbaToAlbum720p(image_data_buffer, src_w, src_h, scaled);
        R_RETURN(manager->SaveScreenShot(*out_entry, attribute, report_option, *app_data_buffer,
                                         scaled, aruid.pid));
    }
    R_RETURN(manager->SaveScreenShot(*out_entry, attribute, report_option, *app_data_buffer,
                                     image_data_buffer, aruid.pid));
}

void IScreenShotApplicationService::SaveScreenShotEx2(HLERequestContext& ctx) {
    IPC::RequestParser rp{ctx};
    const auto attribute = rp.PopRaw<ScreenShotAttribute>();
    const auto report_option = rp.PopEnum<AlbumReportOption>();
    const auto aruid = rp.Pop<u64>();

    const auto x_count = ctx.BufferDescriptorX().size();
    std::vector<u8> raw_image;
    if (x_count > 0) {
        const auto buf = ctx.ReadBuffer(x_count - 1);
        raw_image.assign(buf.begin(), buf.end());
    } else if (!ctx.BufferDescriptorC().empty()) {
        const auto buf = ctx.ReadBuffer(0);
        raw_image.assign(buf.begin(), buf.end());
    }

    ApplicationData app_data{};
    bool has_app_data = false;
    if (x_count >= 2) {
        const auto app_buf = ctx.ReadBuffer(0);
        if (app_buf.size() >= sizeof(ApplicationData)) {
            std::memcpy(&app_data, app_buf.data(), sizeof(ApplicationData));
            has_app_data = true;
        }
    }

    LOG_INFO(Service_Capture,
             "SaveScreenShotEx2 called, report_option={}, image_size={}, aruid={:#x}, buffers={}",
             report_option, raw_image.size(), aruid, x_count);

    manager->FlipVerticallyOnWrite(false);
    ApplicationAlbumEntry out_entry{};
    Result res = ResultSuccess;
    if (!raw_image.empty()) {
        const auto [src_w, src_h] = InferImageDimensionsFromBuffer(raw_image.size());
        std::span<const u8> save_span{raw_image};
        std::vector<u8> scaled;
        if (src_w != base_screenshot_width || src_h != base_screenshot_height) {
            DownscaleRgbaToAlbum720p(raw_image, src_w, src_h, scaled);
            save_span = scaled;
        }
        res = has_app_data
                  ? manager->SaveScreenShot(out_entry, attribute, report_option, app_data,
                                            save_span, aruid)
                  : manager->SaveScreenShot(out_entry, attribute, report_option, save_span, aruid);
    }

    IPC::ResponseBuilder rb{ctx, 2 + static_cast<u32>(sizeof(ApplicationAlbumEntry) / 4)};
    rb.Push(res);
    rb.PushRaw(out_entry);
}

void IScreenShotApplicationService::CaptureAndSaveScreenshot(AlbumReportOption report_option) {
    auto& renderer = system.Renderer();
    const auto [width, height] = GetScreenshotDimensions();
    image_data.resize(width * height * bytes_per_pixel);

    Layout::FramebufferLayout layout =
        Layout::DefaultFrameLayout(static_cast<u32>(width), static_cast<u32>(height));

    const Capture::ScreenShotAttribute attribute{
        .unknown_0{},
        .orientation = Capture::AlbumImageOrientation::None,
        .unknown_1{},
        .unknown_2{},
        .pad163{},
    };

    renderer.RequestScreenshot(
        image_data.data(),
        [attribute, report_option, width, height, this](bool invert_y) {
            // Convert from BGRA to RGBA
            for (std::size_t i = 0; i < image_data.size(); i += bytes_per_pixel) {
                const u8 temp = image_data[i];
                image_data[i] = image_data[i + 2];
                image_data[i + 2] = temp;
            }

            Capture::ApplicationAlbumEntry entry{};
            manager->FlipVerticallyOnWrite(invert_y);
            if (width != base_screenshot_width || height != base_screenshot_height) {
                DownscaleRgbaToAlbum720p(image_data, width, height, downscaled_image_data);
                manager->SaveScreenShot(entry, attribute, report_option, downscaled_image_data, {});
            } else {
                manager->SaveScreenShot(entry, attribute, report_option, image_data, {});
            }
        },
        layout);
}

} // namespace Service::Capture
