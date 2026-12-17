// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2024 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <optional>
#include "common/math_util.h"
#include "core/hle/service/cmif_types.h"
#include "core/hle/service/nvnflinger/ui/fence.h"
#include "core/hle/service/service.h"
#include "core/hle/service/vi/shared_buffer_manager.h"
#include "core/hle/service/vi/vi_types.h"

namespace Service::VI {

class Container;
class IDp2hdmiController;

class ISystemDisplayService final : public ServiceFramework<ISystemDisplayService> {
public:
    explicit ISystemDisplayService(Core::System& system_, std::shared_ptr<Container> container);
    ~ISystemDisplayService() override;

private:
    Result GetLayerZ(Out<u64> out_z_value, u64 layer_id);
    Result SetLayerZ(u64 layer_id, u64 z_value);
    Result SetLayerVisibility(bool visible, u64 layer_id);
    Result ListDisplayModes(Out<u64> out_count, u64 display_id,
                            OutArray<DisplayMode, BufferAttr_HipcMapAlias> out_display_modes);
    Result ListDisplayRgbRanges(Out<u64> out_count, u64 display_id,
                                OutArray<u32, BufferAttr_HipcMapAlias> out_rgb_ranges);
    Result ListDisplayContentTypes(Out<u64> out_count, u64 display_id,
                                   OutArray<u32, BufferAttr_HipcMapAlias> out_content_types);
    Result GetDisplayMode(Out<DisplayMode> out_display_mode, u64 display_id);
    Result SetDisplayMode(DisplayMode display_mode, u64 display_id);
    Result GetDisplayContentType(Out<u32> out_content_type, u64 display_id);
    Result SetDisplayContentType(u32 content_type, u64 display_id);
    Result GetDisplayRgbRange(Out<u32> out_rgb_range, u64 display_id);
    Result SetDisplayRgbRange(u32 rgb_range, u64 display_id);
    Result GetDisplayCmuMode(Out<u32> out_cmu_mode, u64 display_id);
    Result SetDisplayCmuMode(u32 cmu_mode, u64 display_id);
    Result GetDisplayGamma(Out<f32> out_gamma, u64 display_id);
    Result SetDisplayGamma(f32 gamma, u64 display_id);
    Result GetDp2hdmiController(Out<SharedPointer<IDp2hdmiController>> out_controller);

    Result GetSharedBufferMemoryHandleId(
        Out<s32> out_nvmap_handle, Out<u64> out_size,
        OutLargeData<SharedMemoryPoolLayout, BufferAttr_HipcMapAlias> out_pool_layout,
        u64 buffer_id, ClientAppletResourceUserId aruid);
    Result OpenSharedLayer(u64 layer_id);
    Result ConnectSharedLayer(u64 layer_id);
    Result GetSharedFrameBufferAcquirableEvent(OutCopyHandle<Kernel::KReadableEvent> out_event,
                                               u64 layer_id);
    Result AcquireSharedFrameBuffer(Out<android::Fence> out_fence,
                                    Out<std::array<s32, 4>> out_slots, Out<s64> out_target_slot,
                                    u64 layer_id);
    Result PresentSharedFrameBuffer(android::Fence fence, Common::Rectangle<s32> crop_region,
                                    u32 window_transform, s32 swap_interval, u64 layer_id,
                                    s64 surface_id);
    Result CancelSharedFrameBuffer(u64 layer_id, s64 slot);

private:
    const std::shared_ptr<Container> m_container;
    std::optional<DisplayMode> m_custom_display_mode{};
    u32 m_rgb_range{0};
    u32 m_content_type{1};
    u32 m_cmu_mode{0};
    f32 m_gamma{2.2f};
};

} // namespace Service::VI
