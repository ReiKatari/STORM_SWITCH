// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <utility>

#include "common/logging.h"
#include "common/settings.h"
#include "common/settings_enums.h"
#include "core/core_timing.h"
#include "core/hle/service/apm/apm_controller.h"

namespace Service::APM {

constexpr auto DEFAULT_PERFORMANCE_CONFIGURATION = PerformanceConfiguration::Config7;

Controller::Controller(Core::Timing::CoreTiming& core_timing_)
    : core_timing{core_timing_}, configs{
                                     {PerformanceMode::Normal, DEFAULT_PERFORMANCE_CONFIGURATION},
                                     {PerformanceMode::Boost, DEFAULT_PERFORMANCE_CONFIGURATION},
                                 } {}

Controller::~Controller() = default;

void Controller::SetPerformanceConfiguration(PerformanceMode mode,
                                             PerformanceConfiguration config) {
    static constexpr std::array<std::pair<PerformanceConfiguration, u32>, 27> config_to_speed{{
        {PerformanceConfiguration::Config1, 1020},
        {PerformanceConfiguration::Config2, 1020},
        {PerformanceConfiguration::Config3, 1224},
        {PerformanceConfiguration::Config4, 1020},
        {PerformanceConfiguration::Config5, 1020},
        {PerformanceConfiguration::Config6, 1224},
        {PerformanceConfiguration::Config7, 1020},
        {PerformanceConfiguration::Config8, 1020},
        {PerformanceConfiguration::Config9, 1020},
        {PerformanceConfiguration::Config10, 1020},
        {PerformanceConfiguration::Config11, 1020},
        {PerformanceConfiguration::Config12, 1020},
        {PerformanceConfiguration::Config13, 1785},
        {PerformanceConfiguration::Config14, 1785},
        {PerformanceConfiguration::Config15, 1020},
        {PerformanceConfiguration::Config16, 1020},
        {PerformanceConfiguration::Config17, 1400},
        {PerformanceConfiguration::Config18, 1400},
        {PerformanceConfiguration::Config19, 1700},
        {PerformanceConfiguration::Config20, 1700},
        {PerformanceConfiguration::OunceNormal, 998},
        {PerformanceConfiguration::OunceBoost, 1400},
        {PerformanceConfiguration::OunceDocked, 1101},
        {PerformanceConfiguration::OunceDockedBoost, 1500},
        {PerformanceConfiguration::OunceFastLoad, 1700},
        {PerformanceConfiguration::OuncePartial, 1101},
        {PerformanceConfiguration::OunceOverclock, 1700},
    }};

    const auto iter = std::find_if(config_to_speed.cbegin(), config_to_speed.cend(),
                                   [config](const auto& entry) { return entry.first == config; });

    if (iter == config_to_speed.cend()) {
        LOG_ERROR(Service_APM, "Invalid performance configuration value provided: {}", config);
        return;
    }

    SetClockSpeed(iter->second);
    configs.insert_or_assign(mode, config);
}

void Controller::SetFromCpuBoostMode(CpuBoostMode mode) {
    static constexpr std::array<PerformanceConfiguration, 5> BOOST_MODE_TO_CONFIG_MAP{{
        PerformanceConfiguration::Config7,
        PerformanceConfiguration::Config13,
        PerformanceConfiguration::Config15,
        PerformanceConfiguration::OunceFastLoad,
        PerformanceConfiguration::OunceOverclock,
    }};
    static constexpr std::array<PerformanceConfiguration, 5> OUNCE_BOOST_MODE_TO_CONFIG_MAP{{
        PerformanceConfiguration::OunceNormal,
        PerformanceConfiguration::OunceFastLoad,
        PerformanceConfiguration::OuncePartial,
        PerformanceConfiguration::OunceFastLoad,
        PerformanceConfiguration::OunceOverclock,
    }};

    const auto index = static_cast<std::size_t>(mode);
    const auto& table = Settings::IsCurrentProgramSwitch2() ? OUNCE_BOOST_MODE_TO_CONFIG_MAP
                                                          : BOOST_MODE_TO_CONFIG_MAP;
    if (index >= table.size()) {
        LOG_ERROR(Service_APM, "Invalid CpuBoostMode={}, clamping to max", static_cast<u32>(mode));
        SetPerformanceConfiguration(PerformanceMode::Boost, table.back());
        return;
    }

    SetPerformanceConfiguration(PerformanceMode::Boost, table[index]);
}

void Controller::SetCpuOverclockEnabled(bool enabled) {
    cpu_overclock_enabled = enabled;
    if (enabled) {
        const auto cfg = Settings::IsCurrentProgramSwitch2()
                             ? PerformanceConfiguration::OunceOverclock
                             : PerformanceConfiguration::Config13;
        SetPerformanceConfiguration(GetCurrentPerformanceMode(), cfg);
    } else {
        const auto cfg = Settings::IsCurrentProgramSwitch2()
                             ? PerformanceConfiguration::OunceNormal
                             : DEFAULT_PERFORMANCE_CONFIGURATION;
        SetPerformanceConfiguration(GetCurrentPerformanceMode(), cfg);
    }
}

bool Controller::IsCpuOverclockEnabled() const {
    return cpu_overclock_enabled;
}

PerformanceMode Controller::GetCurrentPerformanceMode() const {
    return Settings::IsDockedMode() ? PerformanceMode::Boost : PerformanceMode::Normal;
}

PerformanceConfiguration Controller::GetCurrentPerformanceConfiguration(PerformanceMode mode) {
    if (configs.find(mode) == configs.end()) {
        configs.insert_or_assign(mode, DEFAULT_PERFORMANCE_CONFIGURATION);
    }

    return configs[mode];
}

void Controller::SetClockSpeed(u32 mhz) {
    LOG_DEBUG(Service_APM, "called, mhz={:08X}", mhz);
    // Note: CoreTiming operates in real nanoseconds; CPU clock scaling is not applied here.
}

} // namespace Service::APM
