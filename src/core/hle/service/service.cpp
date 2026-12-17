// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <chrono>
#include <limits>
#include <fmt/ranges.h>
#include <string_view>
#include <thread>
#include "common/assert.h"
#include "common/logging.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/hle/ipc.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/kernel/k_thread.h"
#include "core/hle/kernel/kernel.h"
#include "core/hle/service/ipc_helpers.h"
#include "core/hle/service/service.h"
#include "core/hle/service/sm/sm.h"
#include "core/hle/service/stub_telemetry.h"
#include "core/reporter.h"

namespace Service {

/// @brief Creates a function string for logging, complete with the name (or header code, depending
/// on what's passed in) the port name, and all the cmd_buf arguments.
[[maybe_unused]] static std::string MakeFunctionString(std::string_view name, std::string_view port_name, const u32* cmd_buf) {
    // Number of params == bits 0-5 + bits 6-11
    int num_params = (cmd_buf[0] & 0x3F) + ((cmd_buf[0] >> 6) & 0x3F);
    std::string function_string = fmt::format("fn '{}': port={}", name, port_name);
    for (int i = 1; i <= num_params; ++i)
        function_string += fmt::format(", cmd_buf[{}]={:#x}", i, cmd_buf[i]);
    return function_string;
}

ServiceFrameworkBase::ServiceFrameworkBase(Core::System& system_, const char* service_name_, u32 max_sessions_)
    : SessionRequestHandler(system_.Kernel(), service_name_)
    , system{system_}
    , service_name{service_name_}
    , max_sessions{max_sessions_}
{}

ServiceFrameworkBase::~ServiceFrameworkBase() {
    // Wait for other threads to release access before destroying
    const auto guard = ServiceFrameworkBase::LockService();
}

void ServiceFrameworkBase::ReportUnimplementedFunction(HLERequestContext& ctx,
                                                       const FunctionInfoBase* info) {
    auto cmd_buf = ctx.CommandBuffer();
    std::string function_name = (info == nullptr || info->name == nullptr) ? "<unknown>" : info->name;

    fmt::memory_buffer buf;
    fmt::format_to(std::back_inserter(buf), "function '{}({})': port='{}' cmd_buf={{[0]={:#x}", ctx.GetCommand(), function_name, service_name, cmd_buf[0]);
    for (int i = 1; i <= 8; ++i)
        fmt::format_to(std::back_inserter(buf), ", [{}]={:#x}", i, cmd_buf[i]);
    buf.push_back('}');

    if (ctx.GetThread().GetOwnerProcess()->UsesPAuthReturns()) {
        const auto& context = ctx.GetThread().GetContext();
        LOG_DEBUG(Service, "Unsupported IPC caller pc={:#x}, lr={:#x}, sp={:#x}, fp={:#x}",
                  context.pc, context.lr, context.sp, context.fp);
        u64 frame = context.fp;
        for (u32 depth = 0; depth < 8 && frame != 0; ++depth) {
            if (frame > (std::numeric_limits<u64>::max)() - 15 ||
                !ctx.GetMemory().IsValidVirtualAddress(frame) ||
                !ctx.GetMemory().IsValidVirtualAddress(frame + 15)) {
                break;
            }
            const u64 next = ctx.GetMemory().Read64(frame);
            LOG_DEBUG(Service, "Unsupported IPC frame {}: return={:#x}", depth,
                      ctx.GetMemory().Read64(frame + 8));
            if (next <= frame) {
                break;
            }
            frame = next;
        }
    }
    StubTelemetry::Get().RecordUnimplemented(service_name, static_cast<u32>(ctx.GetCommand()),
                                             function_name);
    system.GetReporter().SaveUnimplementedFunctionReport(ctx, ctx.GetCommand(), function_name, service_name);
    LOG_WARNING(Service, "Unimplemented function: {}", fmt::to_string(buf));
    IPC::ResponseBuilder rb{ctx, 2};
    rb.Push(ResultSuccess);
}

void ServiceFrameworkBase::InvokeRequest(HLERequestContext& ctx) {
    const u32 cmd_id = static_cast<u32>(ctx.GetCommand());
    auto it = handlers.find(cmd_id);
    if (it == handlers.end() || !it->second.handler) {
        return ReportUnimplementedFunction(ctx, it == handlers.end() ? nullptr : &it->second);
    }

    const std::string_view fn_name = it->second.name ? it->second.name : "<unknown>";
    LOG_TRACE(Service, "{}", MakeFunctionString(fn_name, GetServiceName(), ctx.CommandBuffer()));
    ScopedDispatchContext dispatch_ctx{GetServiceName(), cmd_id, fn_name};
    it->second.handler(ctx);
    u32 out_res = 0;
    const u32* cb = ctx.CommandBuffer();
    for (u32 i = 0; i < 16; ++i) {
        if (cb[i] == 0x4F434653u && i + 2 < 24) { // 'SFCO'
            out_res = cb[i + 2];
            break;
        }
    }
    StubTelemetry::Get().RecordRecentDispatch(GetServiceName(), cmd_id, fn_name, out_res);
}

void ServiceFrameworkBase::InvokeRequestTipc(HLERequestContext& ctx) {
    const u32 cmd_id = static_cast<u32>(ctx.GetCommand());
    auto it = handlers_tipc.find(cmd_id);
    if (it == handlers_tipc.end() || !it->second.handler) {
        return ReportUnimplementedFunction(ctx, it == handlers_tipc.end() ? nullptr : &it->second);
    }

    const std::string_view fn_name = it->second.name ? it->second.name : "<unknown>";
    LOG_TRACE(Service, "{}", MakeFunctionString(fn_name, GetServiceName(), ctx.CommandBuffer()));
    ScopedDispatchContext dispatch_ctx{GetServiceName(), cmd_id, fn_name};
    it->second.handler(ctx);
    const u32 out_res = ctx.CommandBuffer()[2];
    StubTelemetry::Get().RecordRecentDispatch(GetServiceName(), cmd_id, fn_name, out_res);
}

Result ServiceFrameworkBase::HandleSyncRequest(Kernel::KServerSession& session,
                                               HLERequestContext& ctx) {
    const auto guard = LockService();

    Result result = ResultSuccess;

    switch (ctx.GetCommandType()) {
    case IPC::CommandType::Close:
    case IPC::CommandType::TIPC_Close: {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
        result = IPC::ResultSessionClosed;
        break;
    }
    case IPC::CommandType::ControlWithContext:
    case IPC::CommandType::Control: {
        system.ServiceManager().InvokeControlRequest(ctx);
        break;
    }
    case IPC::CommandType::RequestWithContext:
    case IPC::CommandType::Request: {
        InvokeRequest(ctx);
        break;
    }
    default:
        if (ctx.IsTipc()) {
            InvokeRequestTipc(ctx);
            break;
        }

        LOG_ERROR(Service, "Unimplemented command_type={}", ctx.GetCommandType());
        break;
    }

    // If emulation was shutdown, we are closing service threads, do not write the response back to
    // memory that may be shutting down as well.
    if (system.IsPoweredOn()) {
        ctx.WriteToOutgoingCommandBuffer();
    }

    return result;
}

} // namespace Service
