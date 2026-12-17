// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "common/settings.h"
#include "core/hle/kernel/k_event.h"
#include "core/hle/service/ipc_helpers.h"
#include "core/hle/service/omm/operation_mode_manager.h"

namespace Service::OMM {

namespace {

class ICradleFirmwareUpdater final : public ServiceFramework<ICradleFirmwareUpdater> {
public:
    explicit ICradleFirmwareUpdater(Core::System& system_)
        : ServiceFramework{system_, "ICradleFirmwareUpdater"},
          service_context{system_, "ICradleFirmwareUpdater"} {
        static const FunctionInfo functions[] = {
            {0, &ICradleFirmwareUpdater::Succeed, "StartUpdate"},
            {1, &ICradleFirmwareUpdater::Succeed, "FinishUpdate"},
            {2, &ICradleFirmwareUpdater::GetEvent, "GetUpdateEvent"},
            {3, &ICradleFirmwareUpdater::GetProgress, "GetUpdateProgress"},
        };
        RegisterHandlers(functions);
        event = service_context.CreateEvent("ICradleFirmwareUpdater:Event");
    }

    ~ICradleFirmwareUpdater() override {
        service_context.CloseEvent(event);
    }

private:
    void Succeed(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetEvent(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, event->GetReadableEvent());
    }

    void GetProgress(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 4};
        rb.Push(ResultSuccess);
        rb.Push<u32>(100);
        rb.Push<u32>(0);
    }

    KernelHelpers::ServiceContext service_context;
    Kernel::KEvent* event{};
};

} // namespace

IOperationModeManager::IOperationModeManager(Core::System& system_)
    : ServiceFramework{system_, "omm"}, service_context{system_, "omm"} {
    // clang-format off
    static const FunctionInfo functions[] = {
        {0, &IOperationModeManager::GetOperationMode, "GetOperationMode"},
        {1, &IOperationModeManager::GetOperationModeChangeEvent, "GetOperationModeChangeEvent"},
        {2, &IOperationModeManager::Succeed, "EnableAudioVisual"},
        {3, &IOperationModeManager::Succeed, "DisableAudioVisual"},
        {4, &IOperationModeManager::Succeed, "EnterSleepAndWait"},
        {5, &IOperationModeManager::GetCradleStatus, "GetCradleStatus"},
        {6, &IOperationModeManager::Succeed, "FadeInDisplay"},
        {7, &IOperationModeManager::Succeed, "FadeOutDisplay"},
        {8, &IOperationModeManager::GetCradleFwVersion, "GetCradleFwVersion"},
        {9, &IOperationModeManager::Succeed, "NotifyCecSettingsChanged"},
        {10, &IOperationModeManager::SetOperationModePolicy, "SetOperationModePolicy"},
        {11, &IOperationModeManager::GetDefaultDisplayResolution, "GetDefaultDisplayResolution"},
        {12, &IOperationModeManager::GetDefaultDisplayResolutionChangeEvent, "GetDefaultDisplayResolutionChangeEvent"},
        {13, &IOperationModeManager::Succeed, "UpdateDefaultDisplayResolution"},
        {14, &IOperationModeManager::ShouldSleepOnBoot, "ShouldSleepOnBoot"},
        {15, &IOperationModeManager::Succeed, "NotifyHdcpApplicationExecutionStarted"},
        {16, &IOperationModeManager::Succeed, "NotifyHdcpApplicationExecutionFinished"},
        {17, &IOperationModeManager::Succeed, "NotifyHdcpApplicationDrawingStarted"},
        {18, &IOperationModeManager::Succeed, "NotifyHdcpApplicationDrawingFinished"},
        {19, &IOperationModeManager::GetHdcpAuthenticationFailedEvent, "GetHdcpAuthenticationFailedEvent"},
        {20, &IOperationModeManager::GetHdcpAuthenticationFailedEmulationEnabled, "GetHdcpAuthenticationFailedEmulationEnabled"},
        {21, &IOperationModeManager::SetHdcpAuthenticationFailedEmulation, "SetHdcpAuthenticationFailedEmulation"},
        {22, &IOperationModeManager::GetHdcpStateChangeEvent, "GetHdcpStateChangeEvent"},
        {23, &IOperationModeManager::GetHdcpState, "GetHdcpState"},
        {24, &IOperationModeManager::Succeed, "ShowCardUpdateProcessing"},
        {25, &IOperationModeManager::Succeed, "SetApplicationCecSettingsAndNotifyChanged"},
        {26, &IOperationModeManager::GetOperationModeSystemInfo, "GetOperationModeSystemInfo"},
        {27, &IOperationModeManager::GetAppletFullAwakingSystemEvent, "GetAppletFullAwakingSystemEvent"},
        {28, &IOperationModeManager::CreateCradleFirmwareUpdater, "CreateCradleFirmwareUpdater"},
    };
    // clang-format on

    RegisterHandlers(functions);
    operation_mode_event = service_context.CreateEvent("omm:OperationMode");
    display_resolution_event = service_context.CreateEvent("omm:DisplayResolution");
    hdcp_failed_event = service_context.CreateEvent("omm:HdcpFailed");
    hdcp_state_event = service_context.CreateEvent("omm:HdcpState");
    full_awakening_event = service_context.CreateEvent("omm:FullAwakening");
}

IOperationModeManager::~IOperationModeManager() {
    service_context.CloseEvent(operation_mode_event);
    service_context.CloseEvent(display_resolution_event);
    service_context.CloseEvent(hdcp_failed_event);
    service_context.CloseEvent(hdcp_state_event);
    service_context.CloseEvent(full_awakening_event);
}

void IOperationModeManager::GetOperationMode(HLERequestContext& ctx) {
    const u8 mode = Settings::IsDockedMode() ? 1 : 0;
    IPC::ResponseBuilder rb{ctx, 3};
    rb.Push(ResultSuccess);
    rb.Push<u8>(mode);
}

void IOperationModeManager::GetOperationModeChangeEvent(HLERequestContext& ctx) {
    IPC::ResponseBuilder rb{ctx, 2, 1};
    rb.Push(ResultSuccess);
    rb.PushCopyObjects(ctx, operation_mode_event->GetReadableEvent());
}

void IOperationModeManager::Succeed(HLERequestContext& ctx) {
    IPC::ResponseBuilder rb{ctx, 2};
    rb.Push(ResultSuccess);
}

void IOperationModeManager::GetCradleStatus(HLERequestContext& ctx) {
    const u32 status = Settings::IsDockedMode() ? 1U : 0U;
    IPC::ResponseBuilder rb{ctx, 3};
    rb.Push(ResultSuccess);
    rb.Push<u32>(status);
}

void IOperationModeManager::GetCradleFwVersion(HLERequestContext& ctx) {
    const u32 version = Settings::IsCurrentProgramSwitch2() ? 0x02000000U : 0x01000000U;
    IPC::ResponseBuilder rb{ctx, 4};
    rb.Push(ResultSuccess);
    rb.Push<u32>(version);
    rb.Push<u32>(0);
}

void IOperationModeManager::SetOperationModePolicy(HLERequestContext& ctx) {
    IPC::ResponseBuilder rb{ctx, 2};
    rb.Push(ResultSuccess);
}

void IOperationModeManager::GetDefaultDisplayResolution(HLERequestContext& ctx) {
    const bool docked = Settings::IsDockedMode();
    const bool is_sw2 = Settings::IsCurrentProgramSwitch2();
    const s32 width = is_sw2 ? (docked ? 3840 : 1920) : (docked ? 1920 : 1280);
    const s32 height = is_sw2 ? (docked ? 2160 : 1080) : (docked ? 1080 : 720);
    IPC::ResponseBuilder rb{ctx, 4};
    rb.Push(ResultSuccess);
    rb.Push<s32>(width);
    rb.Push<s32>(height);
}

void IOperationModeManager::GetDefaultDisplayResolutionChangeEvent(HLERequestContext& ctx) {
    IPC::ResponseBuilder rb{ctx, 2, 1};
    rb.Push(ResultSuccess);
    rb.PushCopyObjects(ctx, display_resolution_event->GetReadableEvent());
}

void IOperationModeManager::ShouldSleepOnBoot(HLERequestContext& ctx) {
    IPC::ResponseBuilder rb{ctx, 3};
    rb.Push(ResultSuccess);
    rb.Push(false);
}

void IOperationModeManager::GetHdcpAuthenticationFailedEvent(HLERequestContext& ctx) {
    IPC::ResponseBuilder rb{ctx, 2, 1};
    rb.Push(ResultSuccess);
    rb.PushCopyObjects(ctx, hdcp_failed_event->GetReadableEvent());
}

void IOperationModeManager::GetHdcpAuthenticationFailedEmulationEnabled(HLERequestContext& ctx) {
    IPC::ResponseBuilder rb{ctx, 3};
    rb.Push(ResultSuccess);
    rb.Push(hdcp_emulation_enabled);
}

void IOperationModeManager::SetHdcpAuthenticationFailedEmulation(HLERequestContext& ctx) {
    IPC::RequestParser rp{ctx};
    hdcp_emulation_enabled = rp.Pop<bool>();
    IPC::ResponseBuilder rb{ctx, 2};
    rb.Push(ResultSuccess);
}

void IOperationModeManager::GetHdcpStateChangeEvent(HLERequestContext& ctx) {
    IPC::ResponseBuilder rb{ctx, 2, 1};
    rb.Push(ResultSuccess);
    rb.PushCopyObjects(ctx, hdcp_state_event->GetReadableEvent());
}

void IOperationModeManager::GetHdcpState(HLERequestContext& ctx) {
    IPC::ResponseBuilder rb{ctx, 3};
    rb.Push(ResultSuccess);
    rb.Push<u32>(0);
}

void IOperationModeManager::GetOperationModeSystemInfo(HLERequestContext& ctx) {
    const u32 info = Settings::IsCurrentProgramSwitch2()
                         ? (Settings::IsDockedMode() ? 0x3U : 0x1U)
                         : 0U;
    IPC::ResponseBuilder rb{ctx, 3};
    rb.Push(ResultSuccess);
    rb.Push<u32>(info);
}

void IOperationModeManager::GetAppletFullAwakingSystemEvent(HLERequestContext& ctx) {
    IPC::ResponseBuilder rb{ctx, 2, 1};
    rb.Push(ResultSuccess);
    rb.PushCopyObjects(ctx, full_awakening_event->GetReadableEvent());
}

void IOperationModeManager::CreateCradleFirmwareUpdater(HLERequestContext& ctx) {
    IPC::ResponseBuilder rb{ctx, 2, 0, 1};
    rb.Push(ResultSuccess);
    rb.PushIpcInterface<ICradleFirmwareUpdater>(ctx, system);
}

} // namespace Service::OMM
