// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "common/thermal_governor.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "common/logging.h"
#include "common/settings.h"

#ifdef _WIN32
#include <windows.h>
#endif

#ifdef __ANDROID__
#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace Common {

namespace {

constexpr s64 POLL_INTERVAL_NS = 1'000'000'000LL; // 1 Hz

[[nodiscard]] ThermalLevel MapAndroidThermalStatus(int status) noexcept {
    if (status <= 0) {
        return ThermalLevel::Nominal;
    }
    if (status == 1) {
        return ThermalLevel::Light;
    }
    if (status == 2) {
        return ThermalLevel::Moderate;
    }
    return ThermalLevel::Severe;
}

#ifdef __ANDROID__
struct AThermalManager;

using PFN_AThermal_acquireManager = AThermalManager* (*)();
using PFN_AThermal_releaseManager = void (*)(AThermalManager*);
using PFN_AThermal_getCurrentThermalStatus = int (*)(AThermalManager*);
using PFN_AThermal_getThermalHeadroom = float (*)(AThermalManager*, int);

struct AndroidThermalApi {
    PFN_AThermal_acquireManager acquire_manager = nullptr;
    PFN_AThermal_releaseManager release_manager = nullptr;
    PFN_AThermal_getCurrentThermalStatus get_status = nullptr;
    PFN_AThermal_getThermalHeadroom get_headroom = nullptr;
    AThermalManager* manager = nullptr;
    bool attempted = false;

    void Init() noexcept {
        if (attempted) {
            return;
        }
        attempted = true;
        void* lib = dlopen("libandroid.so", RTLD_NOW);
        if (lib == nullptr) {
            return;
        }
        acquire_manager = reinterpret_cast<PFN_AThermal_acquireManager>(
            dlsym(lib, "AThermal_acquireManager"));
        release_manager = reinterpret_cast<PFN_AThermal_releaseManager>(
            dlsym(lib, "AThermal_releaseManager"));
        get_status = reinterpret_cast<PFN_AThermal_getCurrentThermalStatus>(
            dlsym(lib, "AThermal_getCurrentThermalStatus"));
        get_headroom = reinterpret_cast<PFN_AThermal_getThermalHeadroom>(
            dlsym(lib, "AThermal_getThermalHeadroom"));

        if (acquire_manager != nullptr) {
            manager = acquire_manager();
        }
        if (manager != nullptr) {
            LOG_INFO(Common,
                     "ThermalGovernor: Android NDK AThermal API active (status={}, headroom={})",
                     get_status != nullptr ? "yes" : "no",
                     get_headroom != nullptr ? "yes" : "no");
        }
    }

    void Shutdown() noexcept {
        if (manager != nullptr && release_manager != nullptr) {
            release_manager(manager);
            manager = nullptr;
        }
    }
};

AndroidThermalApi& GetAndroidThermalApi() noexcept {
    static AndroidThermalApi api;
    return api;
}

struct SysfsTempReading {
    int max_soc_c{0};
    int battery_c{0};
};

SysfsTempReading ReadAndroidSysfsTemps() noexcept {
    static const char* const kSocNodes[] = {
        "/sys/class/kgsl/kgsl-3d0/temp",
        "/sys/class/thermal/thermal_zone0/temp",
        "/sys/class/thermal/thermal_zone1/temp",
        "/sys/class/thermal/thermal_zone2/temp",
        "/sys/class/thermal/thermal_zone3/temp",
        "/sys/class/thermal/thermal_zone4/temp",
        "/sys/class/thermal/thermal_zone5/temp",
        "/sys/class/thermal/thermal_zone6/temp",
        "/sys/class/thermal/thermal_zone7/temp",
    };
    SysfsTempReading reading{};
    char buf[32]{};

    auto read_node = [&buf](const char* path, int& out_raw) -> bool {
        const int fd = open(path, O_RDONLY);
        if (fd < 0) {
            return false;
        }
        const ssize_t n = read(fd, buf, sizeof(buf) - 1);
        close(fd);
        if (n <= 0) {
            return false;
        }
        buf[n] = '\0';
        out_raw = std::atoi(buf);
        return true;
    };

    for (const char* path : kSocNodes) {
        int raw = 0;
        if (!read_node(path, raw)) {
            continue;
        }
        int c = raw;
        if (raw > 1000) {
            c = raw / 1000;
        } else if (raw > 200) {
            c = raw / 10;
        }
        if (c > 0 && c < 125) {
            reading.max_soc_c = (std::max)(reading.max_soc_c, c);
        }
    }

    int bat_raw = 0;
    if (read_node("/sys/class/power_supply/battery/temp", bat_raw)) {
        const int c = (bat_raw > 1000) ? (bat_raw / 1000) : (bat_raw / 10);
        if (c > 0 && c < 85) {
            reading.battery_c = c;
        }
    }

    return reading;
}
#endif

} // Anonymous namespace

ThermalGovernor& ThermalGovernor::Instance() noexcept {
    static ThermalGovernor instance;
    return instance;
}

ThermalGovernor::ThermalGovernor() = default;

ThermalGovernor::~ThermalGovernor() {
#ifdef __ANDROID__
    GetAndroidThermalApi().Shutdown();
#endif
}

void ThermalGovernor::Poll() noexcept {
    const s64 now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                           std::chrono::steady_clock::now().time_since_epoch())
                           .count();
    s64 expected = next_poll_ns.load(std::memory_order_relaxed);
    if (now_ns < expected) {
        return;
    }
    if (!next_poll_ns.compare_exchange_strong(expected, now_ns + POLL_INTERVAL_NS,
                                              std::memory_order_relaxed)) {
        return;
    }
    PollPlatform();
}

void ThermalGovernor::SetExternalThermalLevel(ThermalLevel level) noexcept {
    external_level.store(static_cast<u32>(level), std::memory_order_relaxed);
}

void ThermalGovernor::SetExternalThermalStatus(int android_thermal_status) noexcept {
    SetExternalThermalLevel(MapAndroidThermalStatus(android_thermal_status));
}

ThermalLevel ThermalGovernor::Level() const noexcept {
    const u32 p = polled_level.load(std::memory_order_relaxed);
    const u32 e = external_level.load(std::memory_order_relaxed);
    const u32 combined = (std::max)(p, e);
    return static_cast<ThermalLevel>((std::min<u32>)(combined, static_cast<u32>(ThermalLevel::Severe)));
}

bool ThermalGovernor::ShouldEcoThrottle() const noexcept {
    return Level() >= ThermalLevel::Light || Settings::values.eco_thermal_mode.GetValue() ||
           Settings::values.eco_frame_pacing.GetValue();
}

void ThermalGovernor::PollPlatform() noexcept {
    ThermalLevel detected = ThermalLevel::Nominal;

#ifdef __ANDROID__
    auto& api = GetAndroidThermalApi();
    api.Init();

    bool have_ndk_signal = false;
    if (api.manager != nullptr) {
        if (api.get_status != nullptr) {
            const int status = api.get_status(api.manager);
            if (status >= 0) {
                detected = (std::max)(detected, MapAndroidThermalStatus(status));
                have_ndk_signal = true;
            }
        }
        if (api.get_headroom != nullptr) {
            const float headroom = api.get_headroom(api.manager, 10);
            if (!std::isnan(headroom) && headroom >= 0.0f) {
                last_headroom.store(headroom, std::memory_order_relaxed);
                have_ndk_signal = true;
                if (headroom >= 1.05f) {
                    detected = (std::max)(detected, ThermalLevel::Severe);
                } else if (headroom >= 0.96f) {
                    detected = (std::max)(detected, ThermalLevel::Moderate);
                } else if (headroom >= 0.88f) {
                    detected = (std::max)(detected, ThermalLevel::Light);
                }
            }
        }
    }

    const SysfsTempReading temps = ReadAndroidSysfsTemps();
    const int reported_temp = (std::max)(temps.max_soc_c, temps.battery_c);
    if (reported_temp > 0) {
        last_temp_c.store(reported_temp, std::memory_order_relaxed);
    }

    if (!have_ndk_signal || temps.max_soc_c >= 72 || temps.battery_c >= 41) {
        if (temps.max_soc_c >= 78 || temps.battery_c >= 44) {
            detected = (std::max)(detected, ThermalLevel::Severe);
        } else if (temps.max_soc_c >= 70 || temps.battery_c >= 42) {
            detected = (std::max)(detected, ThermalLevel::Moderate);
        } else if (temps.max_soc_c >= 60 || temps.battery_c >= 40) {
            detected = (std::max)(detected, ThermalLevel::Light);
        }
    }
#elif defined(_WIN32)
    SYSTEM_POWER_STATUS sps{};
    if (GetSystemPowerStatus(&sps) != 0) {
        const bool on_battery = (sps.ACLineStatus == 0);
        const bool battery_saver = (sps.SystemStatusFlag != 0);
        if (battery_saver) {
            detected = (std::max)(detected, ThermalLevel::Light);
        }
        if (on_battery && sps.BatteryLifePercent != 255 && sps.BatteryLifePercent <= 15) {
            detected = (std::max)(detected, ThermalLevel::Moderate);
        } else if (on_battery && sps.BatteryLifePercent != 255 && sps.BatteryLifePercent <= 25) {
            detected = (std::max)(detected, ThermalLevel::Light);
        }
    }
#endif

    polled_level.store(static_cast<u32>(detected), std::memory_order_relaxed);
}

} // namespace Common
