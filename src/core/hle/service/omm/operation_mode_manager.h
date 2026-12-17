// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "core/hle/service/kernel_helpers.h"
#include "core/hle/service/service.h"

namespace Core {
class System;
}

namespace Kernel {
class KEvent;
}

namespace Service::OMM {

class IOperationModeManager final : public ServiceFramework<IOperationModeManager> {
public:
    explicit IOperationModeManager(Core::System& system_);
    ~IOperationModeManager() override;

private:
    void GetOperationMode(HLERequestContext& ctx);
    void GetOperationModeChangeEvent(HLERequestContext& ctx);
    void Succeed(HLERequestContext& ctx);
    void GetCradleStatus(HLERequestContext& ctx);
    void GetCradleFwVersion(HLERequestContext& ctx);
    void SetOperationModePolicy(HLERequestContext& ctx);
    void GetDefaultDisplayResolution(HLERequestContext& ctx);
    void GetDefaultDisplayResolutionChangeEvent(HLERequestContext& ctx);
    void ShouldSleepOnBoot(HLERequestContext& ctx);
    void GetHdcpAuthenticationFailedEvent(HLERequestContext& ctx);
    void GetHdcpAuthenticationFailedEmulationEnabled(HLERequestContext& ctx);
    void SetHdcpAuthenticationFailedEmulation(HLERequestContext& ctx);
    void GetHdcpStateChangeEvent(HLERequestContext& ctx);
    void GetHdcpState(HLERequestContext& ctx);
    void GetOperationModeSystemInfo(HLERequestContext& ctx);
    void GetAppletFullAwakingSystemEvent(HLERequestContext& ctx);
    void CreateCradleFirmwareUpdater(HLERequestContext& ctx);

    KernelHelpers::ServiceContext service_context;
    Kernel::KEvent* operation_mode_event{};
    Kernel::KEvent* display_resolution_event{};
    Kernel::KEvent* hdcp_failed_event{};
    Kernel::KEvent* hdcp_state_event{};
    Kernel::KEvent* full_awakening_event{};
    bool hdcp_emulation_enabled{false};
};

} // namespace Service::OMM
