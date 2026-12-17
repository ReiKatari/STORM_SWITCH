// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>

#include "common/settings.h"
#include "core/core.h"
#include "core/hle/service/am/applet.h"
#include "core/hle/service/cmif_types.h"
#include "core/hle/service/nx2_stub_interface.h"
#include "core/hle/service/service.h"

namespace Service::AM {

// Switch 2 interface returned by IApplicationProxy command 60. nn::oe's
// GetCurrentGraphicsScale reads command 10 and accepts 10, 20 or 30 (scale enum 0, 1, 2).
// Tier 0 (10) = Handheld, Tier 1 (20) = Console / Docked, Tier 2 (30) = Ultra/Enhanced.
class IGraphicsScaleController final : public ServiceFramework<IGraphicsScaleController> {
public:
    explicit IGraphicsScaleController(Core::System& system_, std::shared_ptr<Applet> applet = nullptr)
        : ServiceFramework{system_, "nx2:IGraphicsScaleController"},
          m_applet{std::move(applet)},
          m_last_docked{Settings::IsDockedMode()} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {10, D<&IGraphicsScaleController::GetCurrentGraphicsScale>, "GetCurrentGraphicsScale"},
            {20, D<&IGraphicsScaleController::SetGraphicsScaleChangedNotificationEnabled>, "SetGraphicsScaleChangedNotificationEnabled"},
            {1050, D<&IGraphicsScaleController::Unknown1050>, "Unknown1050"},
        };
        // clang-format on
        RegisterHandlers(functions);
    }

private:
    Result GetCurrentGraphicsScale(Out<u32> out_scale) {
        const bool is_docked = Settings::IsDockedMode();
        if (m_notification_enabled && is_docked != m_last_docked && m_applet) {
            std::scoped_lock lk{m_applet->lock};
            m_applet->lifecycle_manager.OnOperationAndPerformanceModeChanged(system.Kernel());
        }
        m_last_docked = is_docked;

        const bool is_enhanced =
            Settings::IsCurrentProgramSwitch2() && is_docked &&
            (Settings::values.resolution_setup.GetValue() >= Settings::ResolutionSetup::Res2X ||
             Settings::values.enable_hdr10.GetValue());
        *out_scale = is_enhanced ? 30U : (is_docked ? 20U : 10U);
        LOG_DEBUG(Service_AM, "called, scale={} (docked={}, enhanced={})", *out_scale, is_docked,
                  is_enhanced);
        R_SUCCEED();
    }

    Result SetGraphicsScaleChangedNotificationEnabled(bool enabled) {
        m_notification_enabled = enabled;
        if (m_applet) {
            std::scoped_lock lk{m_applet->lock};
            m_applet->graphics_scale_changed_notification_enabled = enabled;
            if (enabled && Settings::IsDockedMode() != m_last_docked) {
                m_last_docked = Settings::IsDockedMode();
                m_applet->lifecycle_manager.OnOperationAndPerformanceModeChanged(system.Kernel());
            }
        }
        LOG_DEBUG(Service_AM, "called, enabled={}", enabled);
        R_SUCCEED();
    }

    Result Unknown1050() {
        LOG_DEBUG(Service_AM, "Unknown1050 called");
        R_SUCCEED();
    }

    std::shared_ptr<Applet> m_applet;
    bool m_notification_enabled{false};
    bool m_last_docked{false};
};

} // namespace Service::AM
