// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "core/core.h"
#include "core/hle/service/audio/audio_controller.h"
#include "core/hle/service/audio/audio_in_manager.h"
#include "core/hle/service/audio/audio_out_manager.h"
#include "core/hle/service/audio/audio_renderer_manager.h"
#include "core/hle/service/audio/final_output_recorder_manager.h"
#include "core/hle/service/ipc_helpers.h"
#include "core/hle/service/service.h"
#include "core/hle/service/sm/sm.h"

namespace Service::Audio {

// Switch 2 "aud:u" (nn::audio::CreateUserClientSessionByHipc). The SDK reaches the Switch 1
// audio interfaces through it: command 2 returns an object used exactly like
// IAudioRendererManager (vtable slot 1 = GetWorkBufferSize with a Switch 1 parameter block), so
// it is backed by Eden's audren:u implementation. Command 1 is nn::audio::OpenAudioOut's
// manager, called like IAudioOutManager (slot 1 = OpenAudioOut), backed by audout:u. The nx2: name
// keeps unknown commands auto-stubbed and logged.
class INx2AudioUserClient final : public ServiceFramework<INx2AudioUserClient> {
public:
    explicit INx2AudioUserClient(Core::System& system_)
        : ServiceFramework{system_, "nx2:aud:u"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {1, &INx2AudioUserClient::GetAudioOutManager, "GetAudioOutManager"},
            {2, &INx2AudioUserClient::GetAudioRendererManager, "GetAudioRendererManager"},
            {3, &INx2AudioUserClient::GetAudioInManager, "GetAudioInManager"},
            {4, &INx2AudioUserClient::GetFinalOutputRecorderManager, "GetFinalOutputRecorderManager"},
            {5, &INx2AudioUserClient::GetAudioController, "GetAudioController"},
            {6, &INx2AudioUserClient::GetSpatialAudioCapability, "GetSpatialAudioCapability"},
            {7, &INx2AudioUserClient::GetHeadphoneSpatialAudioMode, "GetHeadphoneSpatialAudioMode"},
            {8, &INx2AudioUserClient::SetHeadphoneSpatialAudioMode, "SetHeadphoneSpatialAudioMode"},
        };
        // clang-format on
        RegisterHandlers(functions);
    }

private:
    template <typename T>
    std::shared_ptr<T> SharedManager(const char* name) {
        auto manager = system.ServiceManager().GetService<T>(name);
        if (!manager) {
            LOG_ERROR(Service_Audio, "Switch 2 aud:u: {} not registered, using private manager",
                      name);
            manager = std::make_shared<T>(system);
        }
        return manager;
    }

    void GetAudioOutManager(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u32 arg = rp.Pop<u32>();
        LOG_INFO(Service_Audio, "Switch 2 aud:u 1 arg={}, returning shared audout:u", arg);
        IPC::ResponseBuilder rb{ctx, 2, 0, 1};
        rb.Push(ResultSuccess);
        rb.PushIpcInterface<IAudioOutManager>(ctx, SharedManager<IAudioOutManager>("audout:u"));
    }

    void GetAudioRendererManager(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u32 arg = rp.Pop<u32>();
        LOG_INFO(Service_Audio, "Switch 2 aud:u 2 arg={}, returning shared audren:u", arg);
        IPC::ResponseBuilder rb{ctx, 2, 0, 1};
        rb.Push(ResultSuccess);
        rb.PushIpcInterface<IAudioRendererManager>(
            ctx, SharedManager<IAudioRendererManager>("audren:u"));
    }

    void GetAudioInManager(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u32 arg = rp.Pop<u32>();
        LOG_INFO(Service_Audio, "Switch 2 aud:u 3 arg={}, returning shared audin:u", arg);
        IPC::ResponseBuilder rb{ctx, 2, 0, 1};
        rb.Push(ResultSuccess);
        rb.PushIpcInterface<IAudioInManager>(ctx, SharedManager<IAudioInManager>("audin:u"));
    }

    void GetFinalOutputRecorderManager(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u32 arg = rp.Pop<u32>();
        LOG_INFO(Service_Audio, "Switch 2 aud:u 4 arg={}, returning shared audrec:u", arg);
        IPC::ResponseBuilder rb{ctx, 2, 0, 1};
        rb.Push(ResultSuccess);
        rb.PushIpcInterface<IFinalOutputRecorderManager>(
            ctx, SharedManager<IFinalOutputRecorderManager>("audrec:u"));
    }

    void GetAudioController(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u32 arg = rp.Pop<u32>();
        LOG_INFO(Service_Audio, "Switch 2 aud:u 5 arg={}, returning shared audctl", arg);
        IPC::ResponseBuilder rb{ctx, 2, 0, 1};
        rb.Push(ResultSuccess);
        rb.PushIpcInterface<IAudioController>(ctx, SharedManager<IAudioController>("audctl"));
    }

    void GetSpatialAudioCapability(HLERequestContext& ctx) {
        LOG_DEBUG(Service_Audio, "Switch 2 aud:u GetSpatialAudioCapability");
        IPC::ResponseBuilder rb{ctx, 4};
        rb.Push(ResultSuccess);
        rb.Push<u32>(1); // 3D spatial / HRTF supported
        rb.Push<u32>(6); // max spatial channels
    }

    void GetHeadphoneSpatialAudioMode(HLERequestContext& ctx) {
        LOG_DEBUG(Service_Audio, "Switch 2 aud:u GetHeadphoneSpatialAudioMode mode={}",
                  headphone_spatial_mode);
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(headphone_spatial_mode);
    }

    void SetHeadphoneSpatialAudioMode(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        headphone_spatial_mode = rp.Pop<u32>();
        LOG_DEBUG(Service_Audio, "Switch 2 aud:u SetHeadphoneSpatialAudioMode mode={}",
                  headphone_spatial_mode);
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    u32 headphone_spatial_mode{0};
};

} // namespace Service::Audio
