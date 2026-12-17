// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

#include <fmt/format.h>

#include "common/settings.h"
#include "core/core.h"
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

// Switch 2 camera services (cam:u, cam:s, cam:a, cam:m, cam:sys).
class INx2CameraService final : public ServiceFramework<INx2CameraService> {
public:
    explicit INx2CameraService(Core::System& system_, const char* name = "nx2:cam")
        : ServiceFramework{system_, name}, service_context{system_, name} {
        static const FunctionInfo functions[] = {
            {0, &INx2CameraService::GetStatus, "GetStatus"},
            {1, &INx2CameraService::GetCameraCount, "GetCameraCount"},
            {2, &INx2CameraService::GetConnectionChangedEvent, "GetConnectionChangedEvent"},
            {3, &INx2CameraService::GetStatusEvent, "GetStatusEvent"},
            {4, &INx2CameraService::GetCameraInfo, "GetCameraInfo"},
            {10, &INx2CameraService::GetCaptureEvent, "GetCaptureEvent"},
        };
        RegisterHandlers(functions);
        connection_event = service_context.CreateEvent(fmt::format("{}:ConnEvent", name));
        status_event = service_context.CreateEvent(fmt::format("{}:StatusEvent", name));
        capture_event = service_context.CreateEvent(fmt::format("{}:CaptureEvent", name));
        if (IsCameraConnected()) {
            connection_event->Signal(system.Kernel());
            status_event->Signal(system.Kernel());
        }
    }

    ~INx2CameraService() override {
        service_context.CloseEvent(connection_event);
        service_context.CloseEvent(status_event);
        service_context.CloseEvent(capture_event);
    }

private:
    static bool IsCameraConnected() {
        if (!Settings::IsCurrentProgramSwitch2()) {
            return false;
        }
        const char* forced = Settings::GetDebugOverride("EDEN_NX2_CAMERA_CONNECTED");
        return forced == nullptr || forced[0] != '0';
    }

    void GetStatus(HLERequestContext& ctx) {
        const u32 status = IsCameraConnected() ? 1U : 0U;
        LOG_DEBUG(Service, "{}::GetStatus -> {}", GetServiceName(), status);
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(status);
    }

    void GetCameraCount(HLERequestContext& ctx) {
        const u32 count = IsCameraConnected() ? 1U : 0U;
        LOG_DEBUG(Service, "{}::GetCameraCount -> {}", GetServiceName(), count);
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(count);
    }

    void GetConnectionChangedEvent(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, connection_event->GetReadableEvent());
    }

    void GetStatusEvent(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, status_event->GetReadableEvent());
    }

    void GetCameraInfo(HLERequestContext& ctx) {
        const bool connected = IsCameraConnected();
        std::array<u32, 8> info{};
        if (connected) {
            info[0] = 1;    // camera id
            info[1] = 1280; // width
            info[2] = 720;  // height
            info[3] = 30;   // fps
            info[4] = 3;    // NV12/UVC
        }
        if (ctx.GetWriteBufferSize(0) >= sizeof(info)) {
            ctx.WriteBuffer(info);
        }
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(connected ? 1U : 0U);
    }

    void GetCaptureEvent(HLERequestContext& ctx) {
        capture_event->Signal(system.Kernel());
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, capture_event->GetReadableEvent());
    }

    KernelHelpers::ServiceContext service_context;
    Kernel::KEvent* connection_event{};
    Kernel::KEvent* status_event{};
    Kernel::KEvent* capture_event{};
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

struct Nx2ChatRoomState {
    std::mutex mutex{};
    u64 room_id{1};
    u32 room_status{1};    // 1 = active local room
    u32 member_count{1};
    u32 audio_route{1};    // 1 = system mix + voice
    u32 layout_mode{0};
    bool mic_muted{false};
    bool camera_enabled{true};
    bool selective_talk{false};
};

class INx2ChatScopedShim final : public ServiceFramework<INx2ChatScopedShim> {
public:
    explicit INx2ChatScopedShim(Core::System& system_, const char* name,
                                std::shared_ptr<Nx2ChatRoomState> state_)
        : ServiceFramework{system_, name}, state{std::move(state_)} {
        static const FunctionInfo functions[] = {
            {0, &INx2ChatScopedShim::GetValue, "GetValue"},
            {1, &INx2ChatScopedShim::SetValue, "SetValue"},
            {2, &INx2ChatScopedShim::IsEnabled, "IsEnabled"},
            {3, &INx2ChatScopedShim::SetEnabled, "SetEnabled"},
        };
        RegisterHandlers(functions);
    }

private:
    void GetValue(HLERequestContext& ctx) {
        std::scoped_lock lk{state->mutex};
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(state->layout_mode);
    }

    void SetValue(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u32 val = rp.Pop<u32>();
        {
            std::scoped_lock lk{state->mutex};
            state->layout_mode = val;
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void IsEnabled(HLERequestContext& ctx) {
        std::scoped_lock lk{state->mutex};
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(state->camera_enabled ? 1U : 0U);
    }

    void SetEnabled(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const bool enabled = rp.Pop<u8>() != 0;
        {
            std::scoped_lock lk{state->mutex};
            state->camera_enabled = enabled;
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    std::shared_ptr<Nx2ChatRoomState> state;
};

// Session and service for Switch 2 GameChat (chat:*).
class INx2ChatStubSession final : public ServiceFramework<INx2ChatStubSession> {
public:
    explicit INx2ChatStubSession(Core::System& system_,
                                 std::shared_ptr<Nx2ChatRoomState> state_ =
                                     std::make_shared<Nx2ChatRoomState>())
        : ServiceFramework{system_, "nx2:chat::0"}, service_context{system_, "INx2ChatStubSession"},
          state{std::move(state_)} {
        static const FunctionInfo functions[] = {
            {1, &INx2ChatStubSession::GetEvent, "GetEvent"},
            {2, &INx2ChatStubSession::GetChangedEvent, "AttachToRoomStateChangedEvent"},
            {3, &INx2ChatStubSession::GetChangedEvent, "AttachToUserStateChangedEvent"},
            {4, &INx2ChatStubSession::GetChangedEvent, "AttachToSessionStateChangedEvent"},
            {10, &INx2ChatStubSession::GetRoomState, "GetRoomState"},
            {11, &INx2ChatStubSession::GetMemberCount, "GetMemberCount"},
            {12, &INx2ChatStubSession::GetAudioRouting, "GetAudioRouting"},
            {13, &INx2ChatStubSession::SetAudioRouting, "SetAudioRouting"},
        };
        RegisterHandlers(functions);
        event = service_context.CreateEvent("INx2ChatStubSession:Event");
        event->Signal(system.Kernel());
        for (size_t i = 0; i < changed_events.size(); ++i) {
            changed_events[i] =
                service_context.CreateEvent(fmt::format("INx2ChatStubSession:Changed{}", i));
            changed_events[i]->Signal(system.Kernel());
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

    void GetRoomState(HLERequestContext& ctx) {
        std::scoped_lock lk{state->mutex};
        IPC::ResponseBuilder rb{ctx, 4};
        rb.Push(ResultSuccess);
        rb.Push<u64>(state->room_id);
    }

    void GetMemberCount(HLERequestContext& ctx) {
        std::scoped_lock lk{state->mutex};
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(state->member_count);
    }

    void GetAudioRouting(HLERequestContext& ctx) {
        std::scoped_lock lk{state->mutex};
        IPC::ResponseBuilder rb{ctx, 4};
        rb.Push(ResultSuccess);
        rb.Push<u32>(state->audio_route);
        rb.Push<u32>(state->mic_muted ? 1U : 0U);
    }

    void SetAudioRouting(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u32 route = rp.Pop<u32>();
        const bool muted = rp.Pop<u8>() != 0;
        {
            std::scoped_lock lk{state->mutex};
            state->audio_route = route;
            state->mic_muted = muted;
        }
        changed_events[0]->Signal(system.Kernel());
        changed_events[2]->Signal(system.Kernel());
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    KernelHelpers::ServiceContext service_context;
    Kernel::KEvent* event{};
    std::array<Kernel::KEvent*, 3> changed_events{};
    std::shared_ptr<Nx2ChatRoomState> state;
};

class INx2ChatStubService final : public ServiceFramework<INx2ChatStubService> {
public:
    explicit INx2ChatStubService(Core::System& system_, const char* name = "nx2:chat")
        : ServiceFramework{system_, name}, room_state{std::make_shared<Nx2ChatRoomState>()} {
        static const FunctionInfo functions[] = {
            {0, &INx2ChatStubService::OpenSession, "OpenSession"},
            {1, &INx2ChatStubService::OpenSession, "OpenSessionU32"},
            {2, &INx2ChatStubService::OpenScopedShim, "OpenUserLayoutCustomizationShimScopedObject"},
            {3, &INx2ChatStubService::OpenScopedShim, "OpenVirtualCameraShimScopedObject"},
            {4, &INx2ChatStubService::OpenScopedShim, "OpenUserSelectiveTalkShimScopedObject"},
            {11, &INx2ChatStubService::GetRoomInfo, "GetRoomInfo"},
            {12, &INx2ChatStubService::GetMemberCount, "GetMemberCount"},
            {13, &INx2ChatStubService::SetAudioRouting, "SetAudioRouting"},
            {14, &INx2ChatStubService::GetAudioRouting, "GetAudioRouting"},
        };
        RegisterHandlers(functions);
    }

private:
    void OpenSession(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2, 0, 1};
        rb.Push(ResultSuccess);
        rb.PushIpcInterface<INx2ChatStubSession>(ctx, system, room_state);
    }

    void OpenScopedShim(HLERequestContext& ctx) {
        const char* sub_name = INx2StubInterface::InternName(
            fmt::format("{}::{}", GetServiceName(), ctx.GetCommand()));
        IPC::ResponseBuilder rb{ctx, 2, 0, 1};
        rb.Push(ResultSuccess);
        rb.PushIpcInterface<INx2ChatScopedShim>(ctx, system, sub_name, room_state);
    }

    void GetRoomInfo(HLERequestContext& ctx) {
        std::array<u8, 0xF0> room_info{};
        {
            std::scoped_lock lk{room_state->mutex};
            std::memcpy(room_info.data() + 0x00, &room_state->room_id, sizeof(u64));
            std::memcpy(room_info.data() + 0x08, &room_state->room_status, sizeof(u32));
            std::memcpy(room_info.data() + 0x0C, &room_state->member_count, sizeof(u32));
            std::memcpy(room_info.data() + 0x10, &room_state->audio_route, sizeof(u32));
            room_info[0x14] = room_state->mic_muted ? 1 : 0;
            room_info[0x15] = room_state->camera_enabled ? 1 : 0;
            std::memcpy(room_info.data() + 0x18, &room_state->layout_mode, sizeof(u32));
        }
        ctx.WriteBuffer(room_info);
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetMemberCount(HLERequestContext& ctx) {
        std::scoped_lock lk{room_state->mutex};
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(room_state->member_count);
    }

    void SetAudioRouting(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u32 route = rp.Pop<u32>();
        const bool muted = rp.Pop<u8>() != 0;
        {
            std::scoped_lock lk{room_state->mutex};
            room_state->audio_route = route;
            room_state->mic_muted = muted;
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetAudioRouting(HLERequestContext& ctx) {
        std::scoped_lock lk{room_state->mutex};
        IPC::ResponseBuilder rb{ctx, 4};
        rb.Push(ResultSuccess);
        rb.Push<u32>(room_state->audio_route);
        rb.Push<u32>(room_state->mic_muted ? 1U : 0U);
    }

    std::shared_ptr<Nx2ChatRoomState> room_state;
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
