// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <vector>

#include "common/logging.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/core_timing.h"
#include "core/hle/kernel/k_event.h"
#include "core/hle/service/ipc_helpers.h"
#include "core/hle/service/kernel_helpers.h"
#include "core/hle/service/server_manager.h"
#include "core/hle/service/service.h"
#include "core/hle/service/usb/usb.h"
#include "core/memory.h"

namespace Service::USB {

namespace {

struct UsbHsInterfaceFilter {
    u16 flags;
    u16 id_vendor;
    u16 id_product;
    u16 bcd_device_min;
    u16 bcd_device_max;
    u8 b_device_class;
    u8 b_device_sub_class;
    u8 b_device_protocol;
    u8 b_interface_class;
    u8 b_interface_sub_class;
    u8 b_interface_protocol;
};
static_assert(sizeof(UsbHsInterfaceFilter) == 0x10, "UsbHsInterfaceFilter size mismatch");

struct UsbHsInterfaceInfo {
    std::array<u8, 0x168> raw{};
};
static_assert(sizeof(UsbHsInterfaceInfo) == 0x168, "UsbHsInterfaceInfo size mismatch");

struct UsbHsInterface {
    std::array<u8, 0x40> pathstr{};
    u32 bus_id{1};
    u32 device_id{1};
    UsbHsInterfaceInfo info{};
};
static_assert(sizeof(UsbHsInterface) == 0x1B0, "UsbHsInterface size mismatch");

struct UsbHsXferReport {
    u32 xfer_id{};
    u32 result{};
    u32 requested_size{};
    u32 transferred_size{};
    u64 id{};
};
static_assert(sizeof(UsbHsXferReport) == 0x18, "UsbHsXferReport size mismatch");

struct VirtualUsbInterfaceDesc {
    s32 id;
    u32 device_id;
    u16 vendor_id;
    u16 product_id;
    u8 dev_class;
    u8 dev_subclass;
    u8 dev_protocol;
    u8 if_class;
    u8 if_subclass;
    u8 if_protocol;
    u8 ep_in_addr;
    u8 ep_out_addr;
    const char* path;
};

constexpr std::array<VirtualUsbInterfaceDesc, 3> Switch2VirtualDevices{{
    // Switch 2 USB-C UVC VideoControl
    {1, 0x2001, 0x057E, 0x2068, 0xEF, 0x02, 0x01, 0x0E, 0x01, 0x00, 0x81, 0x00, "/dev/uvc0_vc"},
    // Switch 2 USB-C UVC VideoStreaming
    {2, 0x2001, 0x057E, 0x2068, 0xEF, 0x02, 0x01, 0x0E, 0x02, 0x00, 0x82, 0x00, "/dev/uvc0_vs"},
    // Switch 2 USB-C Audio Mic/Speaker
    {3, 0x2002, 0x057E, 0x2069, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00, 0x83, 0x04, "/dev/usbaudio0"},
}};

UsbHsInterfaceInfo BuildInterfaceInfo(const VirtualUsbInterfaceDesc& d) {
    UsbHsInterfaceInfo info{};
    auto* p = info.raw.data();
    std::memcpy(p + 0x00, &d.id, sizeof(d.id));
    std::memcpy(p + 0x04, &d.device_id, sizeof(d.device_id));
    // USB device descriptor at +0x08 (18 bytes)
    p[0x08] = 18;
    p[0x09] = 1;
    p[0x0A] = 0x00;
    p[0x0B] = 0x02; // USB 2.0
    p[0x0C] = d.dev_class;
    p[0x0D] = d.dev_subclass;
    p[0x0E] = d.dev_protocol;
    p[0x0F] = 64;
    std::memcpy(p + 0x10, &d.vendor_id, sizeof(d.vendor_id));
    std::memcpy(p + 0x12, &d.product_id, sizeof(d.product_id));
    p[0x14] = 0x00;
    p[0x15] = 0x01;
    p[0x16] = 1;
    p[0x17] = 2;
    p[0x18] = 3;
    p[0x19] = 1;
    // USB config descriptor at +0x1A (9 bytes)
    p[0x1A] = 9;
    p[0x1B] = 2;
    p[0x1C] = 64;
    p[0x1D] = 0;
    p[0x1E] = 2;
    p[0x1F] = 1;
    p[0x22] = 0x80;
    p[0x23] = 250;
    // USB interface descriptor at +0x24 (9 bytes)
    p[0x24] = 9;
    p[0x25] = 4;
    p[0x26] = static_cast<u8>(d.id > 0 ? d.id - 1 : 0);
    p[0x27] = 0;
    p[0x28] = (d.ep_in_addr != 0 ? 1 : 0) + (d.ep_out_addr != 0 ? 1 : 0);
    p[0x29] = d.if_class;
    p[0x2A] = d.if_subclass;
    p[0x2B] = d.if_protocol;
    p[0x2C] = 0;
    // Endpoint descriptors (input at +0x2E, output at +0x97)
    if (d.ep_in_addr != 0) {
        p[0x2E] = 7;
        p[0x2F] = 5;
        p[0x30] = d.ep_in_addr;
        p[0x31] = d.if_class == 0x0E ? 0x05 : 0x02; // Isoch for UVC, Bulk otherwise
        p[0x32] = 0x00;
        p[0x33] = 0x04; // 1024 bytes max packet
        p[0x34] = 1;
    }
    if (d.ep_out_addr != 0) {
        p[0x97] = 7;
        p[0x98] = 5;
        p[0x99] = d.ep_out_addr;
        p[0x9A] = 0x02;
        p[0x9B] = 0x00;
        p[0x9C] = 0x02; // 512 bytes max packet
        p[0x9D] = 1;
    }
    return info;
}

bool MatchesFilter(const VirtualUsbInterfaceDesc& d, const UsbHsInterfaceFilter& f) {
    if (f.flags == 0) {
        return true;
    }
    if ((f.flags & 0x0001) && d.vendor_id != f.id_vendor) return false;
    if ((f.flags & 0x0002) && d.product_id != f.id_product) return false;
    if ((f.flags & 0x0010) && d.dev_class != f.b_device_class) return false;
    if ((f.flags & 0x0020) && d.dev_subclass != f.b_device_sub_class) return false;
    if ((f.flags & 0x0040) && d.dev_protocol != f.b_device_protocol) return false;
    if ((f.flags & 0x0080) && d.if_class != f.b_interface_class) return false;
    if ((f.flags & 0x0100) && d.if_subclass != f.b_interface_sub_class) return false;
    if ((f.flags & 0x0200) && d.if_protocol != f.b_interface_protocol) return false;
    return true;
}

} // namespace

class IDsInterface final : public ServiceFramework<IDsInterface> {
public:
    explicit IDsInterface(Core::System& system_)
        : ServiceFramework{system_, "IDsInterface"}, service_context{system_, "IDsInterface"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, &IDsInterface::AddEndpoint, "AddEndpoint"},
            {1, &IDsInterface::GetSetupEvent, "GetSetupEvent"},
            {2, &IDsInterface::GetSetupPacket, "GetSetupPacket"},
            {3, &IDsInterface::Enable, "Enable"},
            {4, &IDsInterface::Disable, "Disable"},
            {5, &IDsInterface::CtrlIn, "CtrlIn"},
            {6, &IDsInterface::CtrlOut, "CtrlOut"},
            {7, &IDsInterface::GetCtrlInCompletionEvent, "GetCtrlInCompletionEvent"},
            {8, &IDsInterface::GetCtrlInUrbReport, "GetCtrlInUrbReport"},
            {9, &IDsInterface::GetCtrlOutCompletionEvent, "GetCtrlOutCompletionEvent"},
            {10, &IDsInterface::GetCtrlOutUrbReport, "GetCtrlOutUrbReport"},
            {11, &IDsInterface::CtrlStall, "CtrlStall"},
            {12, &IDsInterface::AppendConfigurationData, "AppendConfigurationData"},
        };
        // clang-format on

        RegisterHandlers(functions);
        setup_event = service_context.CreateEvent("IDsInterface:Setup");
        ctrl_in_event = service_context.CreateEvent("IDsInterface:CtrlIn");
        ctrl_out_event = service_context.CreateEvent("IDsInterface:CtrlOut");
    }

    ~IDsInterface() override {
        service_context.CloseEvent(setup_event);
        service_context.CloseEvent(ctrl_in_event);
        service_context.CloseEvent(ctrl_out_event);
    }

private:
    void AddEndpoint(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2, 0, 0};
        rb.Push(ResultSuccess);
    }

    void GetSetupEvent(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, setup_event->GetReadableEvent());
    }

    void GetSetupPacket(HLERequestContext& ctx) {
        std::array<u8, 8> setup{};
        ctx.WriteBuffer(setup);
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void Enable(HLERequestContext& ctx) {
        enabled = true;
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void Disable(HLERequestContext& ctx) {
        enabled = false;
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void CtrlIn(HLERequestContext& ctx) {
        ctrl_in_event->Signal(system.Kernel());
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(++next_urb_id);
    }

    void CtrlOut(HLERequestContext& ctx) {
        ctrl_out_event->Signal(system.Kernel());
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(++next_urb_id);
    }

    void GetCtrlInCompletionEvent(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, ctrl_in_event->GetReadableEvent());
    }

    void GetCtrlInUrbReport(HLERequestContext& ctx) {
        std::array<u8, 0x10> report{};
        ctx.WriteBuffer(report);
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(0);
    }

    void GetCtrlOutCompletionEvent(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, ctrl_out_event->GetReadableEvent());
    }

    void GetCtrlOutUrbReport(HLERequestContext& ctx) {
        std::array<u8, 0x10> report{};
        ctx.WriteBuffer(report);
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(0);
    }

    void CtrlStall(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void AppendConfigurationData(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    KernelHelpers::ServiceContext service_context;
    Kernel::KEvent* setup_event{};
    Kernel::KEvent* ctrl_in_event{};
    Kernel::KEvent* ctrl_out_event{};
    u32 next_urb_id{0};
    bool enabled{false};
};

class IDsRootSession final : public ServiceFramework<IDsRootSession> {
public:
    explicit IDsRootSession(Core::System& system_) : ServiceFramework{system_, "usb:ds"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, &IDsRootSession::OpenDsService, "OpenDsService"},
        };
        // clang-format on

        RegisterHandlers(functions);
    }

private:
    void OpenDsService(HLERequestContext& ctx) {
        LOG_DEBUG(Service_USB, "usb:ds OpenDsService called");
        IPC::ResponseBuilder rb{ctx, 2, 0, 1};
        rb.Push(ResultSuccess);
        rb.PushIpcInterface<IDsInterface>(ctx, system);
    }
};

class IClientEpSession final : public ServiceFramework<IClientEpSession> {
public:
    explicit IClientEpSession(Core::System& system_, u8 ep_addr_, u16 max_packet_size_)
        : ServiceFramework{system_, "IClientEpSession"}, service_context{system_, "IClientEpSession"},
          ep_addr{ep_addr_}, max_packet_size{max_packet_size_} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, &IClientEpSession::ReOpen, "ReOpen"},
            {1, &IClientEpSession::Close, "Close"},
            {2, &IClientEpSession::GetCompletionEvent, "GetCompletionEvent"},
            {3, &IClientEpSession::PopulateRing, "PopulateRing"},
            {4, &IClientEpSession::PostBufferAsync, "PostBufferAsync"},
            {5, &IClientEpSession::GetXferReport, "GetXferReport"},
            {6, &IClientEpSession::PostBufferMultiAsync, "PostBufferMultiAsync"},
            {7, &IClientEpSession::CreateSmmuSpace, "CreateSmmuSpace"},
            {8, &IClientEpSession::ShareReportRing, "ShareReportRing"},
        };
        // clang-format on

        RegisterHandlers(functions);
        completion_event = service_context.CreateEvent(fmt::format("IClientEpSession:{:#x}", ep_addr));
    }

    ~IClientEpSession() override {
        service_context.CloseEvent(completion_event);
    }

private:
    void ReOpen(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void Close(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetCompletionEvent(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, completion_event->GetReadableEvent());
    }

    void PopulateRing(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void PostBufferAsync(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u32 size = rp.Pop<u32>();
        const u64 buffer_addr = rp.Pop<u64>();
        const u64 unk = rp.Pop<u64>();

        const u32 xfer_id = ++next_xfer_id;
        // Fill IN endpoints (e.g. UVC VideoStreaming 0x82) with valid non-zero pattern if guest memory is accessible
        if ((ep_addr & 0x80) != 0 && buffer_addr != 0 && size > 0 &&
            system.ApplicationProcess() != nullptr) {
            const std::size_t write_sz = (std::min<std::size_t>)(size, 4096);
            std::vector<u8> payload(write_sz, 0x80);
            if (ep_addr == 0x82 && write_sz >= 12) {
                // Minimal UVC payload header (12 bytes): bHeaderLength=12, bmHeaderInfo=FID|EOH
                payload[0] = 12;
                payload[1] = static_cast<u8>(0x80 | (xfer_id & 1));
            }
            system.ApplicationMemory().WriteBlock(buffer_addr, payload.data(), payload.size());
        }

        {
            std::scoped_lock lk{report_mutex};
            reports.push_back(UsbHsXferReport{
                .xfer_id = xfer_id,
                .result = 0,
                .requested_size = size,
                .transferred_size = size,
                .id = unk,
            });
        }
        completion_event->Signal(system.Kernel());

        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(xfer_id);
    }

    void GetXferReport(HLERequestContext& ctx) {
        std::vector<UsbHsXferReport> out_reports;
        {
            std::scoped_lock lk{report_mutex};
            const std::size_t max_count = ctx.GetWriteBufferSize(0) / sizeof(UsbHsXferReport);
            while (!reports.empty() && out_reports.size() < max_count) {
                out_reports.push_back(reports.front());
                reports.pop_front();
            }
        }
        if (!out_reports.empty()) {
            ctx.WriteBuffer(out_reports.data(), out_reports.size() * sizeof(UsbHsXferReport));
        }
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(static_cast<u32>(out_reports.size()));
    }

    void PostBufferMultiAsync(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u32 size = rp.Pop<u32>();
        const u32 xfer_id = ++next_xfer_id;
        {
            std::scoped_lock lk{report_mutex};
            reports.push_back(UsbHsXferReport{
                .xfer_id = xfer_id,
                .result = 0,
                .requested_size = size,
                .transferred_size = size,
                .id = 0,
            });
        }
        completion_event->Signal(system.Kernel());
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(xfer_id);
    }

    void CreateSmmuSpace(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void ShareReportRing(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    KernelHelpers::ServiceContext service_context;
    Kernel::KEvent* completion_event{};
    u8 ep_addr{};
    u16 max_packet_size{};
    u32 next_xfer_id{0};
    std::mutex report_mutex{};
    std::deque<UsbHsXferReport> reports{};
};

class IClientIfSession final : public ServiceFramework<IClientIfSession> {
public:
    explicit IClientIfSession(Core::System& system_, VirtualUsbInterfaceDesc desc_)
        : ServiceFramework{system_, "IClientIfSession"}, service_context{system_, "IClientIfSession"},
          desc{desc_}, info{BuildInterfaceInfo(desc_)} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, &IClientIfSession::GetStateChangeEvent, "GetStateChangeEvent"},
            {1, &IClientIfSession::SetInterface, "SetInterface"},
            {2, &IClientIfSession::GetInterface, "GetInterface"},
            {3, &IClientIfSession::GetAlternateInterface, "GetAlternateInterface"},
            {4, &IClientIfSession::GetCurrentFrame, "GetCurrentFrame"},
            {5, &IClientIfSession::CtrlXferAsync, "CtrlXferAsync"},
            {6, &IClientIfSession::GetCtrlXferCompletionEvent, "GetCtrlXferCompletionEvent"},
            {7, &IClientIfSession::GetCtrlXferReport, "GetCtrlXferReport"},
            {8, &IClientIfSession::ResetDevice, "ResetDevice"},
            {9, &IClientIfSession::OpenUsbEp, "OpenUsbEp"},
        };
        // clang-format on

        RegisterHandlers(functions);
        state_event = service_context.CreateEvent("IClientIfSession:State");
        ctrl_event = service_context.CreateEvent("IClientIfSession:Ctrl");
    }

    ~IClientIfSession() override {
        service_context.CloseEvent(state_event);
        service_context.CloseEvent(ctrl_event);
    }

private:
    void GetStateChangeEvent(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, state_event->GetReadableEvent());
    }

    void SetInterface(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        alt_setting = rp.Pop<u8>();
        ctx.WriteBuffer(info);
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetInterface(HLERequestContext& ctx) {
        ctx.WriteBuffer(info);
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetAlternateInterface(HLERequestContext& ctx) {
        ctx.WriteBuffer(info);
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetCurrentFrame(HLERequestContext& ctx) {
        const u32 frame = static_cast<u32>(
            std::chrono::duration_cast<std::chrono::milliseconds>(system.CoreTiming().GetGlobalTimeNs())
                .count());
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(frame);
    }

    void CtrlXferAsync(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u8 bm_request_type = rp.Pop<u8>();
        const u8 b_request = rp.Pop<u8>();
        const u16 w_value = rp.Pop<u16>();
        const u16 w_index = rp.Pop<u16>();
        const u16 w_length = rp.Pop<u16>();
        const u64 buffer_addr = rp.Pop<u64>();
        (void)bm_request_type;
        (void)b_request;
        (void)w_value;
        (void)w_index;

        if ((bm_request_type & 0x80) != 0 && buffer_addr != 0 && w_length > 0 &&
            system.ApplicationProcess() != nullptr) {
            std::vector<u8> ctrl_data(w_length, 0);
            if (desc.if_class == 0x0E && w_length >= 26) {
                // UVC Video Probe/Commit minimal structure (bmHint=1, bFormatIndex=1, bFrameIndex=1, dwFrameInterval=333333)
                ctrl_data[0] = 0x01;
                ctrl_data[2] = 0x01;
                ctrl_data[3] = 0x01;
                const u32 interval = 333333;
                std::memcpy(ctrl_data.data() + 4, &interval, sizeof(interval));
                const u32 max_frame = 1280 * 720 * 2;
                std::memcpy(ctrl_data.data() + 18, &max_frame, sizeof(max_frame));
                const u32 max_payload = 1024;
                std::memcpy(ctrl_data.data() + 22, &max_payload, sizeof(max_payload));
            }
            system.ApplicationMemory().WriteBlock(buffer_addr, ctrl_data.data(), ctrl_data.size());
        }

        last_ctrl_report = UsbHsXferReport{
            .xfer_id = ++next_ctrl_id,
            .result = 0,
            .requested_size = w_length,
            .transferred_size = w_length,
            .id = 0,
        };
        ctrl_event->Signal(system.Kernel());

        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetCtrlXferCompletionEvent(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, ctrl_event->GetReadableEvent());
    }

    void GetCtrlXferReport(HLERequestContext& ctx) {
        ctx.WriteBuffer(&last_ctrl_report, sizeof(last_ctrl_report));
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void ResetDevice(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void OpenUsbEp(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u16 max_urb_count = rp.Pop<u16>();
        const u32 ep_type = rp.Pop<u32>();
        const u32 ep_number = rp.Pop<u32>();
        const u32 ep_direction = rp.Pop<u32>();
        const u32 max_pkt_req = rp.Pop<u32>();
        (void)max_urb_count;
        (void)ep_type;

        const u8 ep_addr = static_cast<u8>((ep_number & 0x0F) | (ep_direction != 0 ? 0x80 : 0x00));
        const u16 max_pkt = static_cast<u16>(max_pkt_req > 0 ? (std::min<u32>)(max_pkt_req, 1024) : 512);

        IPC::ResponseBuilder rb{ctx, 3, 0, 1};
        rb.Push(ResultSuccess);
        rb.Push<u16>(max_pkt);
        rb.PushIpcInterface<IClientEpSession>(ctx, system, ep_addr, max_pkt);
    }

    KernelHelpers::ServiceContext service_context;
    Kernel::KEvent* state_event{};
    Kernel::KEvent* ctrl_event{};
    VirtualUsbInterfaceDesc desc{};
    UsbHsInterfaceInfo info{};
    u8 alt_setting{0};
    u32 next_ctrl_id{0};
    UsbHsXferReport last_ctrl_report{};
};

class IClientRootSession final : public ServiceFramework<IClientRootSession> {
public:
    explicit IClientRootSession(Core::System& system_)
        : ServiceFramework{system_, "usb:hs"}, service_context{system_, "usb:hs"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, &IClientRootSession::BindClientProcess, "BindClientProcess"},
            {1, &IClientRootSession::QueryAllInterfaces, "QueryAllInterfaces"},
            {2, &IClientRootSession::QueryAvailableInterfaces, "QueryAvailableInterfaces"},
            {3, &IClientRootSession::QueryAcquiredInterfaces, "QueryAcquiredInterfaces"},
            {4, &IClientRootSession::CreateInterfaceAvailableEvent, "CreateInterfaceAvailableEvent"},
            {5, &IClientRootSession::DestroyInterfaceAvailableEvent, "DestroyInterfaceAvailableEvent"},
            {6, &IClientRootSession::GetInterfaceStateChangeEvent, "GetInterfaceStateChangeEvent"},
            {7, &IClientRootSession::AcquireUsbIf, "AcquireUsbIf"},
            {8, &IClientRootSession::SetTestMode, "SetTestMode"},
        };
        // clang-format on

        RegisterHandlers(functions);
        state_change_event = service_context.CreateEvent("usb:hs:StateChange");
    }

    ~IClientRootSession() override {
        service_context.CloseEvent(state_change_event);
        for (auto* ev : available_events) {
            if (ev != nullptr) {
                service_context.CloseEvent(ev);
            }
        }
    }

private:
    void BindClientProcess(HLERequestContext& ctx) {
        LOG_DEBUG(Service_USB, "usb:hs BindClientProcess called");
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void QueryInterfacesCommon(HLERequestContext& ctx, bool only_available, bool only_acquired) {
        UsbHsInterfaceFilter filter{};
        if (!only_acquired) {
            IPC::RequestParser rp{ctx};
            filter = rp.PopRaw<UsbHsInterfaceFilter>();
        }

        std::vector<UsbHsInterface> out_list;
        if (Settings::IsCurrentProgramSwitch2()) {
            const std::size_t max_entries = ctx.GetWriteBufferSize(0) / sizeof(UsbHsInterface);
            std::scoped_lock lk{mutex};
            for (const auto& d : Switch2VirtualDevices) {
                if (out_list.size() >= max_entries) {
                    break;
                }
                const bool is_acq =
                    std::find(acquired_ids.begin(), acquired_ids.end(), d.id) != acquired_ids.end();
                if (only_available && is_acq) continue;
                if (only_acquired && !is_acq) continue;
                if (!only_acquired && !MatchesFilter(d, filter)) continue;

                UsbHsInterface iface{};
                const std::size_t path_len = (std::min)(std::strlen(d.path), iface.pathstr.size() - 1);
                std::memcpy(iface.pathstr.data(), d.path, path_len);
                iface.bus_id = 1;
                iface.device_id = d.device_id;
                iface.info = BuildInterfaceInfo(d);
                out_list.push_back(iface);
            }
        }

        if (!out_list.empty()) {
            ctx.WriteBuffer(out_list.data(), out_list.size() * sizeof(UsbHsInterface));
        }

        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<s32>(static_cast<s32>(out_list.size()));
    }

    void QueryAllInterfaces(HLERequestContext& ctx) {
        QueryInterfacesCommon(ctx, false, false);
    }

    void QueryAvailableInterfaces(HLERequestContext& ctx) {
        QueryInterfacesCommon(ctx, true, false);
    }

    void QueryAcquiredInterfaces(HLERequestContext& ctx) {
        QueryInterfacesCommon(ctx, false, true);
    }

    void CreateInterfaceAvailableEvent(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const bool current_available = rp.Pop<u8>() != 0;
        const u8 event_index = rp.Pop<u8>();
        const auto filter = rp.PopRaw<UsbHsInterfaceFilter>();

        const std::size_t slot = event_index < available_events.size() ? event_index : 0;
        if (available_events[slot] == nullptr) {
            available_events[slot] = service_context.CreateEvent(fmt::format("usb:hs:Avail{}", slot));
        }

        if (Settings::IsCurrentProgramSwitch2() && current_available) {
            for (const auto& d : Switch2VirtualDevices) {
                if (MatchesFilter(d, filter)) {
                    available_events[slot]->Signal(system.Kernel());
                    break;
                }
            }
        }

        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, available_events[slot]->GetReadableEvent());
    }

    void DestroyInterfaceAvailableEvent(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u8 event_index = rp.Pop<u8>();
        if (event_index < available_events.size() && available_events[event_index] != nullptr) {
            service_context.CloseEvent(available_events[event_index]);
            available_events[event_index] = nullptr;
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetInterfaceStateChangeEvent(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, state_change_event->GetReadableEvent());
    }

    void AcquireUsbIf(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const s32 id = rp.Pop<s32>();

        VirtualUsbInterfaceDesc selected = Switch2VirtualDevices[0];
        for (const auto& d : Switch2VirtualDevices) {
            if (d.id == id) {
                selected = d;
                break;
            }
        }

        {
            std::scoped_lock lk{mutex};
            if (std::find(acquired_ids.begin(), acquired_ids.end(), id) == acquired_ids.end()) {
                acquired_ids.push_back(id);
            }
        }

        const auto info = BuildInterfaceInfo(selected);
        if (ctx.GetWriteBufferSize(0) >= sizeof(info)) {
            ctx.WriteBuffer(info);
        }

        IPC::ResponseBuilder rb{ctx, 2, 0, 1};
        rb.Push(ResultSuccess);
        rb.PushIpcInterface<IClientIfSession>(ctx, system, selected);
    }

    void SetTestMode(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    KernelHelpers::ServiceContext service_context;
    Kernel::KEvent* state_change_event{};
    std::array<Kernel::KEvent*, 8> available_events{};
    std::mutex mutex{};
    std::vector<s32> acquired_ids{};
};

class IPdSession final : public ServiceFramework<IPdSession> {
public:
    explicit IPdSession(Core::System& system_) : ServiceFramework{system_, "IPdSession"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, nullptr, "BindNoticeEvent"},
            {1, nullptr, "UnbindNoticeEvent"},
            {2, nullptr, "GetStatus"},
            {3, nullptr, "GetNotice"},
            {4, nullptr, "EnablePowerRequestNotice"},
            {5, nullptr, "DisablePowerRequestNotice"},
            {6, nullptr, "ReplyPowerRequest"},
        };
        // clang-format on

        RegisterHandlers(functions);
    }
};

class IPdManager final : public ServiceFramework<IPdManager> {
public:
    explicit IPdManager(Core::System& system_) : ServiceFramework{system_, "usb:pd"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, &IPdManager::OpenSession, "OpenSession"},
        };
        // clang-format on

        RegisterHandlers(functions);
    }

private:
    void OpenSession(HLERequestContext& ctx) {
        LOG_DEBUG(Service_USB, "called");

        IPC::ResponseBuilder rb{ctx, 2, 0, 1};
        rb.Push(ResultSuccess);
        rb.PushIpcInterface<IPdSession>(ctx, system);
    }
};

class IPdCradleSession final : public ServiceFramework<IPdCradleSession> {
public:
    explicit IPdCradleSession(Core::System& system_)
        : ServiceFramework{system_, "IPdCradleSession"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, nullptr, "SetCradleVdo"},
            {1, nullptr, "GetCradleVdo"},
            {2, nullptr, "ResetCradleUsbHub"},
            {3, nullptr, "GetHostPdcFirmwareType"},
            {4, nullptr, "GetHostPdcFirmwareRevision"},
            {5, nullptr, "GetHostPdcManufactureId"},
            {6, nullptr, "GetHostPdcDeviceId"},
            {7, nullptr, "EnableCradleRecovery"},
            {8, nullptr, "DisableCradleRecovery"},
        };
        // clang-format on

        RegisterHandlers(functions);
    }
};

class IPdCradleManager final : public ServiceFramework<IPdCradleManager> {
public:
    explicit IPdCradleManager(Core::System& system_) : ServiceFramework{system_, "usb:pd:c"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, &IPdCradleManager::OpenCradleSession, "OpenCradleSession"},
        };
        // clang-format on

        RegisterHandlers(functions);
    }

private:
    void OpenCradleSession(HLERequestContext& ctx) {
        LOG_DEBUG(Service_USB, "called");

        IPC::ResponseBuilder rb{ctx, 2, 0, 1};
        rb.Push(ResultSuccess);
        rb.PushIpcInterface<IPdCradleSession>(ctx, system);
    }
};

class IPmMainService final : public ServiceFramework<IPmMainService> {
public:
    explicit IPmMainService(Core::System& system_) : ServiceFramework{system_, "usb:pm"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, nullptr, "GetPowerEvent"},
            {1, nullptr, "GetPowerState"},
            {2, nullptr, "GetDataEvent"},
            {3, nullptr, "GetDataRole"},
            {4, nullptr, "SetDiagData"},
            {5, nullptr, "GetDiagData"},
        };
        // clang-format on

        RegisterHandlers(functions);
    }
};

void LoopProcess(Core::System& system) {
    auto server_manager = std::make_unique<ServerManager>(system);

    server_manager->RegisterNamedService("usb:ds", std::make_shared<IDsRootSession>(system));
    server_manager->RegisterNamedService("usb:hs", std::make_shared<IClientRootSession>(system));
    server_manager->RegisterNamedService("usb:pd", std::make_shared<IPdManager>(system));
    server_manager->RegisterNamedService("usb:pd:c", std::make_shared<IPdCradleManager>(system));
    server_manager->RegisterNamedService("usb:pm", std::make_shared<IPmMainService>(system));
    ServerManager::RunServer(std::move(server_manager));
}

} // namespace Service::USB
