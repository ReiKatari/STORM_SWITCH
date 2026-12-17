#include "common/settings.h"
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2021 yuzu Emulator Project
// SPDX-FileCopyrightText: 2021 Skyline Team and Contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <utility>

#include <fmt/ranges.h>
#include "core/core.h"
#include "core/hle/kernel/k_event.h"
#include "core/hle/service/ipc_helpers.h"
#include "core/hle/service/nvdrv/core/container.h"
#include "core/hle/service/nvdrv/devices/nvdevice.h"
#include "core/hle/service/nvdrv/devices/nvdisp_disp0.h"
#include "core/hle/service/nvdrv/devices/nvhost_as_gpu.h"
#include "core/hle/service/nvdrv/devices/nvhost_ctrl.h"
#include "core/hle/service/nvdrv/devices/nvhost_ctrl_gpu.h"
#include "core/hle/service/nvdrv/devices/nvhost_gpu.h"
#include "core/hle/service/nvdrv/devices/nvhost_tsg_gpu.h"
#include "core/hle/service/nvdrv/devices/nvhost_nvdec.h"
#include "core/hle/service/nvdrv/devices/nvhost_nvdec_common.h"
#include "common/scratch_buffer.h"
#include "common/string_util.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/kernel/k_readable_event.h"
#include "core/hle/service/nvdrv/devices/nvhost_nvjpg.h"
#include "core/hle/service/nvdrv/devices/nvhost_ofa.h"
#include "core/hle/service/nvdrv/devices/nvhost_vic.h"
#include "core/hle/service/nvdrv/devices/nvmap.h"
#include "core/hle/service/nvdrv/devices/nx2_stub_device.h"
#include "core/hle/service/nvdrv/nvdrv.h"
#include "core/hle/service/nvdrv/nvdrv_interface.h"
#include "core/hle/service/nvdrv/nvmemp.h"
#include "core/hle/service/nvnflinger/nvnflinger.h"
#include "core/hle/service/server_manager.h"
#include "frontend_common/firmware_manager.h"
#include "video_core/gpu.h"
#include "video_core/nx2.h"

namespace Service::Nvidia {

EventInterface::EventInterface(Module& module_) : module{module_}, guard{}, on_signal{} {}

EventInterface::~EventInterface() = default;

Kernel::KEvent* EventInterface::CreateEvent(std::string name) {
    Kernel::KEvent* new_event = module.service_context.CreateEvent(std::move(name));
    return new_event;
}

void EventInterface::FreeEvent(Kernel::KEvent* event) {
    module.service_context.CloseEvent(event);
}

class NVGEM_C final : public ServiceFramework<NVGEM_C> {
public:
    explicit NVGEM_C(Core::System& system_)
        : ServiceFramework{system_, "nvgem:c"}, service_context{system_, "nvgem:c"} {
        event = service_context.CreateEvent("NvGemC:Event");
        static const FunctionInfo functions[] = {
            {0, &NVGEM_C::Initialize, "Initialize"},
            {1, &NVGEM_C::GetEventHandle, "GetEventHandle"},
            {2, &NVGEM_C::ControlNotification, "ControlNotification"},
            {3, &NVGEM_C::SetNotificationPerm, "SetNotificationPerm"},
            {4, &NVGEM_C::SetCoreDumpPerm, "SetCoreDumpPerm"},
            {5, &NVGEM_C::GetAruid, "GetAruid"},
            {6, &NVGEM_C::Reset, "Reset"},
            {7, &NVGEM_C::GetAruid2, "GetAruid2"},
        };
        RegisterHandlers(functions);
    }

    ~NVGEM_C() override {
        service_context.CloseEvent(event);
    }

private:
    void Initialize(HLERequestContext& ctx) {
        LOG_DEBUG(Service_NVDRV, "(STUBBED) NVGEM_C::Initialize called");
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetEventHandle(HLERequestContext& ctx) {
        LOG_DEBUG(Service_NVDRV, "(STUBBED) NVGEM_C::GetEventHandle called");
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, event->GetReadableEvent());
    }

    void ControlNotification(HLERequestContext& ctx) {
        LOG_DEBUG(Service_NVDRV, "(STUBBED) NVGEM_C::ControlNotification called");
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void SetNotificationPerm(HLERequestContext& ctx) {
        LOG_DEBUG(Service_NVDRV, "(STUBBED) NVGEM_C::SetNotificationPerm called");
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void SetCoreDumpPerm(HLERequestContext& ctx) {
        LOG_DEBUG(Service_NVDRV, "(STUBBED) NVGEM_C::SetCoreDumpPerm called");
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetAruid(HLERequestContext& ctx) {
        LOG_DEBUG(Service_NVDRV, "(STUBBED) NVGEM_C::GetAruid called");
        IPC::ResponseBuilder rb{ctx, 4};
        rb.Push(ResultSuccess);
        rb.Push<u64>(system.GetApplicationProcessProgramID());
    }

    void Reset(HLERequestContext& ctx) {
        LOG_DEBUG(Service_NVDRV, "(STUBBED) NVGEM_C::Reset called");
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetAruid2(HLERequestContext& ctx) {
        LOG_DEBUG(Service_NVDRV, "(STUBBED) NVGEM_C::GetAruid2 called");
        IPC::ResponseBuilder rb{ctx, 4};
        rb.Push(ResultSuccess);
        rb.Push<u64>(system.GetApplicationProcessProgramID());
    }

    KernelHelpers::ServiceContext service_context;
    Kernel::KEvent* event{};
};

class NVGEM_CD final : public ServiceFramework<NVGEM_CD> {
public:
    explicit NVGEM_CD(Core::System& system_) : ServiceFramework{system_, "nvgem:cd"} {
        static const FunctionInfo functions[] = {
            {0, &NVGEM_CD::Initialize, "Initialize"},
            {1, &NVGEM_CD::GetAruid, "GetAruid"},
            {2, &NVGEM_CD::ReadNextBlock, "ReadNextBlock"},
            {3, &NVGEM_CD::GetNextBlockSize, "GetNextBlockSize"},
            {4, &NVGEM_CD::ReadNextBlock2, "ReadNextBlock2"},
        };
        RegisterHandlers(functions);
    }

private:
    void Initialize(HLERequestContext& ctx) {
        LOG_DEBUG(Service_NVDRV, "(STUBBED) NVGEM_CD::Initialize called");
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetAruid(HLERequestContext& ctx) {
        LOG_DEBUG(Service_NVDRV, "(STUBBED) NVGEM_CD::GetAruid called");
        IPC::ResponseBuilder rb{ctx, 4};
        rb.Push(ResultSuccess);
        rb.Push<u64>(system.GetApplicationProcessProgramID());
    }

    void ReadNextBlock(HLERequestContext& ctx) {
        LOG_DEBUG(Service_NVDRV, "(STUBBED) NVGEM_CD::ReadNextBlock called");
        if (const size_t size = ctx.GetWriteBufferSize(); size > 0) {
            std::vector<u8> zeroes(size, 0);
            ctx.WriteBuffer(zeroes);
        }
        IPC::ResponseBuilder rb{ctx, 4};
        rb.Push(ResultSuccess);
        rb.Push<u64>(0);
    }

    void GetNextBlockSize(HLERequestContext& ctx) {
        LOG_DEBUG(Service_NVDRV, "(STUBBED) NVGEM_CD::GetNextBlockSize called");
        IPC::ResponseBuilder rb{ctx, 4};
        rb.Push(ResultSuccess);
        rb.Push<u64>(0);
    }

    void ReadNextBlock2(HLERequestContext& ctx) {
        LOG_DEBUG(Service_NVDRV, "(STUBBED) NVGEM_CD::ReadNextBlock2 called");
        if (const size_t size = ctx.GetWriteBufferSize(); size > 0) {
            std::vector<u8> zeroes(size, 0);
            ctx.WriteBuffer(zeroes);
        }
        IPC::ResponseBuilder rb{ctx, 4};
        rb.Push(ResultSuccess);
        rb.Push<u64>(0);
    }
};

class NVDBG_D final : public ServiceFramework<NVDBG_D> {
public:
    explicit NVDBG_D(Core::System& system_, std::shared_ptr<Module> nvdrv_)
        : ServiceFramework{system_, "nvdbg:d"}, nvdrv{std::move(nvdrv_)} {
        static const FunctionInfo functions[] = {
            {0, &NVDBG_D::Open, "Open"},
            {1, &NVDBG_D::Ioctl1, "Ioctl"},
            {2, &NVDBG_D::Close, "Close"},
            {4, &NVDBG_D::QueryEvent, "QueryEvent"},
            {9, &NVDBG_D::DumpStatus, "DumpStatus"},
            {10, &NVDBG_D::InitializeDevtools, "InitializeDevtools"},
            {11, &NVDBG_D::Ioctl2, "Ioctl2"},
            {12, &NVDBG_D::Ioctl3, "Ioctl3"},
            {13, &NVDBG_D::SetConfiguration, "SetConfiguration"},
        };
        RegisterHandlers(functions);
    }

    ~NVDBG_D() override {
        if (is_initialized) {
            nvdrv->GetContainer().CloseSession(session_id);
        }
    }

private:
    void EnsureSession(HLERequestContext& ctx) {
        if (is_initialized) {
            return;
        }
        auto* process = ctx.GetThread().GetOwnerProcess();
        session_id = nvdrv->GetContainer().OpenSession(process);
        is_initialized = true;
    }

    void Open(HLERequestContext& ctx) {
        EnsureSession(ctx);
        const auto& buffer = ctx.ReadBuffer();
        const std::string device_name(Common::StringFromBuffer(buffer));
        const DeviceFD fd = nvdrv->Open(device_name, session_id);
        IPC::ResponseBuilder rb{ctx, 4};
        rb.Push(ResultSuccess);
        rb.Push<DeviceFD>(fd);
        rb.PushEnum(fd != INVALID_NVDRV_FD ? NvResult::Success : NvResult::FileOperationFailed);
    }

    void Ioctl1(HLERequestContext& ctx) {
        EnsureSession(ctx);
        IPC::RequestParser rp{ctx};
        const auto fd = rp.Pop<DeviceFD>();
        const auto command = rp.PopRaw<Ioctl>();
        output_buffer.resize_destructive(ctx.GetWriteBufferSize(0));
        const auto input_buffer = ctx.ReadBuffer(0);
        const auto nv_result = nvdrv->Ioctl1(fd, command, input_buffer, output_buffer);
        if (command.is_out != 0) {
            ctx.WriteBuffer(output_buffer);
        }
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.PushEnum(nv_result);
    }

    void Ioctl2(HLERequestContext& ctx) {
        EnsureSession(ctx);
        IPC::RequestParser rp{ctx};
        const auto fd = rp.Pop<DeviceFD>();
        const auto command = rp.PopRaw<Ioctl>();
        const auto input_buffer = ctx.ReadBuffer(0);
        const auto inline_input = ctx.ReadBuffer(1);
        output_buffer.resize_destructive(ctx.GetWriteBufferSize(0));
        const auto nv_result =
            nvdrv->Ioctl2(fd, command, input_buffer, inline_input, output_buffer);
        if (command.is_out != 0) {
            ctx.WriteBuffer(output_buffer);
        }
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.PushEnum(nv_result);
    }

    void Ioctl3(HLERequestContext& ctx) {
        EnsureSession(ctx);
        IPC::RequestParser rp{ctx};
        const auto fd = rp.Pop<DeviceFD>();
        const auto command = rp.PopRaw<Ioctl>();
        const auto input_buffer = ctx.ReadBuffer(0);
        output_buffer.resize_destructive(ctx.GetWriteBufferSize(0));
        inline_output_buffer.resize_destructive(ctx.GetWriteBufferSize(1));
        const auto nv_result =
            nvdrv->Ioctl3(fd, command, input_buffer, output_buffer, inline_output_buffer);
        if (command.is_out != 0) {
            ctx.WriteBuffer(output_buffer, 0);
            ctx.WriteBuffer(inline_output_buffer, 1);
        }
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.PushEnum(nv_result);
    }

    void Close(HLERequestContext& ctx) {
        EnsureSession(ctx);
        IPC::RequestParser rp{ctx};
        const auto fd = rp.Pop<DeviceFD>();
        const auto result = nvdrv->Close(fd);
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.PushEnum(result);
    }

    void QueryEvent(HLERequestContext& ctx) {
        EnsureSession(ctx);
        IPC::RequestParser rp{ctx};
        const auto fd = rp.Pop<DeviceFD>();
        const auto event_id = rp.Pop<u32>();
        Kernel::KEvent* event = nullptr;
        const NvResult result = nvdrv->QueryEvent(fd, event_id, event);
        if (result == NvResult::Success && event) {
            IPC::ResponseBuilder rb{ctx, 3, 1};
            rb.Push(ResultSuccess);
            rb.PushCopyObjects(ctx, event->GetReadableEvent());
            rb.PushEnum(NvResult::Success);
        } else {
            IPC::ResponseBuilder rb{ctx, 3};
            rb.Push(ResultSuccess);
            rb.PushEnum(result);
        }
    }

    void DumpStatus(HLERequestContext& ctx) {
        LOG_DEBUG(Service_NVDRV, "(STUBBED) NVDBG_D::DumpStatus called");
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void InitializeDevtools(HLERequestContext& ctx) {
        EnsureSession(ctx);
        LOG_DEBUG(Service_NVDRV, "(STUBBED) NVDBG_D::InitializeDevtools called");
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.PushEnum(NvResult::Success);
    }

    void SetConfiguration(HLERequestContext& ctx) {
        LOG_DEBUG(Service_NVDRV, "(STUBBED) NVDBG_D::SetConfiguration called");
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.PushEnum(NvResult::Success);
    }

    std::shared_ptr<Module> nvdrv;
    bool is_initialized{};
    NvCore::SessionId session_id{};
    Common::ScratchBuffer<u8> output_buffer;
    Common::ScratchBuffer<u8> inline_output_buffer;
};

void LoopProcess(Core::System& system) {
    auto server_manager = std::make_unique<ServerManager>(system);
    auto module = std::make_shared<Module>(system);
    server_manager->RegisterNamedService("nvdrv", std::make_shared<NVDRV>(system, module, "nvdrv"));

    const auto NvdrvInterfaceFactoryForApplets = [&, module] {
        return std::make_shared<NVDRV>(system, module, "nvdrv:a");
    };

    server_manager->RegisterNamedService("nvdrv:a", NvdrvInterfaceFactoryForApplets);
    server_manager->RegisterNamedService("nvdrv:s", std::make_shared<NVDRV>(system, module, "nvdrv:s"));
    server_manager->RegisterNamedService("nvdrv:t", std::make_shared<NVDRV>(system, module, "nvdrv:t"));
    server_manager->RegisterNamedService("nvmemp", std::make_shared<NVMEMP>(system));
    server_manager->RegisterNamedService("nvgem:c", std::make_shared<NVGEM_C>(system));
    server_manager->RegisterNamedService("nvgem:cd", std::make_shared<NVGEM_CD>(system));
    // +10.0.0
    if (FirmwareManager::GetFirmwareVersion(system).first.major >= 10) {
        server_manager->RegisterNamedService("nvdbg:d", std::make_shared<NVDBG_D>(system, module));
    }
    ServerManager::RunServer(std::move(server_manager));
}

Module::Module(Core::System& system)
    : container{system.Host1x()}, service_context{system, "nvdrv"}, events_interface{*this} {
    // Switch 2 state kept in globals belongs to one emulation session. A game started after another
    // in the same window inherited the previous game's GPU mappings and queue semaphore regions
    // (their table filled up, so the new game's GPU waits never completed) and the Switch 2 flags.
    Devices::Nx2GpuMemoryRegistry::Get().Reset();
    Tegra::Nx2ClearSemaphoreRegions();
    Tegra::Nx2ClearSparseRegions();
    Tegra::Nx2ClearGpuWrittenPages();
    Tegra::Nx2SemaphoreWaiters::Get().Clear();
    const bool is_nx2_session = Settings::IsCurrentProgramSwitch2();
    Devices::g_nx2_driver = is_nx2_session;
    Tegra::g_nx2_ampere = is_nx2_session;
    Tegra::g_nx2_program_id.store(is_nx2_session ? system.GetApplicationProcessProgramID() : 0ULL, std::memory_order_relaxed);
    Core::g_nx2_present_count = 0;
    nx2_stub_builder = [this, &system](DeviceFD fd, const std::string& name) {
        auto device = std::make_shared<Devices::nx2_stub_device>(system, name);
        open_files.emplace(fd, device);
        return std::static_pointer_cast<Devices::nvdevice>(device);
    };
    builders["/dev/nvhost-as-gpu"] = [this, &system](DeviceFD fd) {
        auto device = std::make_shared<Devices::nvhost_as_gpu>(system, *this, container);
        return open_files.emplace(fd, std::move(device)).first;
    };
    builders["/dev/nvhost-gpu"] = [this, &system](DeviceFD fd) {
        auto device = std::make_shared<Devices::nvhost_gpu>(system, events_interface, container);
        return open_files.emplace(fd, std::move(device)).first;
    };
    builders["/dev/nvhost-tsg-gpu"] = [this, &system](DeviceFD fd) {
        auto device = std::make_shared<Devices::nvhost_tsg_gpu>(system, *this, container);
        return open_files.emplace(fd, std::move(device)).first;
    };
    builders["/dev/nvhost-ctrl-gpu"] = [this, &system](DeviceFD fd) {
        auto device = std::make_shared<Devices::nvhost_ctrl_gpu>(system, events_interface);
        return open_files.emplace(fd, std::move(device)).first;
    };
    builders["/dev/nvmap"] = [this, &system](DeviceFD fd) {
        auto device = std::make_shared<Devices::nvmap>(system, container);
        return open_files.emplace(fd, std::move(device)).first;
    };
    builders["/dev/nvdisp_disp0"] = [this, &system](DeviceFD fd) {
        auto device = std::make_shared<Devices::nvdisp_disp0>(system, container);
        return open_files.emplace(fd, std::move(device)).first;
    };
    builders["/dev/nvhost-ctrl"] = [this, &system](DeviceFD fd) {
        auto device = std::make_shared<Devices::nvhost_ctrl>(system, events_interface, container);
        return open_files.emplace(fd, std::move(device)).first;
    };
    builders["/dev/nvhost-nvdec"] = [this, &system](DeviceFD fd) {
        auto device = std::make_shared<Devices::nvhost_nvdec>(system, container);
        return open_files.emplace(fd, std::move(device)).first;
    };
    builders["/dev/nvhost-nvdec1"] = [this, &system](DeviceFD fd) {
        auto device = std::make_shared<Devices::nvhost_nvdec>(system, container);
        return open_files.emplace(fd, std::move(device)).first;
    };
    builders["/dev/nvhost-nvjpg"] = [this, &system](DeviceFD fd) {
        auto device = std::make_shared<Devices::nvhost_nvjpg>(system, container);
        return open_files.emplace(fd, std::move(device)).first;
    };
    builders["/dev/nvhost-ofa"] = [this, &system](DeviceFD fd) {
        auto device = std::make_shared<Devices::nvhost_ofa>(system, container);
        return open_files.emplace(fd, std::move(device)).first;
    };
    builders["/dev/nvhost-fde"] = [this, &system](DeviceFD fd) {
        auto device = std::make_shared<Devices::nx2_stub_device>(system, "/dev/nvhost-fde");
        return open_files.emplace(fd, std::move(device)).first;
    };
    builders["/dev/nvhost-vic"] = [this, &system](DeviceFD fd) {
        auto device = std::make_shared<Devices::nvhost_vic>(system, container);
        return open_files.emplace(fd, std::move(device)).first;
    };
}

Module::~Module() {}

NvResult Module::VerifyFD(DeviceFD fd) const {
    if (fd < 0) {
        LOG_ERROR(Service_NVDRV, "Invalid DeviceFD={}!", fd);
        return NvResult::InvalidState;
    }

    if (open_files.find(fd) == open_files.end()) {
        LOG_ERROR(Service_NVDRV, "Could not find DeviceFD={}!", fd);
        return NvResult::NotImplemented;
    }

    return NvResult::Success;
}

DeviceFD Module::Open(const std::string& device_name, NvCore::SessionId session_id) {
    auto it = builders.find(device_name);
    if (it == builders.end() &&
        device_name.starts_with("/dev/nvhost-")) {
        // Newer nvgpu nodes used by Switch 2 drivers (e.g. /dev/nvhost-tsg-gpu): serve them with
        // a logged stub instead of failing the open.
        LOG_WARNING(Service_NVDRV, "Opening unknown device {} as a Switch 2 stub", device_name);
        const DeviceFD fd = next_fd++;
        auto device = nx2_stub_builder(fd, device_name);
        device->OnOpen(session_id, fd);
        return fd;
    }
    if (it == builders.end()) {
        LOG_ERROR(Service_NVDRV, "Trying to open unknown device {}", device_name);
        return INVALID_NVDRV_FD;
    }

    const DeviceFD fd = next_fd++;
    auto& builder = it->second;
    auto device = builder(fd)->second;

    device->OnOpen(session_id, fd);

    return fd;
}

NvResult Module::Ioctl1(DeviceFD fd, Ioctl command, std::span<const u8> input,
                        std::span<u8> output) {
    if (fd < 0) {
        LOG_ERROR(Service_NVDRV, "Invalid DeviceFD={}!", fd);
        return NvResult::InvalidState;
    }

    const auto itr = open_files.find(fd);

    if (itr == open_files.end()) {
        LOG_ERROR(Service_NVDRV, "Could not find DeviceFD={}!", fd);
        return NvResult::NotImplemented;
    }

    return itr->second->Ioctl1(fd, command, input, output);
}

NvResult Module::Ioctl2(DeviceFD fd, Ioctl command, std::span<const u8> input,
                        std::span<const u8> inline_input, std::span<u8> output) {
    if (fd < 0) {
        LOG_ERROR(Service_NVDRV, "Invalid DeviceFD={}!", fd);
        return NvResult::InvalidState;
    }

    const auto itr = open_files.find(fd);

    if (itr == open_files.end()) {
        LOG_ERROR(Service_NVDRV, "Could not find DeviceFD={}!", fd);
        return NvResult::NotImplemented;
    }

    return itr->second->Ioctl2(fd, command, input, inline_input, output);
}

NvResult Module::Ioctl3(DeviceFD fd, Ioctl command, std::span<const u8> input, std::span<u8> output,
                        std::span<u8> inline_output) {
    if (fd < 0) {
        LOG_ERROR(Service_NVDRV, "Invalid DeviceFD={}!", fd);
        return NvResult::InvalidState;
    }

    const auto itr = open_files.find(fd);

    if (itr == open_files.end()) {
        LOG_ERROR(Service_NVDRV, "Could not find DeviceFD={}!", fd);
        return NvResult::NotImplemented;
    }

    return itr->second->Ioctl3(fd, command, input, output, inline_output);
}

NvResult Module::Close(DeviceFD fd) {
    if (fd < 0) {
        LOG_ERROR(Service_NVDRV, "Invalid DeviceFD={}!", fd);
        return NvResult::InvalidState;
    }

    const auto itr = open_files.find(fd);

    if (itr == open_files.end()) {
        LOG_ERROR(Service_NVDRV, "Could not find DeviceFD={}!", fd);
        return NvResult::NotImplemented;
    }

    itr->second->OnClose(fd);

    open_files.erase(itr);

    return NvResult::Success;
}

NvResult Module::QueryEvent(DeviceFD fd, u32 event_id, Kernel::KEvent*& event) {
    if (fd < 0) {
        LOG_ERROR(Service_NVDRV, "Invalid DeviceFD={}!", fd);
        return NvResult::InvalidState;
    }

    const auto itr = open_files.find(fd);

    if (itr == open_files.end()) {
        LOG_ERROR(Service_NVDRV, "Could not find DeviceFD={}!", fd);
        return NvResult::NotImplemented;
    }

    event = itr->second->QueryEvent(event_id);
    if (!event) {
        return NvResult::BadParameter;
    }
    return NvResult::Success;
}

} // namespace Service::Nvidia
