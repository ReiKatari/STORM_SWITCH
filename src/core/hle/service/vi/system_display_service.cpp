// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2024 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <vector>

#include "common/settings.h"
#include "core/hle/service/cmif_serialization.h"
#include "core/hle/service/vi/conductor.h"
#include "core/hle/service/vi/container.h"
#include "core/hle/service/vi/system_display_service.h"
#include "core/hle/service/vi/vi_types.h"

namespace Service::VI {

class IDp2hdmiController final : public ServiceFramework<IDp2hdmiController> {
public:
    explicit IDp2hdmiController(Core::System& system_)
        : ServiceFramework{system_, "IDp2hdmiController"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, D<&IDp2hdmiController::GetHdmiVersion>, "GetHdmiVersion"},
            {1, D<&IDp2hdmiController::GetHdrCapability>, "GetHdrCapability"},
            {2, D<&IDp2hdmiController::GetSupportedModes>, "GetSupportedModes"},
        };
        // clang-format on
        RegisterHandlers(functions);
    }

private:
    Result GetHdmiVersion(Out<u32> out_version) {
        // HDMI 2.1 on Switch 2 dock, HDMI 2.0 on Switch 1
        *out_version = Settings::IsCurrentProgramSwitch2() ? 21U : 20U;
        R_SUCCEED();
    }

    Result GetHdrCapability(Out<u32> out_hdr_caps, Out<u32> out_max_nits) {
        const bool hdr = Settings::IsCurrentProgramSwitch2() && Settings::values.enable_hdr10.GetValue();
        *out_hdr_caps = hdr ? 1U : 0U;
        *out_max_nits = hdr ? 1000U : 0U;
        R_SUCCEED();
    }

    Result GetSupportedModes(Out<u32> out_mode_flags) {
        *out_mode_flags = Settings::IsCurrentProgramSwitch2() ? 0x1FU : 0x03U;
        R_SUCCEED();
    }
};

namespace {

DisplayMode ResolveDefaultSwitch2Mode() {
    const f32 target_hz = Conductor::GetActiveRefreshRateHz();
    if (!Settings::IsDockedMode()) {
        return {.width = 1920, .height = 1080, .refresh_rate = target_hz >= 90.f ? 120.f : 60.f, .unknown = 0};
    }

    std::string mode_str;
    if (const char* forced = Settings::GetDebugOverride("EDEN_VI2_MAX_RESOLUTION_MODE")) {
        mode_str = forced;
    } else {
        mode_str = Settings::values.nx2_vi2_max_resolution_mode.GetValue();
    }

    if (mode_str == "4" || mode_str == "1440p") {
        return {.width = 2560, .height = 1440, .refresh_rate = target_hz >= 90.f ? 120.f : 60.f, .unknown = 0};
    }
    if (mode_str == "2" || mode_str == "1080p") {
        return {.width = 1920, .height = 1080, .refresh_rate = target_hz >= 90.f ? 120.f : 60.f, .unknown = 0};
    }
    if (mode_str == "1" || mode_str == "720p") {
        return {.width = 1280, .height = 720, .refresh_rate = 60.f, .unknown = 0};
    }
    if (target_hz >= 120.f && mode_str != "8" && mode_str != "4k" && mode_str != "2160p") {
        return {.width = 2560, .height = 1440, .refresh_rate = 120.f, .unknown = 0};
    }
    return {.width = 3840, .height = 2160, .refresh_rate = 60.f, .unknown = 0};
}

} // namespace

ISystemDisplayService::ISystemDisplayService(Core::System& system_,
                                             std::shared_ptr<Container> container)
    : ServiceFramework{system_, "ISystemDisplayService"}, m_container{std::move(container)} {
    // clang-format off
    static const FunctionInfo functions[] = {
        {1200, nullptr, "GetZOrderCountMin"},
        {1202, nullptr, "GetZOrderCountMax"},
        {1203, nullptr, "GetDisplayLogicalResolution"},
        {1204, nullptr, "SetDisplayMagnification"},
        {2201, nullptr, "SetLayerPosition"},
        {2203, nullptr, "SetLayerSize"},
        {2204, D<&ISystemDisplayService::GetLayerZ>, "GetLayerZ"},
        {2205, D<&ISystemDisplayService::SetLayerZ>, "SetLayerZ"},
        {2207, D<&ISystemDisplayService::SetLayerVisibility>, "SetLayerVisibility"},
        {2209, nullptr, "SetLayerAlpha"},
        {2210, nullptr, "SetLayerPositionAndSize"},
        {2312, nullptr, "CreateStrayLayer"},
        {2400, nullptr, "OpenIndirectLayer"},
        {2401, nullptr, "CloseIndirectLayer"},
        {2402, nullptr, "FlipIndirectLayer"},
        {3000, D<&ISystemDisplayService::ListDisplayModes>, "ListDisplayModes"},
        {3001, D<&ISystemDisplayService::ListDisplayRgbRanges>, "ListDisplayRgbRanges"},
        {3002, D<&ISystemDisplayService::ListDisplayContentTypes>, "ListDisplayContentTypes"},
        {3200, D<&ISystemDisplayService::GetDisplayMode>, "GetDisplayMode"},
        {3201, D<&ISystemDisplayService::SetDisplayMode>, "SetDisplayMode"},
        {3202, nullptr, "GetDisplayUnderscan"},
        {3203, nullptr, "SetDisplayUnderscan"},
        {3204, D<&ISystemDisplayService::GetDisplayContentType>, "GetDisplayContentType"},
        {3205, D<&ISystemDisplayService::SetDisplayContentType>, "SetDisplayContentType"},
        {3206, D<&ISystemDisplayService::GetDisplayRgbRange>, "GetDisplayRgbRange"},
        {3207, D<&ISystemDisplayService::SetDisplayRgbRange>, "SetDisplayRgbRange"},
        {3208, D<&ISystemDisplayService::GetDisplayCmuMode>, "GetDisplayCmuMode"},
        {3209, D<&ISystemDisplayService::SetDisplayCmuMode>, "SetDisplayCmuMode"},
        {3210, nullptr, "GetDisplayContrastRatio"},
        {3211, nullptr, "SetDisplayContrastRatio"},
        {3214, D<&ISystemDisplayService::GetDisplayGamma>, "GetDisplayGamma"},
        {3215, D<&ISystemDisplayService::SetDisplayGamma>, "SetDisplayGamma"},
        {3216, nullptr, "GetDisplayCmuLuma"},
        {3217, nullptr, "SetDisplayCmuLuma"},
        {3218, nullptr, "SetDisplayCrcMode"},
        {6013, nullptr, "GetLayerPresentationSubmissionTimestamps"},
        {8225, D<&ISystemDisplayService::GetSharedBufferMemoryHandleId>, "GetSharedBufferMemoryHandleId"},
        {8250, D<&ISystemDisplayService::OpenSharedLayer>, "OpenSharedLayer"},
        {8251, nullptr, "CloseSharedLayer"},
        {8252, D<&ISystemDisplayService::ConnectSharedLayer>, "ConnectSharedLayer"},
        {8253, nullptr, "DisconnectSharedLayer"},
        {8254, D<&ISystemDisplayService::AcquireSharedFrameBuffer>, "AcquireSharedFrameBuffer"},
        {8255, D<&ISystemDisplayService::PresentSharedFrameBuffer>, "PresentSharedFrameBuffer"},
        {8256, D<&ISystemDisplayService::GetSharedFrameBufferAcquirableEvent>, "GetSharedFrameBufferAcquirableEvent"},
        {8257, nullptr, "FillSharedFrameBufferColor"},
        {8258, D<&ISystemDisplayService::CancelSharedFrameBuffer>, "CancelSharedFrameBuffer"},
        {9000, D<&ISystemDisplayService::GetDp2hdmiController>, "GetDp2hdmiController"},
    };
    // clang-format on
    RegisterHandlers(functions);
}

ISystemDisplayService::~ISystemDisplayService() = default;

Result ISystemDisplayService::GetLayerZ(Out<u64> out_z_value, u64 layer_id) {
    LOG_DEBUG(Service_VI, "called. layer_id={}", layer_id);
    s32 z{};
    const auto res = m_container->GetLayerZIndex(layer_id, &z);
    R_TRY(res);
    *out_z_value = static_cast<u64>(z);
    R_SUCCEED();
}

Result ISystemDisplayService::SetLayerZ(u64 layer_id, u64 z_value) {
    LOG_DEBUG(Service_VI, "called. layer_id={}, z_value={}", layer_id, z_value);
    R_RETURN(m_container->SetLayerZIndex(layer_id, static_cast<s32>(z_value)));
}

Result ISystemDisplayService::SetLayerVisibility(bool visible, u64 layer_id) {
    LOG_DEBUG(Service_VI, "called, layer_id={}, visible={}", layer_id, visible);
    R_RETURN(m_container->SetLayerVisibility(layer_id, visible));
}

Result ISystemDisplayService::ListDisplayModes(
    Out<u64> out_count, u64 display_id,
    OutArray<DisplayMode, BufferAttr_HipcMapAlias> out_display_modes) {
    LOG_DEBUG(Service_VI, "called, display_id={}", display_id);

    if (!Settings::IsCurrentProgramSwitch2()) {
        if (!out_display_modes.empty()) {
            out_display_modes[0] = {
                .width = 1920,
                .height = 1080,
                .refresh_rate = 60.f,
                .unknown = {},
            };
            *out_count = 1;
        } else {
            *out_count = 0;
        }
        R_SUCCEED();
    }

    static constexpr std::array<DisplayMode, 6> docked_modes{{
        {.width = 3840, .height = 2160, .refresh_rate = 60.f, .unknown = 0},
        {.width = 2560, .height = 1440, .refresh_rate = 120.f, .unknown = 0},
        {.width = 1920, .height = 1080, .refresh_rate = 120.f, .unknown = 0},
        {.width = 2560, .height = 1440, .refresh_rate = 60.f, .unknown = 0},
        {.width = 1920, .height = 1080, .refresh_rate = 60.f, .unknown = 0},
        {.width = 1280, .height = 720, .refresh_rate = 60.f, .unknown = 0},
    }};
    static constexpr std::array<DisplayMode, 3> handheld_modes{{
        {.width = 1920, .height = 1080, .refresh_rate = 120.f, .unknown = 0},
        {.width = 1920, .height = 1080, .refresh_rate = 60.f, .unknown = 0},
        {.width = 1280, .height = 720, .refresh_rate = 60.f, .unknown = 0},
    }};

    const bool docked = Settings::IsDockedMode();
    const u64 available = docked ? docked_modes.size() : handheld_modes.size();
    const u64 count = (std::min<u64>)(available, out_display_modes.size());
    const DisplayMode* src = docked ? docked_modes.data() : handheld_modes.data();
    for (u64 i = 0; i < count; ++i) {
        out_display_modes[i] = src[i];
    }
    *out_count = count;
    R_SUCCEED();
}

Result ISystemDisplayService::ListDisplayRgbRanges(
    Out<u64> out_count, u64 display_id, OutArray<u32, BufferAttr_HipcMapAlias> out_rgb_ranges) {
    LOG_DEBUG(Service_VI, "called, display_id={}", display_id);
    static constexpr std::array<u32, 3> ranges{{0, 1, 2}}; // Auto, Full, Limited
    const u64 count = (std::min<u64>)(ranges.size(), out_rgb_ranges.size());
    for (u64 i = 0; i < count; ++i) {
        out_rgb_ranges[i] = ranges[i];
    }
    *out_count = count;
    R_SUCCEED();
}

Result ISystemDisplayService::ListDisplayContentTypes(
    Out<u64> out_count, u64 display_id,
    OutArray<u32, BufferAttr_HipcMapAlias> out_content_types) {
    LOG_DEBUG(Service_VI, "called, display_id={}", display_id);
    static constexpr std::array<u32, 4> types{{0, 1, 2, 3}}; // Graphics, Game, Cinema, Photo
    const u64 count = (std::min<u64>)(types.size(), out_content_types.size());
    for (u64 i = 0; i < count; ++i) {
        out_content_types[i] = types[i];
    }
    *out_count = count;
    R_SUCCEED();
}

Result ISystemDisplayService::GetDisplayMode(Out<DisplayMode> out_display_mode, u64 display_id) {
    LOG_DEBUG(Service_VI, "called, display_id={}", display_id);

    if (m_custom_display_mode.has_value()) {
        *out_display_mode = *m_custom_display_mode;
        R_SUCCEED();
    }

    if (Settings::IsCurrentProgramSwitch2()) {
        *out_display_mode = ResolveDefaultSwitch2Mode();
        R_SUCCEED();
    }

    if (Settings::IsDockedMode()) {
        out_display_mode->width = static_cast<u32>(DisplayResolution::DockedWidth);
        out_display_mode->height = static_cast<u32>(DisplayResolution::DockedHeight);
    } else {
        out_display_mode->width = static_cast<u32>(DisplayResolution::UndockedWidth);
        out_display_mode->height = static_cast<u32>(DisplayResolution::UndockedHeight);
    }

    out_display_mode->refresh_rate = 60.f;
    out_display_mode->unknown = 0;
    R_SUCCEED();
}

Result ISystemDisplayService::SetDisplayMode(DisplayMode display_mode, u64 display_id) {
    LOG_INFO(Service_VI, "SetDisplayMode display_id={} {}x{}@{}Hz", display_id,
             display_mode.width, display_mode.height, display_mode.refresh_rate);
    m_custom_display_mode = display_mode;
    Conductor::SetActiveRefreshRateHz(display_mode.refresh_rate);
    R_SUCCEED();
}

Result ISystemDisplayService::GetDisplayContentType(Out<u32> out_content_type, u64 display_id) {
    LOG_DEBUG(Service_VI, "called, display_id={}", display_id);
    *out_content_type = m_content_type;
    R_SUCCEED();
}

Result ISystemDisplayService::SetDisplayContentType(u32 content_type, u64 display_id) {
    LOG_DEBUG(Service_VI, "called, content_type={}, display_id={}", content_type, display_id);
    m_content_type = content_type;
    R_SUCCEED();
}

Result ISystemDisplayService::GetDisplayRgbRange(Out<u32> out_rgb_range, u64 display_id) {
    LOG_DEBUG(Service_VI, "called, display_id={}", display_id);
    *out_rgb_range = m_rgb_range;
    R_SUCCEED();
}

Result ISystemDisplayService::SetDisplayRgbRange(u32 rgb_range, u64 display_id) {
    LOG_DEBUG(Service_VI, "called, rgb_range={}, display_id={}", rgb_range, display_id);
    m_rgb_range = rgb_range;
    R_SUCCEED();
}

Result ISystemDisplayService::GetDisplayCmuMode(Out<u32> out_cmu_mode, u64 display_id) {
    LOG_DEBUG(Service_VI, "called, display_id={}", display_id);
    if (Settings::IsCurrentProgramSwitch2() && Settings::values.enable_hdr10.GetValue() &&
        m_cmu_mode == 0) {
        *out_cmu_mode = 1;
        R_SUCCEED();
    }
    *out_cmu_mode = m_cmu_mode;
    R_SUCCEED();
}

Result ISystemDisplayService::SetDisplayCmuMode(u32 cmu_mode, u64 display_id) {
    LOG_DEBUG(Service_VI, "called, cmu_mode={}, display_id={}", cmu_mode, display_id);
    m_cmu_mode = cmu_mode;
    R_SUCCEED();
}

Result ISystemDisplayService::GetDisplayGamma(Out<f32> out_gamma, u64 display_id) {
    LOG_DEBUG(Service_VI, "called, display_id={}", display_id);
    *out_gamma = m_gamma;
    R_SUCCEED();
}

Result ISystemDisplayService::SetDisplayGamma(f32 gamma, u64 display_id) {
    LOG_DEBUG(Service_VI, "called, gamma={}, display_id={}", gamma, display_id);
    m_gamma = gamma;
    R_SUCCEED();
}

Result ISystemDisplayService::GetDp2hdmiController(
    Out<SharedPointer<IDp2hdmiController>> out_controller) {
    LOG_DEBUG(Service_VI, "called");
    *out_controller = std::make_shared<IDp2hdmiController>(system);
    R_SUCCEED();
}

Result ISystemDisplayService::GetSharedBufferMemoryHandleId(
    Out<s32> out_nvmap_handle, Out<u64> out_size,
    OutLargeData<SharedMemoryPoolLayout, BufferAttr_HipcMapAlias> out_pool_layout, u64 buffer_id,
    ClientAppletResourceUserId aruid) {
    LOG_INFO(Service_VI, "called. buffer_id={}, aruid={:#x}", buffer_id, aruid.pid);

    R_RETURN(m_container->GetSharedBufferManager()->GetSharedBufferMemoryHandleId(
        out_size, out_nvmap_handle, out_pool_layout, buffer_id, aruid.pid));
}

Result ISystemDisplayService::OpenSharedLayer(u64 layer_id) {
    LOG_INFO(Service_VI, "(STUBBED) called. layer_id={}", layer_id);
    R_SUCCEED();
}

Result ISystemDisplayService::ConnectSharedLayer(u64 layer_id) {
    LOG_INFO(Service_VI, "(STUBBED) called. layer_id={}", layer_id);
    R_SUCCEED();
}

Result ISystemDisplayService::AcquireSharedFrameBuffer(Out<android::Fence> out_fence,
                                                       Out<std::array<s32, 4>> out_slots,
                                                       Out<s64> out_target_slot, u64 layer_id) {
    LOG_DEBUG(Service_VI, "called");
    R_RETURN(m_container->GetSharedBufferManager()->AcquireSharedFrameBuffer(
        out_fence, *out_slots, out_target_slot, layer_id));
}

Result ISystemDisplayService::PresentSharedFrameBuffer(android::Fence fence,
                                                       Common::Rectangle<s32> crop_region,
                                                       u32 window_transform, s32 swap_interval,
                                                       u64 layer_id, s64 surface_id) {
    LOG_DEBUG(Service_VI, "called");
    R_RETURN(m_container->GetSharedBufferManager()->PresentSharedFrameBuffer(
        fence, crop_region, window_transform, swap_interval, layer_id, surface_id));
}

Result ISystemDisplayService::GetSharedFrameBufferAcquirableEvent(
    OutCopyHandle<Kernel::KReadableEvent> out_event, u64 layer_id) {
    LOG_DEBUG(Service_VI, "called");
    R_RETURN(m_container->GetSharedBufferManager()->GetSharedFrameBufferAcquirableEvent(out_event,
                                                                                        layer_id));
}

Result ISystemDisplayService::CancelSharedFrameBuffer(u64 layer_id, s64 slot) {
    LOG_DEBUG(Service_VI, "called");
    R_RETURN(m_container->GetSharedBufferManager()->CancelSharedFrameBuffer(layer_id, slot));
}

} // namespace Service::VI
