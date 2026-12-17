// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <tuple>
#include "common/assert.h"
#include "common/scope_exit.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/core_timing.h"
#include "core/hle/kernel/k_client_port.h"
#include "core/hle/kernel/k_client_session.h"
#include "core/hle/kernel/k_port.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/kernel/k_resource_limit.h"
#include "core/hle/kernel/k_scoped_resource_reservation.h"
#include "core/hle/kernel/k_server_port.h"
#include "core/hle/kernel/k_server_session.h"
#include "core/hle/kernel/k_session.h"
#include "core/hle/kernel/k_thread.h"
#include "core/hle/kernel/kernel.h"
#include "core/hle/result.h"
#include "core/hle/service/cmif_types.h"
#include "core/hle/service/hle_ipc.h"
#include "core/hle/service/ipc_helpers.h"
#include "core/hle/service/nx2_streamplay.h"
#include "core/hle/service/nx2_stub_interface.h"
#include "core/hle/service/server_manager.h"
#include "core/hle/service/sm/sm.h"
#include "core/hle/service/sm/sm_controller.h"

namespace Service::SM {

constexpr Result ResultInvalidClient(ErrorModule::SM, 2);
constexpr Result ResultAlreadyRegistered(ErrorModule::SM, 4);
constexpr Result ResultInvalidServiceName(ErrorModule::SM, 6);
constexpr Result ResultNotRegistered(ErrorModule::SM, 7);
constexpr Result ResultNotAllowed(ErrorModule::SM, 8);

ServiceManager::ServiceManager(Kernel::KernelCore& kernel_) : kernel{kernel_} {
    controller_interface = std::make_unique<Controller>(kernel.System());
}

ServiceManager::~ServiceManager() {
    NotifyShutdown();
    for (auto& [name, port] : service_ports) {
        port->Close(kernel);
    }

    if (deferral_event) {
        deferral_event->Close(kernel);
    }
}

void ServiceManager::NotifyShutdown() {
    {
        std::scoped_lock lk{lock};
    }
    service_registered_cv.notify_all();
}

void ServiceManager::WaitForService(std::unique_lock<std::mutex>& l,
                                    const std::string& name) const {
    using namespace std::literals::chrono_literals;
    const auto is_ready = [&] {
        return registered_services.find(name) != registered_services.end() ||
               kernel.IsShuttingDown();
    };
    if (is_ready()) {
        return;
    }

    auto* const thread = Kernel::GetCurrentThreadPointer(kernel);
    const bool single_core_guest_fiber = !kernel.IsMulticore() && thread != nullptr &&
                                         thread->GetHostContext() != nullptr &&
                                         kernel.System().CoreTiming().IsRunning();
    if (single_core_guest_fiber) {
        // Single-core guest fibers share one host thread and must yield cooperatively
        // rather than blocking the host thread on a host condition variable.
        while (!is_ready()) {
            l.unlock();
            Kernel::Svc::SleepThread(kernel.System(), 0);
            l.lock();
        }
        return;
    }

    // G-08: Wait event-driven on service_registered_cv (signaled immediately by
    // RegisterService and NotifyShutdown) instead of polling with 5-10ms sleeps.
    while (!is_ready()) {
        service_registered_cv.wait_for(l, 25ms, is_ready);
    }
}

void ServiceManager::InvokeControlRequest(HLERequestContext& context) {
    controller_interface->InvokeRequest(context);
}

static Result ValidateServiceName(const std::string& name) {
    if (name.empty() || name.size() > 8) {
        LOG_ERROR(Service_SM, "Invalid service name! service={}", name);
        return Service::SM::ResultInvalidServiceName;
    }
    return ResultSuccess;
}

Result ServiceManager::RegisterService(Kernel::KServerPort** out_server_port, std::string name, u32 max_sessions, SessionRequestHandlerFactory handler) {
    R_TRY(ValidateServiceName(name));

    std::scoped_lock lk{lock};
    if (registered_services.find(name) != registered_services.end()) {
        LOG_ERROR(Service_SM, "Service is already registered! service={}", name);
        return Service::SM::ResultAlreadyRegistered;
    }

    auto* port = Kernel::KPort::Create(kernel);
    port->Initialize(kernel, max_sessions, false, 0);

    // Register the port.
    Kernel::KPort::Register(kernel, port);

    service_ports.emplace(name, std::addressof(port->GetClientPort()));
    registered_services.emplace(name, handler);
    service_registered_cv.notify_all();
    if (deferral_event) {
        deferral_event->Signal(kernel);
    }

    // Set our output.
    *out_server_port = std::addressof(port->GetServerPort());

    // We succeeded.
    R_SUCCEED();
}

Result ServiceManager::UnregisterService(const std::string& name) {
    R_TRY(ValidateServiceName(name));

    std::scoped_lock lk{lock};
    const auto iter = registered_services.find(name);
    if (iter == registered_services.end()) {
        LOG_ERROR(Service_SM, "Server is not registered! service={}", name);
        return Service::SM::ResultNotRegistered;
    }

    registered_services.erase(iter);
    service_ports.erase(name);

    return ResultSuccess;
}

Result ServiceManager::GetServicePort(Kernel::KClientPort** out_client_port,
                                      const std::string& name) {
    R_TRY(ValidateServiceName(name));

    std::scoped_lock lk{lock};
    auto it = service_ports.find(name);
    if (it == service_ports.end()) {
        LOG_WARNING(Service_SM, "Server is not registered! service={}", name);
        return Service::SM::ResultNotRegistered;
    }

    *out_client_port = it->second;
    return ResultSuccess;
}

/**
 * SM::Initialize service function
 *  Inputs:
 *      0: 0x00000000
 *  Outputs:
 *      0: Result
 */
void SM::Initialize(HLERequestContext& ctx) {
    LOG_DEBUG(Service_SM, "called");

    ctx.GetManager()->SetIsInitializedForSm();

    IPC::ResponseBuilder rb{ctx, 2};
    rb.Push(ResultSuccess);
}

void SM::GetServiceCmif(HLERequestContext& ctx) {
    Kernel::KClientSession* client_session{};
    auto result = GetServiceImpl(&client_session, ctx);
    if (ctx.GetIsDeferred()) {
        // Don't overwrite the command buffer.
        return;
    }

    if (result == ResultSuccess) {
        IPC::ResponseBuilder rb{ctx, 2, 0, 1, IPC::ResponseBuilder::Flags::AlwaysMoveHandles};
        rb.Push(result);
        rb.PushMoveObjects(ctx, client_session);
    } else {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(result);
    }
}

void SM::GetServiceTipc(HLERequestContext& ctx) {
    Kernel::KClientSession* client_session{};
    auto result = GetServiceImpl(&client_session, ctx);
    if (ctx.GetIsDeferred()) {
        // Don't overwrite the command buffer.
        return;
    }

    IPC::ResponseBuilder rb{ctx, 2, 0, 1, IPC::ResponseBuilder::Flags::AlwaysMoveHandles};
    rb.Push(result);
    rb.PushMoveObjects(ctx, result == ResultSuccess ? client_session : nullptr);
}

static std::string PopServiceName(IPC::RequestParser& rp) {
    auto name_buf = rp.PopRaw<std::array<char, 8>>();
    std::string result;
    for (const auto& c : name_buf) {
        if (c >= ' ' && c <= '~') {
            result.push_back(c);
        }
    }
    return result;
}

namespace {

bool IsAllowlistedSwitch2StubService(std::string_view name) {
    return name.starts_with("stpl:") || name.starts_with("aud:") || name.starts_with("auddmg:") ||
           name.starts_with("chat:") || name.starts_with("cam:") || name.starts_with("mic:") ||
           name == "spsm" || name == "ts" || name == "fan" || name == "gsv" || name == "vi2" ||
           name.starts_with("av:");
}

// A session served by a typed Switch 2 stub interface named after the missing service (see
// nx2_stub_interface.h), set up like a session handed out by a service.
Kernel::KClientSession* CreateStubSession(Core::System& system, HLERequestContext& ctx,
                                          const std::string& name) {
    auto& kernel = system.Kernel();
    ASSERT(Kernel::GetCurrentProcess(kernel).GetResourceLimit()->Reserve(
        kernel, Kernel::LimitableResource::SessionCountMax, 1));

    auto* session = Kernel::KSession::Create(kernel);
    session->Initialize(kernel, nullptr, 0);
    Kernel::KSession::Register(kernel, session);

    auto manager =
        std::make_shared<SessionRequestManager>(kernel, ctx.GetManager()->GetServerManager());
    const char* stub_name = INx2StubInterface::InternName(fmt::format("{}{}", Nx2StubPrefix, name));
    if (name.starts_with("stpl:")) {
        manager->SetSessionHandler(std::make_shared<INx2StreamPlayService>(system));
    } else if (name.starts_with("cam:")) {
        manager->SetSessionHandler(std::make_shared<INx2CameraService>(system, stub_name));
    } else if (name.starts_with("aud:") || name.starts_with("auddmg:")) {
        manager->SetSessionHandler(std::make_shared<INx2AudioStubService>(system, stub_name));
    } else if (name.starts_with("chat:")) {
        manager->SetSessionHandler(std::make_shared<INx2ChatStubService>(system, stub_name));
    } else {
        manager->SetSessionHandler(std::make_shared<INx2StubInterface>(system, stub_name));
    }
    ctx.GetManager()->GetServerManager().RegisterSession(&session->GetServerSession(), manager);
    return &session->GetClientSession();
}

} // namespace

Result SM::GetServiceImpl(Kernel::KClientSession** out_client_session, HLERequestContext& ctx) {
    if (!ctx.GetManager()->GetIsInitializedForSm()) {
        return Service::SM::ResultInvalidClient;
    }

    IPC::RequestParser rp{ctx};
    std::string name(PopServiceName(rp));

    const auto* const requester = ctx.GetThread().GetOwnerProcess();
    if ((name == "bsd:s" || name == "bsd:a") && requester != nullptr &&
        requester->IsApplication()) {
        LOG_INFO(Service_SM, "Refusing {} to the application, as its access control does", name);
        return ResultNotAllowed;
    }

    // Find the named port.
    Kernel::KClientPort* client_port{};
    auto port_result = service_manager.GetServicePort(&client_port, name);
    if (port_result == Service::SM::ResultInvalidServiceName) {
        LOG_ERROR(Service_SM, "Invalid service name '{}'", name);
        return Service::SM::ResultInvalidServiceName;
    }

    if (port_result != ResultSuccess) {
        const auto* const caller = ctx.GetThread().GetOwnerProcess();
        const u64 caller_pid = caller != nullptr ? caller->GetProcessId() : 0;
        const u64 caller_title_id = caller != nullptr ? caller->GetProgramId() : 0;
        const u64 caller_lr = ctx.GetThread().GetContext().lr;
        const bool auto_stub_enabled = Settings::values.use_auto_stub.GetValue();
        if (caller != nullptr && caller->IsSwitch2()) {
            if (IsAllowlistedSwitch2StubService(name) || auto_stub_enabled) {
                LOG_WARNING(
                    Service_SM,
                    "(STUBBED) Switch 2 service '{}' missing (pid={}, title={:016X}, lr={:#x}), returning typed stub",
                    name, caller_pid, caller_title_id, caller_lr);
                *out_client_session = CreateStubSession(system, ctx, name);
                return ResultSuccess;
            }
            LOG_WARNING(
                Service_SM,
                "Unknown Switch 2 service '{}' missing (pid={}, title={:016X}, lr={:#x}); returning ResultInvalidServiceName",
                name, caller_pid, caller_title_id, caller_lr);
            return Service::SM::ResultInvalidServiceName;
        }
        if (auto_stub_enabled) {
            LOG_WARNING(
                Service_SM,
                "(STUBBED) service '{}' does not exist (pid={}, title={:016X}, lr={:#x}), returning stub",
                name, caller_pid, caller_title_id, caller_lr);
            *out_client_session = CreateStubSession(system, ctx, name);
            return ResultSuccess;
        }
        LOG_INFO(Service_SM,
                 "Waiting for service '{}' (pid={}, title={:016X}, lr={:#x})",
                 name, caller_pid, caller_title_id, caller_lr);
        ctx.SetIsDeferred();
        return Service::SM::ResultNotRegistered;
    }

    // Create a new session.
    Kernel::KClientSession* session{};
    if (const auto result = client_port->CreateSession(kernel, &session); result.IsError()) {
        LOG_ERROR(Service_SM, "called service={} -> error {:#08x}", name, result.raw);
        return result;
    }

    *out_client_session = session;
    return ResultSuccess;
}

void SM::RegisterServiceCmif(HLERequestContext& ctx) {
    IPC::RequestParser rp{ctx};
    std::string name(PopServiceName(rp));

    const auto is_light = static_cast<bool>(rp.PopRaw<u32>());
    const auto max_session_count = rp.PopRaw<u32>();

    this->RegisterServiceImpl(ctx, name, max_session_count, is_light);
}

void SM::RegisterServiceTipc(HLERequestContext& ctx) {
    IPC::RequestParser rp{ctx};
    std::string name(PopServiceName(rp));

    const auto max_session_count = rp.PopRaw<u32>();
    const auto is_light = static_cast<bool>(rp.PopRaw<u32>());

    this->RegisterServiceImpl(ctx, name, max_session_count, is_light);
}

void SM::RegisterServiceImpl(HLERequestContext& ctx, std::string name, u32 max_session_count,
                             bool is_light) {
    LOG_DEBUG(Service_SM, "called with name={}, max_session_count={}, is_light={}", name,
              max_session_count, is_light);

    Kernel::KServerPort* server_port{};
    if (const auto result = service_manager.RegisterService(std::addressof(server_port), name, max_session_count, nullptr);
        result.IsError()) {
        LOG_ERROR(Service_SM, "failed to register service with error_code={:08X}", result.raw);
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(result);
        return;
    }

    IPC::ResponseBuilder rb{ctx, 2, 0, 1, IPC::ResponseBuilder::Flags::AlwaysMoveHandles};
    rb.Push(ResultSuccess);
    rb.PushMoveObjects(ctx, server_port);
}

void SM::UnregisterService(HLERequestContext& ctx) {
    IPC::RequestParser rp{ctx};
    std::string name(PopServiceName(rp));

    LOG_DEBUG(Service_SM, "called with name={}", name);

    IPC::ResponseBuilder rb{ctx, 2};
    rb.Push(service_manager.UnregisterService(name));
}

void SM::AtmosphereHasService(HLERequestContext& ctx) {
    IPC::RequestParser rp{ctx};
    std::string name(PopServiceName(rp));
    LOG_WARNING(Service_SM, "(stubbed) called with name={}", name);
    IPC::ResponseBuilder rb{ctx, 3};
    Kernel::KClientPort* out_client_port = nullptr;
    rb.Push(ResultSuccess);
    rb.Push<bool>(service_manager.GetServicePort(&out_client_port, name) == ResultSuccess);
}

SM::SM(ServiceManager& service_manager_, Core::System& system_)
    : ServiceFramework{system_, "sm:", 64}
    , service_manager{service_manager_}
    , kernel{system_.Kernel()}
{
    RegisterHandlers({
        {0, &SM::Initialize, "Initialize"},
        {1, &SM::GetServiceCmif, "GetService"},
        {2, &SM::RegisterServiceCmif, "RegisterService"},
        {3, &SM::UnregisterService, "UnregisterService"},
        {4, nullptr, "DetachClient"},
        // TODO: are these non-TIPC as well?
        {65000, nullptr, "AtmosphereInstallMitm"},
        {65001, nullptr, "AtmosphereUninstallMitm"},
        {65002, nullptr, "Deprecated_AtmosphereAssociatePidTidForMitm"},
        {65003, nullptr, "AtmosphereAcknowledgeMitmSession"},
        {65004, nullptr, "AtmosphereHasMitm"},
        {65005, nullptr, "AtmosphereWaitMitm"},
        {65006, nullptr, "AtmosphereDeclareFutureMitm"},
        {65100, &SM::AtmosphereHasService, "AtmosphereHasService"},
        {65101, nullptr, "AtmosphereWaitService"},
    });
    RegisterHandlersTipc({
        {0, &SM::Initialize, "Initialize"},
        {1, &SM::GetServiceTipc, "GetService"},
        {2, &SM::RegisterServiceTipc, "RegisterService"},
        {3, &SM::UnregisterService, "UnregisterService"},
        {4, nullptr, "DetachClient"},
        {65000, nullptr, "AtmosphereInstallMitm"},
        {65001, nullptr, "AtmosphereUninstallMitm"},
        {65002, nullptr, "Deprecated_AtmosphereAssociatePidTidForMitm"},
        {65003, nullptr, "AtmosphereAcknowledgeMitmSession"},
        {65004, nullptr, "AtmosphereHasMitm"},
        {65005, nullptr, "AtmosphereWaitMitm"},
        {65006, nullptr, "AtmosphereDeclareFutureMitm"},
        {65100, &SM::AtmosphereHasService, "AtmosphereHasService"},
        {65101, nullptr, "AtmosphereWaitService"},
    });
}

SM::~SM() = default;

void LoopProcess(Core::System& system) {
    auto& service_manager = system.ServiceManager();
    auto server_manager = std::make_unique<ServerManager>(system);

    Kernel::KEvent* deferral_event{};
    server_manager->ManageDeferral(&deferral_event);
    service_manager.SetDeferralEvent(deferral_event);

    auto sm_service = std::make_shared<SM>(system.ServiceManager(), system);
    server_manager->ManageNamedPort("sm:", [sm_service] { return sm_service; });

    ServerManager::RunServer(std::move(server_manager));
}

} // namespace Service::SM
