// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>

#include <fmt/format.h>

#include "core/hle/kernel/k_event.h"
#include "core/hle/service/ipc_helpers.h"
#include "core/hle/service/kernel_helpers.h"
#include "core/hle/service/service.h"

namespace Service {

// Prefix of placeholder interfaces for Switch 2-only IPC. Typed Switch 2 stubs provide valid
// readable events and safe responses so guests do not crash on svcWaitSynchronization.
inline constexpr std::string_view Nx2StubPrefix = "nx2:";

class INx2StubInterface final : public ServiceFramework<INx2StubInterface> {
public:
    explicit INx2StubInterface(Core::System& system_, const char* name)
        : ServiceFramework{system_, name}, service_context{system_, name} {
        dummy_event = service_context.CreateEvent(fmt::format("{}:Event", name));
    }

    ~INx2StubInterface() override {
        service_context.CloseEvent(dummy_event);
    }

    Kernel::KReadableEvent& GetDummyReadableEvent() const {
        return dummy_event->GetReadableEvent();
    }

    // Names must outlive the interface, so they are interned here.
    static const char* InternName(std::string name) {
        static std::mutex mutex;
        static std::deque<std::string> names;
        std::scoped_lock lk{mutex};
        for (const auto& n : names) {
            if (n == name) {
                return n.c_str();
            }
        }
        return names.emplace_back(std::move(name)).c_str();
    }

private:
    KernelHelpers::ServiceContext service_context;
    Kernel::KEvent* dummy_event;
};

// Minimal typed stub for Switch 2 camera services (cam:u, cam:s, cam:a, cam:m, cam:sys).
class INx2CameraService final : public ServiceFramework<INx2CameraService> {
public:
    explicit INx2CameraService(Core::System& system_, const char* name = "nx2:cam")
        : ServiceFramework{system_, name}, service_context{system_, name} {
        static const FunctionInfo functions[] = {
            {0, &INx2CameraService::GetStatus, "GetStatus"},
            {1, &INx2CameraService::GetCameraCount, "GetCameraCount"},
            {2, &INx2CameraService::GetStatusEvent, "GetConnectionChangedEvent"},
            {3, &INx2CameraService::GetStatusEvent, "GetStatusEvent"},
            {10, &INx2CameraService::GetStatusEvent, "GetCaptureEvent"},
        };
        RegisterHandlers(functions);
        status_event = service_context.CreateEvent(fmt::format("{}:Event", name));
    }

    ~INx2CameraService() override {
        service_context.CloseEvent(status_event);
    }

private:
    void GetStatus(HLERequestContext& ctx) {
        LOG_DEBUG(Service, "(STUBBED) {}::GetStatus -> 0 (not connected)", GetServiceName());
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(0);
    }

    void GetCameraCount(HLERequestContext& ctx) {
        LOG_DEBUG(Service, "(STUBBED) {}::GetCameraCount -> 0", GetServiceName());
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(0);
    }

    void GetStatusEvent(HLERequestContext& ctx) {
        LOG_DEBUG(Service, "(STUBBED) {}::{} -> dummy readable event", GetServiceName(),
                  ctx.GetCommand());
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, status_event->GetReadableEvent());
    }

    KernelHelpers::ServiceContext service_context;
    Kernel::KEvent* status_event;
};

// Minimal typed stub for unregistered Switch 2 aud:* service variants.
class INx2AudioStubService final : public ServiceFramework<INx2AudioStubService> {
public:
    explicit INx2AudioStubService(Core::System& system_, const char* name = "nx2:aud")
        : ServiceFramework{system_, name}, service_context{system_, name} {
        static const FunctionInfo functions[] = {
            {0, &INx2AudioStubService::ListEndpoints, "ListEndpoints"},
            {1, &INx2AudioStubService::OpenSubSession, "OpenSubSession"},
            {2, &INx2AudioStubService::GetEvent, "GetEvent"},
            {3, &INx2AudioStubService::GetEvent, "GetBufferEvent"},
        };
        RegisterHandlers(functions);
        audio_event = service_context.CreateEvent(fmt::format("{}:Event", name));
    }

    ~INx2AudioStubService() override {
        service_context.CloseEvent(audio_event);
    }

private:
    void ListEndpoints(HLERequestContext& ctx) {
        LOG_DEBUG(Service, "(STUBBED) {}::ListEndpoints -> 0", GetServiceName());
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(0);
    }

    void OpenSubSession(HLERequestContext& ctx) {
        const char* sub_name =
            INx2StubInterface::InternName(fmt::format("{}::sub", GetServiceName()));
        LOG_DEBUG(Service, "(STUBBED) {}::OpenSubSession -> {}", GetServiceName(), sub_name);
        IPC::ResponseBuilder rb{ctx, 2, 0, 1};
        rb.Push(ResultSuccess);
        rb.PushIpcInterface<INx2StubInterface>(ctx, system, sub_name);
    }

    void GetEvent(HLERequestContext& ctx) {
        LOG_DEBUG(Service, "(STUBBED) {}::{} -> dummy readable event", GetServiceName(),
                  ctx.GetCommand());
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, audio_event->GetReadableEvent());
    }

    KernelHelpers::ServiceContext service_context;
    Kernel::KEvent* audio_event;
};

// Minimal typed session and service stub for unregistered Switch 2 chat:* variants.
class INx2ChatStubSession final : public ServiceFramework<INx2ChatStubSession> {
public:
    explicit INx2ChatStubSession(Core::System& system_)
        : ServiceFramework{system_, "nx2:chat::0"}, service_context{system_, "INx2ChatStubSession"} {
        static const FunctionInfo functions[] = {
            {1, &INx2ChatStubSession::GetEvent, "GetEvent"},
            {2, &INx2ChatStubSession::GetChangedEvent, "AttachToRoomStateChangedEvent"},
            {3, &INx2ChatStubSession::GetChangedEvent, "AttachToUserStateChangedEvent"},
            {4, &INx2ChatStubSession::GetChangedEvent, "AttachToSessionStateChangedEvent"},
        };
        RegisterHandlers(functions);
        event = service_context.CreateEvent("INx2ChatStubSession:Event");
        for (size_t i = 0; i < changed_events.size(); ++i) {
            changed_events[i] =
                service_context.CreateEvent(fmt::format("INx2ChatStubSession:Changed{}", i));
        }
    }

    ~INx2ChatStubSession() override {
        service_context.CloseEvent(event);
        for (auto* ev : changed_events) {
            service_context.CloseEvent(ev);
        }
    }

private:
    void GetEvent(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, event->GetReadableEvent());
    }

    void GetChangedEvent(HLERequestContext& ctx) {
        const size_t idx = static_cast<size_t>(ctx.GetCommand() - 2);
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, changed_events[idx]->GetReadableEvent());
    }

    KernelHelpers::ServiceContext service_context;
    Kernel::KEvent* event;
    std::array<Kernel::KEvent*, 3> changed_events{};
};

class INx2ChatStubService final : public ServiceFramework<INx2ChatStubService> {
public:
    explicit INx2ChatStubService(Core::System& system_, const char* name = "nx2:chat")
        : ServiceFramework{system_, name} {
        static const FunctionInfo functions[] = {
            {0, &INx2ChatStubService::OpenSession, "OpenSession"},
            {1, &INx2ChatStubService::OpenSession, "OpenSessionU32"},
            {2, &INx2ChatStubService::OpenStubObject, "OpenUserLayoutCustomizationShimScopedObject"},
            {3, &INx2ChatStubService::OpenStubObject, "OpenVirtualCameraShimScopedObject"},
            {4, &INx2ChatStubService::OpenStubObject, "OpenUserSelectiveTalkShimScopedObject"},
            {11, &INx2ChatStubService::GetRoomInfo, "GetRoomInfo"},
        };
        RegisterHandlers(functions);
    }

private:
    void OpenSession(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2, 0, 1};
        rb.Push(ResultSuccess);
        rb.PushIpcInterface<INx2ChatStubSession>(ctx, system);
    }

    void OpenStubObject(HLERequestContext& ctx) {
        const char* sub_name = INx2StubInterface::InternName(
            fmt::format("{}::{}", GetServiceName(), ctx.GetCommand()));
        IPC::ResponseBuilder rb{ctx, 2, 0, 1};
        rb.Push(ResultSuccess);
        rb.PushIpcInterface<INx2StubInterface>(ctx, system, sub_name);
    }

    void GetRoomInfo(HLERequestContext& ctx) {
        constexpr std::array<u8, 0xF0> room_info{};
        ctx.WriteBuffer(room_info);
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }
};

// Handler for an unknown Switch 2 command that returns an interface: hands back a stub named
// after the owning service and the command id.
inline void ReturnNx2StubInterface(Core::System& system, HLERequestContext& ctx,
                                   std::string_view owner) {
    const char* name =
        INx2StubInterface::InternName(fmt::format("{}{}::{}", Nx2StubPrefix, owner, ctx.GetCommand()));
    LOG_WARNING(Service, "(STUBBED) Switch 2 {}::{} -> stub interface {}", owner, ctx.GetCommand(),
                name);
    IPC::ResponseBuilder rb{ctx, 2, 0, 1};
    rb.Push(ResultSuccess);
    rb.PushIpcInterface<INx2StubInterface>(ctx, system, name);
}

} // namespace Service
