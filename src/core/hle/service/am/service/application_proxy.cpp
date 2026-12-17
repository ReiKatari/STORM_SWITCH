// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2024 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "core/hle/service/am/service/applet_common_functions.h"
#include "core/hle/service/am/service/application_functions.h"
#include "core/hle/service/am/service/application_proxy.h"
#include "core/hle/service/am/service/audio_controller.h"
#include "core/hle/service/am/service/common_state_getter.h"
#include "core/hle/service/am/service/debug_functions.h"
#include "core/hle/service/am/service/display_controller.h"
#include "common/settings.h"
#include "core/hle/service/am/service/graphics_scale_controller.h"
#include "core/hle/service/am/service/graphics_scaling_parameters_functions.h"
#include "core/hle/service/am/service/performance_functions.h"
#include "core/hle/service/am/service/library_applet_creator.h"
#include "core/hle/service/am/service/process_winding_controller.h"
#include "core/hle/service/am/service/self_controller.h"
#include "core/hle/service/am/service/window_controller.h"
#include "core/hle/service/cmif_serialization.h"
#include "core/hle/kernel/k_event.h"
#include "core/hle/service/am/applet.h"
#include "core/hle/service/ipc_helpers.h"
#include "core/hle/service/kernel_helpers.h"
#include "core/hle/service/nx2_stub_interface.h"

namespace Service::AM {
namespace {

class INx2ApplicationExtensionController final
    : public ServiceFramework<INx2ApplicationExtensionController> {
public:
    explicit INx2ApplicationExtensionController(Core::System& system_, const char* name,
                                                std::shared_ptr<Applet> applet)
        : ServiceFramework{system_, name},
          service_context{system_, name},
          m_applet{std::move(applet)} {
        static const FunctionInfo functions[] = {
            {0, &INx2ApplicationExtensionController::GetEvent, "GetEvent"},
            {1, &INx2ApplicationExtensionController::GetModeFlags, "GetModeFlags"},
            {2, &INx2ApplicationExtensionController::SetEnabled, "SetEnabled"},
            {10, &INx2ApplicationExtensionController::GetDisplayCapabilities, "GetDisplayCapabilities"},
            {20, &INx2ApplicationExtensionController::Succeed, "NotifyState"},
        };
        RegisterHandlers(functions);
        event = service_context.CreateEvent(fmt::format("{}:Event", name));
    }
    ~INx2ApplicationExtensionController() override { service_context.CloseEvent(event); }
private:
    void GetEvent(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, event->GetReadableEvent());
    }
    void GetModeFlags(HLERequestContext& ctx) {
        const u32 flags = Settings::IsCurrentProgramSwitch2()
                              ? (Settings::IsDockedMode() ? 0x3U : 0x1U)
                              : 0U;
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(flags);
    }
    void SetEnabled(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        enabled = rp.Pop<bool>();
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }
    void GetDisplayCapabilities(HLERequestContext& ctx) {
        const bool docked = Settings::IsDockedMode();
        const u32 width = docked ? 3840U : 1920U;
        const u32 height = docked ? 2160U : 1080U;
        IPC::ResponseBuilder rb{ctx, 5};
        rb.Push(ResultSuccess);
        rb.Push<u32>(width);
        rb.Push<u32>(height);
        rb.Push<u32>(Settings::values.enable_hdr10.GetValue() ? 1U : 0U);
    }
    void Succeed(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }
    KernelHelpers::ServiceContext service_context;
    Kernel::KEvent* event{};
    std::shared_ptr<Applet> m_applet;
    bool enabled{false};
};

} // namespace

IApplicationProxy::IApplicationProxy(Core::System& system_, std::shared_ptr<Applet> applet,
                                     Kernel::KProcess* process, WindowSystem& window_system)
    : ServiceFramework{system_, "IApplicationProxy"},
      m_window_system{window_system}, m_process{process}, m_applet{std::move(applet)} {
    // clang-format off
    static const FunctionInfo functions[] = {
        {0, D<&IApplicationProxy::GetCommonStateGetter>, "GetCommonStateGetter"},
        {1, D<&IApplicationProxy::GetSelfController>, "GetSelfController"},
        {2, D<&IApplicationProxy::GetWindowController>, "GetWindowController"},
        {3, D<&IApplicationProxy::GetAudioController>, "GetAudioController"},
        {4, D<&IApplicationProxy::GetDisplayController>, "GetDisplayController"},
        {10, D<&IApplicationProxy::GetProcessWindingController>, "GetProcessWindingController"},
        {11, D<&IApplicationProxy::GetLibraryAppletCreator>, "GetLibraryAppletCreator"},
        {20, D<&IApplicationProxy::GetApplicationFunctions>, "GetApplicationFunctions"},
        // Switch 2-only getters; see nx2_stub_interface.h.
        {40, &IApplicationProxy::DispatchCmd40, "GetPerformanceFunctions"},
        {50, &IApplicationProxy::GetNx2Interface, "Nx2Getter50"},
        {60, &IApplicationProxy::DispatchCmd60, "GetGraphicsScalingParametersFunctions"},
        {70, &IApplicationProxy::GetNx2Interface, "Nx2Getter70"},
        {80, &IApplicationProxy::GetNx2Interface, "Nx2Getter80"},
        {90, &IApplicationProxy::GetNx2Interface, "Nx2Getter90"},
        {1000, D<&IApplicationProxy::GetDebugFunctions>, "GetDebugFunctions"},
    };
    // clang-format on

    RegisterHandlers(functions);
}

IApplicationProxy::~IApplicationProxy() = default;

Result IApplicationProxy::GetGraphicsScaleController(
    Out<SharedPointer<IGraphicsScaleController>> out_controller) {
    LOG_DEBUG(Service_AM, "called");
    *out_controller = std::make_shared<IGraphicsScaleController>(system, m_applet);
    R_SUCCEED();
}

void IApplicationProxy::DispatchCmd40(HLERequestContext& ctx) {
    (this->*D<&IApplicationProxy::GetPerformanceFunctions>)(ctx);
}

void IApplicationProxy::DispatchCmd60(HLERequestContext& ctx) {
    if (Settings::IsCurrentProgramSwitch2()) {
        (this->*D<&IApplicationProxy::GetGraphicsScaleController>)(ctx);
        return;
    }
    (this->*D<&IApplicationProxy::GetGraphicsScalingParametersFunctions>)(ctx);
}

Result IApplicationProxy::GetPerformanceFunctions(
    Out<SharedPointer<IPerformanceFunctions>> out_functions) {
    LOG_DEBUG(Service_AM, "called");
    *out_functions = std::make_shared<IPerformanceFunctions>(system);
    R_SUCCEED();
}

Result IApplicationProxy::GetGraphicsScalingParametersFunctions(
    Out<SharedPointer<IGraphicsScalingParametersFunctions>> out_functions) {
    LOG_DEBUG(Service_AM, "called");
    *out_functions = std::make_shared<IGraphicsScalingParametersFunctions>(system, m_applet);
    R_SUCCEED();
}

void IApplicationProxy::GetNx2Interface(HLERequestContext& ctx) {
    const char* name = "nx2:IApplicationProxy::Sub";
    switch (ctx.GetCommand()) {
    case 50: name = "nx2:IGameChatOverlayController"; break;
    case 70: name = "nx2:IDisplayExtensionController"; break;
    case 80: name = "nx2:IPerformanceExtensionController"; break;
    case 90: name = "nx2:ISystemOverlayController"; break;
    default:
        ReturnNx2StubInterface(system, ctx, "IApplicationProxy");
        return;
    }
    IPC::ResponseBuilder rb{ctx, 2, 0, 1};
    rb.Push(ResultSuccess);
    rb.PushIpcInterface<INx2ApplicationExtensionController>(ctx, system, name, m_applet);
}

Result IApplicationProxy::GetAudioController(
    Out<SharedPointer<IAudioController>> out_audio_controller) {
    LOG_DEBUG(Service_AM, "called");
    *out_audio_controller = std::make_shared<IAudioController>(system);
    R_SUCCEED();
}

Result IApplicationProxy::GetDisplayController(
    Out<SharedPointer<IDisplayController>> out_display_controller) {
    LOG_DEBUG(Service_AM, "called");
    *out_display_controller = std::make_shared<IDisplayController>(system, m_applet);
    R_SUCCEED();
}

Result IApplicationProxy::GetProcessWindingController(
    Out<SharedPointer<IProcessWindingController>> out_process_winding_controller) {
    LOG_DEBUG(Service_AM, "called");
    *out_process_winding_controller = std::make_shared<IProcessWindingController>(system, m_applet);
    R_SUCCEED();
}

Result IApplicationProxy::GetDebugFunctions(
    Out<SharedPointer<IDebugFunctions>> out_debug_functions) {
    LOG_DEBUG(Service_AM, "called");
    *out_debug_functions = std::make_shared<IDebugFunctions>(system);
    R_SUCCEED();
}

Result IApplicationProxy::GetWindowController(
    Out<SharedPointer<IWindowController>> out_window_controller) {
    LOG_DEBUG(Service_AM, "called");
    *out_window_controller = std::make_shared<IWindowController>(system, m_applet, m_window_system);
    R_SUCCEED();
}

Result IApplicationProxy::GetSelfController(
    Out<SharedPointer<ISelfController>> out_self_controller) {
    LOG_DEBUG(Service_AM, "called");
    *out_self_controller = std::make_shared<ISelfController>(system, m_applet, m_process);
    R_SUCCEED();
}

Result IApplicationProxy::GetCommonStateGetter(
    Out<SharedPointer<ICommonStateGetter>> out_common_state_getter) {
    LOG_DEBUG(Service_AM, "called");
    *out_common_state_getter = std::make_shared<ICommonStateGetter>(system, m_applet);
    R_SUCCEED();
}

Result IApplicationProxy::GetLibraryAppletCreator(
    Out<SharedPointer<ILibraryAppletCreator>> out_library_applet_creator) {
    LOG_DEBUG(Service_AM, "called");
    *out_library_applet_creator =
        std::make_shared<ILibraryAppletCreator>(system, m_applet, m_window_system);
    R_SUCCEED();
}

Result IApplicationProxy::GetApplicationFunctions(
    Out<SharedPointer<IApplicationFunctions>> out_application_functions) {
    LOG_DEBUG(Service_AM, "called");
    *out_application_functions = std::make_shared<IApplicationFunctions>(system, m_applet);
    R_SUCCEED();
}

} // namespace Service::AM
