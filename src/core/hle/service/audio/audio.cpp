// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <cstring>

#include "common/logging.h"
#include "core/core.h"
#include "core/hle/kernel/k_event.h"
#include "core/hle/kernel/k_readable_event.h"
#include "core/hle/service/audio/audio.h"
#include "core/hle/service/audio/nx2_audio_user_client.h"
#include "core/hle/service/audio/audio_controller.h"
#include "core/hle/service/audio/audio_in_manager.h"
#include "core/hle/service/audio/audio_out_manager.h"
#include "core/hle/service/audio/audio_renderer_manager.h"
#include "core/hle/service/audio/final_output_recorder_manager.h"
#include "core/hle/service/audio/final_output_recorder_manager_for_applet.h"
#include "core/hle/service/audio/hardware_opus_decoder_manager.h"
#include "core/hle/service/ipc_helpers.h"
#include "core/hle/service/kernel_helpers.h"
#include "core/hle/service/server_manager.h"
#include "core/hle/service/service.h"

namespace Service::Audio {

class IAudioOutManagerForApplet final : public ServiceFramework<IAudioOutManagerForApplet> {
public:
    explicit IAudioOutManagerForApplet(Core::System& system_)
        : ServiceFramework{system_, "audout:a"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, nullptr, "RequestSuspend"},
            {1, nullptr, "RequestResume"},
            {2, nullptr, "GetProcessMasterVolume"},
            {3, nullptr, "SetProcessMasterVolume"},
            {4, nullptr, "GetProcessRecordVolume"},
            {5, nullptr, "SetProcessRecordVolume"},
        };
        // clang-format on
        RegisterHandlers(functions);
    }
};

class IAudioSnoopManager final : public ServiceFramework<IAudioSnoopManager> {
public:
    explicit IAudioSnoopManager(Core::System& system_)
        : ServiceFramework{system_, "auddev"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, nullptr, "GetDspStatistics"},
            {1, nullptr, "GetAppletStateSummaries"},
            {2, nullptr, "SetDspStatisticsParameter"},
            {3, nullptr, "GetDspStatisticsParameter"},
            {6, nullptr, "GetDspUsage"},
        };
        // clang-format on
        RegisterHandlers(functions);
    }
};

class IAudioInManagerForApplet final : public ServiceFramework<IAudioInManagerForApplet> {
public:
    explicit IAudioInManagerForApplet(Core::System& system_)
        : ServiceFramework{system_, "audin:a"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, nullptr, "RequestSuspend"},
            {1, nullptr, "RequestResume"},
            {2, nullptr, "GetProcessMasterVolume"},
            {3, nullptr, "SetProcessMasterVolume"},
        };
        // clang-format on
        RegisterHandlers(functions);
    }
};

class IAudioRendererManagerForApplet final : public ServiceFramework<IAudioRendererManagerForApplet> {
public:
    explicit IAudioRendererManagerForApplet(Core::System& system_)
        : ServiceFramework{system_, "audren:a"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, nullptr, "RequestSuspend"},
            {1, nullptr, "RequestResume"},
            {2, nullptr, "GetProcessMasterVolume"},
            {3, nullptr, "SetProcessMasterVolume"},
            {4, nullptr, "RegisterAppletResourceUserId"},
            {5, nullptr, "UnregisterAppletResourceUserId"},
            {6, nullptr, "GetProcessRecordVolume"},
            {7, nullptr, "SetProcessRecordVolume"},
        };
        // clang-format on
        RegisterHandlers(functions);
    }
};

class IAudioOutManagerForDebugger final : public ServiceFramework<IAudioOutManagerForDebugger> {
public:
    explicit IAudioOutManagerForDebugger(Core::System& system_)
        : ServiceFramework{system_, "audout:d"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, nullptr, "RequestSuspend"},
            {1, nullptr, "RequestResume"},
        };
        // clang-format on
        RegisterHandlers(functions);
    }
};

class IAudioInManagerForDebugger final : public ServiceFramework<IAudioInManagerForDebugger> {
public:
    explicit IAudioInManagerForDebugger(Core::System& system_)
        : ServiceFramework{system_, "audin:d"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, nullptr, "RequestSuspend"},
            {1, nullptr, "RequestResume"},
        };
        // clang-format on
        RegisterHandlers(functions);
    }
};

class IFinalOutputRecorderManagerForDebugger final : public ServiceFramework<IFinalOutputRecorderManagerForDebugger> {
public:
    explicit IFinalOutputRecorderManagerForDebugger(Core::System& system_)
        : ServiceFramework{system_, "audrec:d"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, nullptr, "RequestSuspend"},
            {1, nullptr, "RequestResume"},
        };
        // clang-format on
        RegisterHandlers(functions);
    }
};

class IAudioRendererManagerForDebugger final : public ServiceFramework<IAudioRendererManagerForDebugger> {
public:
    explicit IAudioRendererManagerForDebugger(Core::System& system_)
        : ServiceFramework{system_, "audren:d"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, nullptr, "RequestSuspend"},
            {1, nullptr, "RequestResume"},
        };
        // clang-format on
        RegisterHandlers(functions);
    }
};

class IAudioSystemManagerForApplet final : public ServiceFramework<IAudioSystemManagerForApplet> {
public:
    explicit IAudioSystemManagerForApplet(Core::System& system_)
        : ServiceFramework{system_, "aud:a"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, nullptr, "RegisterAppletResourceUserId"},
            {1, nullptr, "UnregisterAppletResourceUserId"},
            {2, nullptr, "RequestSuspendAudio"},
            {3, nullptr, "RequestResumeAudio"},
            {4, nullptr, "GetAudioOutputProcessMasterVolume"},
            {5, nullptr, "SetAudioOutputProcessMasterVolume"},
            {6, nullptr, "GetAudioInputProcessMasterVolume"},
            {7, nullptr, "SetAudioInputProcessMasterVolume"},
            {8, nullptr, "GetAudioOutputProcessRecordVolume"},
            {9, nullptr, "SetAudioOutputProcessRecordVolume"},
            {10, nullptr, "GetAppletStateSummaries"},
        };
        // clang-format on
        RegisterHandlers(functions);
    }
};

class IAudioSystemManagerForDebugger final : public ServiceFramework<IAudioSystemManagerForDebugger> {
public:
    explicit IAudioSystemManagerForDebugger(Core::System& system_)
        : ServiceFramework{system_, "aud:d"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, nullptr, "RequestSuspendAudioForDebug"},
            {1, nullptr, "RequestResumeAudioForDebug"},
        };
        // clang-format on
        RegisterHandlers(functions);
    }
};

class IDevmgrUserSession final : public ServiceFramework<IDevmgrUserSession> {
public:
    explicit IDevmgrUserSession(Core::System& system_)
        : ServiceFramework{system_, "IDevmgrUserSession"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, &IDevmgrUserSession::ListVirtualDeviceNames, "ListVirtualDeviceNames"},
            {100, &IDevmgrUserSession::GetDefaultVirtualDeviceName, "GetDefaultVirtualDeviceName"},
            {200, &IDevmgrUserSession::GetDefaultCaptureDeviceName, "GetDefaultCaptureDeviceName"},
            {300, &IDevmgrUserSession::IsVirtualDeviceAvailable, "IsVirtualDeviceAvailable"},
            {401, &IDevmgrUserSession::IsVirtualDeviceStreamFormatSupported, "IsVirtualDeviceStreamFormatSupported"},
            {500, &IDevmgrUserSession::GetVirtualDeviceProfile, "GetVirtualDeviceProfile"},
            {600, &IDevmgrUserSession::ReturnSuccess, "Unknown600"},
            {700, &IDevmgrUserSession::ReturnSuccess, "Unknown700"},
            {800, &IDevmgrUserSession::ReturnSuccess, "Unknown800"},
            {900, &IDevmgrUserSession::ReturnSuccess, "Unknown900"},
            {1000, &IDevmgrUserSession::ReturnSuccess, "Unknown1000"},
            {1500, &IDevmgrUserSession::ReturnSuccess, "Unknown1500"},
            {1550, &IDevmgrUserSession::ReturnSuccess, "Unknown1550"},
            {1600, &IDevmgrUserSession::ReturnSuccess, "Unknown1600"},
            {2000, &IDevmgrUserSession::ReturnSuccess, "Unknown2000"},
            {2100, &IDevmgrUserSession::ReturnSuccess, "Unknown2100"},
            {2200, &IDevmgrUserSession::ReturnSuccess, "Unknown2200"},
            {2301, &IDevmgrUserSession::ReturnSuccess, "Unknown2301"},
        };
        // clang-format on
        RegisterHandlers(functions);
    }

private:
    static std::array<u8, 0x100> MakeDeviceNameBuffer() {
        std::array<u8, 0x100> name{};
        static constexpr char DefaultDeviceName[] = "AudioTvOutput";
        std::memcpy(name.data(), DefaultDeviceName, sizeof(DefaultDeviceName));
        return name;
    }

    void WriteDefaultDeviceName(HLERequestContext& ctx) const {
        if (!ctx.CanWriteBuffer()) {
            return;
        }
        const std::size_t write_size = ctx.GetWriteBufferSize();
        if (write_size == 0) {
            return;
        }
        const auto name = MakeDeviceNameBuffer();
        ctx.WriteBuffer(name.data(), (std::min)(write_size, name.size()));
    }

    void ListVirtualDeviceNames(HLERequestContext& ctx) {
        WriteDefaultDeviceName(ctx);
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(1U);
    }

    void GetDefaultVirtualDeviceName(HLERequestContext& ctx) {
        WriteDefaultDeviceName(ctx);
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetDefaultCaptureDeviceName(HLERequestContext& ctx) {
        WriteDefaultDeviceName(ctx);
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void IsVirtualDeviceAvailable(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u8>(1);
    }

    void IsVirtualDeviceStreamFormatSupported(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u8>(1);
    }

    void GetVirtualDeviceProfile(HLERequestContext& ctx) {
        if (ctx.CanWriteBuffer()) {
            const std::size_t buf_size = ctx.GetWriteBufferSize();
            if (buf_size >= 16) {
                std::array<u8, 0x228> profile{};
                constexpr u32 sample_rate = 48000U;
                constexpr u32 channel_count = 2U;
                constexpr u32 sample_format = 2U; // PCM16
                constexpr u64 period_ns = 5'000'000ULL;
                constexpr u32 frame_count = 240U;
                std::memcpy(profile.data() + 0x00, &sample_rate, sizeof(sample_rate));
                std::memcpy(profile.data() + 0x04, &channel_count, sizeof(channel_count));
                std::memcpy(profile.data() + 0x08, &sample_format, sizeof(sample_format));
                std::memcpy(profile.data() + 0x218, &period_ns, sizeof(period_ns));
                std::memcpy(profile.data() + 0x220, &frame_count, sizeof(frame_count));
                ctx.WriteBuffer(profile.data(), (std::min)(buf_size, profile.size()));
            }
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void ReturnSuccess(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }
};

class IAudioDeviceManagerUser final : public ServiceFramework<IAudioDeviceManagerUser> {
public:
    explicit IAudioDeviceManagerUser(Core::System& system_)
        : ServiceFramework{system_, "auddmg:u"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, &IAudioDeviceManagerUser::OpenUserSession, "OpenUserSession"},
            {1, &IAudioDeviceManagerUser::OpenUserSession, "OpenUserSession1"},
            {2, &IAudioDeviceManagerUser::OpenUserSession, "OpenUserSession2"},
        };
        // clang-format on
        RegisterHandlers(functions);
    }

private:
    void OpenUserSession(HLERequestContext& ctx) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            LOG_INFO(Service_Audio, "auddmg:u::OpenUserSession (cmd={}) called", ctx.GetCommand());
        }
        IPC::ResponseBuilder rb{ctx, 2, 0, 1};
        rb.Push(ResultSuccess);
        rb.PushIpcInterface<IDevmgrUserSession>(ctx, system);
    }
};

class IExternalStreamSession final : public ServiceFramework<IExternalStreamSession> {
public:
    explicit IExternalStreamSession(Core::System& system_)
        : ServiceFramework{system_, "IExternalStreamSession"},
          service_context{system_, "IExternalStreamSession"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, &IExternalStreamSession::Open, "Open"},
            {1, &IExternalStreamSession::ReturnSuccess, "Close"},
            {2, &IExternalStreamSession::GetState, "GetState"},
            {3, &IExternalStreamSession::GetGain, "GetGain"},
            {4, &IExternalStreamSession::ReturnSuccess, "SetGain"},
            {5, &IExternalStreamSession::AcquireStreamStateChangeEvent, "AcquireStreamStateChangeEvent"},
            {6, &IExternalStreamSession::ReturnSuccess, "ReleaseStreamStateChangeEvent"},
            {7, &IExternalStreamSession::AcquireStreamDataEvent, "AcquireStreamDataEvent"},
            {8, &IExternalStreamSession::ReturnSuccess, "ReleaseStreamDataEvent"},
            {9, &IExternalStreamSession::ReturnSuccess, "ClockStream"},
            {10, &IExternalStreamSession::GetFreeFrameCount, "GetFreeFrameCount"},
            {11, &IExternalStreamSession::GetFilledFrameCount, "GetFilledFrameCount"},
            {12, &IExternalStreamSession::ReturnSuccess, "RenameStream"},
        };
        // clang-format on
        RegisterHandlers(functions);

        stream_data_event = service_context.CreateEvent("audsmx:StreamDataEvent");
        state_change_event = service_context.CreateEvent("audsmx:StateChangeEvent");
        if (stream_data_event != nullptr) {
            stream_data_event->Signal(system.Kernel());
        }
        if (state_change_event != nullptr) {
            state_change_event->Signal(system.Kernel());
        }
    }

    ~IExternalStreamSession() override {
        service_context.CloseEvent(stream_data_event);
        service_context.CloseEvent(state_change_event);
    }

private:
    void Open(HLERequestContext& ctx) {
        if (stream_data_event != nullptr) {
            stream_data_event->Signal(system.Kernel());
        }
        if (state_change_event != nullptr) {
            state_change_event->Signal(system.Kernel());
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetState(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(1U);
    }

    void GetGain(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(0x3F800000U); // 1.0f
    }

    void AcquireStreamStateChangeEvent(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, state_change_event->GetReadableEvent());
    }

    void AcquireStreamDataEvent(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, stream_data_event->GetReadableEvent());
    }

    void GetFreeFrameCount(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(240U);
    }

    void GetFilledFrameCount(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(0U);
    }

    void ReturnSuccess(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    KernelHelpers::ServiceContext service_context;
    Kernel::KEvent* stream_data_event{};
    Kernel::KEvent* state_change_event{};
};

class ISysmixUserSession final : public ServiceFramework<ISysmixUserSession> {
public:
    explicit ISysmixUserSession(Core::System& system_)
        : ServiceFramework{system_, "ISysmixUserSession"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, &ISysmixUserSession::CreateExternalStream, "CreateExternalStream"},
            {1, &ISysmixUserSession::CreateExternalStream, "CreateExternalStream1"},
            {2, &ISysmixUserSession::ReturnSuccess, "DestroyExternalStream"},
            {3, &ISysmixUserSession::ReturnSuccess, "Unknown3"},
        };
        // clang-format on
        RegisterHandlers(functions);
    }

private:
    void CreateExternalStream(HLERequestContext& ctx) {
        const u32 stream_id = next_stream_id++;
        static bool logged = false;
        if (!logged) {
            logged = true;
            LOG_INFO(Service_Audio, "audsmx:u::CreateExternalStream (cmd={}) -> stream_id={}",
                     ctx.GetCommand(), stream_id);
        }
        IPC::ResponseBuilder rb{ctx, 3, 0, 1};
        rb.Push(ResultSuccess);
        rb.Push<u32>(stream_id);
        rb.PushIpcInterface<IExternalStreamSession>(ctx, system);
    }

    void ReturnSuccess(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    u32 next_stream_id{1};
};

class ISysmixUserSessionManager final : public ServiceFramework<ISysmixUserSessionManager> {
public:
    explicit ISysmixUserSessionManager(Core::System& system_)
        : ServiceFramework{system_, "audsmx:u"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, &ISysmixUserSessionManager::OpenUserSession, "OpenUserSession"},
            {1, &ISysmixUserSessionManager::OpenUserSession, "OpenUserSession1"},
        };
        // clang-format on
        RegisterHandlers(functions);
    }

private:
    void OpenUserSession(HLERequestContext& ctx) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            LOG_INFO(Service_Audio, "audsmx:u::OpenUserSession (cmd={}) called", ctx.GetCommand());
        }
        IPC::ResponseBuilder rb{ctx, 2, 0, 1};
        rb.Push(ResultSuccess);
        rb.PushIpcInterface<ISysmixUserSession>(ctx, system);
    }
};

void LoopProcess(Core::System& system) {
    auto server_manager = std::make_unique<ServerManager>(system);

    server_manager->RegisterNamedService("aud:a", std::make_shared<IAudioSystemManagerForApplet>(system), 30);
    server_manager->RegisterNamedService("aud:d", std::make_shared<IAudioSystemManagerForDebugger>(system), 30);

    server_manager->RegisterNamedService("audout:d", std::make_shared<IAudioOutManagerForDebugger>(system), 30);
    server_manager->RegisterNamedService("audin:d", std::make_shared<IAudioInManagerForDebugger>(system), 30);
    server_manager->RegisterNamedService("audrec:d", std::make_shared<IFinalOutputRecorderManagerForDebugger>(system), 30);
    server_manager->RegisterNamedService("audren:d", std::make_shared<IAudioRendererManagerForDebugger>(system), 30);

    server_manager->RegisterNamedService("audin:u", std::make_shared<IAudioInManager>(system), 30);
    server_manager->RegisterNamedService("audin:a", std::make_shared<IAudioInManagerForApplet>(system), 30);
    server_manager->RegisterNamedService("audout:u", std::make_shared<IAudioOutManager>(system), 30);
    server_manager->RegisterNamedService("audout:a", std::make_shared<IAudioOutManagerForApplet>(system), 30);
    server_manager->RegisterNamedService("auddev", std::make_shared<IAudioSnoopManager>(system), 30);
    // Depends on audout:u and audin:u on ctor!
    server_manager->RegisterNamedService("audctl", std::make_shared<IAudioController>(system), 30);
    server_manager->RegisterNamedService("audrec:a", std::make_shared<IFinalOutputRecorderManagerForApplet>(system), 30);
    server_manager->RegisterNamedService("audrec:u", std::make_shared<IFinalOutputRecorderManager>(system), 30);
    server_manager->RegisterNamedService("audren:u", std::make_shared<IAudioRendererManager>(system), 30);
    // Switch 2 audio entry point (nn::audio::CreateUserClientSessionByHipc), device manager, and sysmix.
    server_manager->RegisterNamedService("aud:u", std::make_shared<INx2AudioUserClient>(system), 30);
    server_manager->RegisterNamedService("auddmg:u", std::make_shared<IAudioDeviceManagerUser>(system), 30);
    server_manager->RegisterNamedService("audsmx:u", std::make_shared<ISysmixUserSessionManager>(system), 30);
    server_manager->RegisterNamedService("audren:a", std::make_shared<IAudioRendererManagerForApplet>(system), 30);
    server_manager->RegisterNamedService("hwopus", std::make_shared<IHardwareOpusDecoderManager>(system), 25);
    ServerManager::RunServer(std::move(server_manager));
}

} // namespace Service::Audio
