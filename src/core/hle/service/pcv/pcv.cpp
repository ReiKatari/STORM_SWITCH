// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <span>
#include <vector>

#include "common/settings.h"
#include "core/hle/service/ipc_helpers.h"
#include "core/hle/service/pcv/pcv.h"
#include "core/hle/service/server_manager.h"
#include "core/hle/service/service.h"

namespace Service::PCV {

namespace {

struct DvfsEntry {
    u32 frequency_hz;
    u32 voltage_mv;
};

std::span<const u32> GetPossibleRatesForDevice(DeviceCode code) {
    const bool is_sw2 = Settings::IsCurrentProgramSwitch2();
    static constexpr std::array<u32, 4> sw1_cpu{1020000000U, 1224000000U, 1785000000U, 2040000000U};
    static constexpr std::array<u32, 5> sw2_cpu{500000000U, 998400000U, 1101000000U, 1400000000U, 1700000000U};
    static constexpr std::array<u32, 4> sw1_gpu{384000000U, 768000000U, 921600000U, 1228800000U};
    static constexpr std::array<u32, 5> sw2_gpu{307200000U, 561000000U, 844800000U, 1007250000U, 1100000000U};
    static constexpr std::array<u32, 3> sw1_emc{1331200000U, 1600000000U, 1866000000U};
    static constexpr std::array<u32, 4> sw2_emc{800000000U, 1600000000U, 2133000000U, 3200000000U};
    static constexpr std::array<u32, 2> generic_rates{204000000U, 408000000U};

    switch (code) {
    case DeviceCode::Cpu:
        return is_sw2 ? std::span<const u32>{sw2_cpu} : std::span<const u32>{sw1_cpu};
    case DeviceCode::Gpu:
        return is_sw2 ? std::span<const u32>{sw2_gpu} : std::span<const u32>{sw1_gpu};
    case DeviceCode::Emc:
        return is_sw2 ? std::span<const u32>{sw2_emc} : std::span<const u32>{sw1_emc};
    default:
        return generic_rates;
    }
}

std::vector<u32> GetEffectivePossibleRatesForDevice(DeviceCode code) {
    const auto base = GetPossibleRatesForDevice(code);
    std::vector<u32> rates(base.begin(), base.end());
    if (code == DeviceCode::Cpu &&
        Settings::values.cpu_clock.GetValue() == Settings::CpuClock::Custom) {
        const u32 mhz = std::clamp<u32>(Settings::values.custom_cpu_clock_mhz.GetValue(), 510U, 2600U);
        const u32 custom_hz = mhz * 1000000U;
        if (std::find(rates.begin(), rates.end(), custom_hz) == rates.end()) {
            rates.push_back(custom_hz);
            std::sort(rates.begin(), rates.end());
        }
    } else if (code == DeviceCode::Gpu &&
               Settings::values.gpu_clock.GetValue() == Settings::GpuClock::Custom) {
        const u32 mhz = std::clamp<u32>(Settings::values.custom_gpu_clock_mhz.GetValue(), 153U, 1600U);
        const u32 custom_hz = mhz * 1000000U;
        if (std::find(rates.begin(), rates.end(), custom_hz) == rates.end()) {
            rates.push_back(custom_hz);
            std::sort(rates.begin(), rates.end());
        }
    }
    return rates;
}

std::vector<DvfsEntry> GetDvfsEntriesForDevice(DeviceCode code) {
    const auto rates = GetEffectivePossibleRatesForDevice(code);
    std::vector<DvfsEntry> entries;
    entries.reserve(rates.size());
    u32 mv = 725;
    for (u32 rate : rates) {
        entries.push_back({rate, mv});
        mv += 50;
    }
    return entries;
}

void WriteClockRatesResponse(HLERequestContext& ctx, DeviceCode code) {
    const auto rates = GetEffectivePossibleRatesForDevice(code);
    const std::size_t max_bytes = ctx.GetWriteBufferSize();
    const std::size_t max_count = max_bytes / sizeof(u32);
    const std::size_t copy_count = (std::min)(rates.size(), max_count);
    if (copy_count > 0) {
        ctx.WriteBuffer(rates.data(), copy_count * sizeof(u32));
    }
    IPC::ResponseBuilder rb{ctx, 4};
    rb.Push(ResultSuccess);
    rb.Push<u32>(static_cast<u32>(copy_count));
    rb.Push<u32>(static_cast<u32>(rates.size()));
}

void WriteDvfsResponse(HLERequestContext& ctx, DeviceCode code) {
    const auto entries = GetDvfsEntriesForDevice(code);
    const std::size_t max_bytes = ctx.GetWriteBufferSize();
    const std::size_t max_count = max_bytes / sizeof(DvfsEntry);
    const std::size_t copy_count = (std::min)(entries.size(), max_count);
    if (copy_count > 0) {
        ctx.WriteBuffer(entries.data(), copy_count * sizeof(DvfsEntry));
    }
    IPC::ResponseBuilder rb{ctx, 3};
    rb.Push(ResultSuccess);
    rb.Push<u32>(static_cast<u32>(copy_count));
}

} // namespace

class PCV final : public ServiceFramework<PCV> {
public:
    explicit PCV(Core::System& system_) : ServiceFramework{system_, "pcv"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, nullptr, "SetPowerEnabled"},
            {1, nullptr, "SetClockEnabled"},
            {2, &PCV::SetClockRate, "SetClockRate"},
            {3, &PCV::GetClockRate, "GetClockRate"},
            {4, nullptr, "GetState"},
            {5, &PCV::GetPossibleClockRates, "GetPossibleClockRates"},
            {6, nullptr, "SetMinVClockRate"},
            {7, nullptr, "SetReset"},
            {8, nullptr, "SetVoltageEnabled"},
            {9, nullptr, "GetVoltageEnabled"},
            {10, nullptr, "GetVoltageRange"},
            {11, nullptr, "SetVoltageValue"},
            {12, nullptr, "GetVoltageValue"},
            {13, &PCV::GetTemperatureThresholds, "GetTemperatureThresholds"},
            {14, nullptr, "SetTemperature"},
            {15, nullptr, "Initialize"},
            {16, nullptr, "IsInitialized"},
            {17, nullptr, "Finalize"},
            {18, nullptr, "PowerOn"},
            {19, nullptr, "PowerOff"},
            {20, nullptr, "ChangeVoltage"},
            {21, nullptr, "GetPowerClockInfoEvent"},
            {22, nullptr, "GetOscillatorClock"},
            {23, &PCV::GetDvfsTable, "GetDvfsTable"},
            {24, &PCV::GetModuleStateTable, "GetModuleStateTable"},
            {25, nullptr, "GetPowerDomainStateTable"},
            {26, nullptr, "GetFuseInfo"},
            {27, nullptr, "GetDramId"},
            {28, nullptr, "IsPoweredOn"},
            {29, nullptr, "GetVoltage"},
        };
        // clang-format on

        RegisterHandlers(functions);
    }

private:
    void SetClockRate(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        (void)rp.Pop<u32>();
        last_rate = rp.Pop<u32>();
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetClockRate(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto code = static_cast<DeviceCode>(rp.Pop<u32>());
        u32 rate = 0;
        if (code == DeviceCode::Cpu &&
            Settings::values.cpu_clock.GetValue() == Settings::CpuClock::Custom) {
            rate = std::clamp<u32>(Settings::values.custom_cpu_clock_mhz.GetValue(), 510U, 2600U) *
                   1000000U;
        } else if (code == DeviceCode::Gpu &&
                   Settings::values.gpu_clock.GetValue() == Settings::GpuClock::Custom) {
            rate = std::clamp<u32>(Settings::values.custom_gpu_clock_mhz.GetValue(), 153U, 1600U) *
                   1000000U;
        } else {
            const auto rates = GetPossibleRatesForDevice(code);
            rate = last_rate != 0 ? last_rate : (rates.empty() ? 0U : rates.front());
        }
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(rate);
    }

    void GetPossibleClockRates(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto code = static_cast<DeviceCode>(rp.Pop<u32>());
        WriteClockRatesResponse(ctx, code);
    }

    void GetDvfsTable(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto code = static_cast<DeviceCode>(rp.Pop<u32>());
        WriteDvfsResponse(ctx, code);
    }

    void GetTemperatureThresholds(HLERequestContext& ctx) {
        static constexpr std::array<s32, 2> thresholds{65000, 85000};
        if (ctx.GetWriteBufferSize() >= sizeof(thresholds)) {
            ctx.WriteBuffer(thresholds);
        }
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(static_cast<u32>(thresholds.size()));
    }

    void GetModuleStateTable(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(0);
    }

    u32 last_rate{};
};

class IClkrstSession final : public ServiceFramework<IClkrstSession> {
public:
    explicit IClkrstSession(Core::System& system_, DeviceCode device_code_)
        : ServiceFramework{system_, "IClkrstSession"}, device_code(device_code_) {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, nullptr, "SetClockEnabled"},
            {1, nullptr, "SetClockDisabled"},
            {2, nullptr, "SetResetAsserted"},
            {3, nullptr, "SetResetDeasserted"},
            {4, nullptr, "SetPowerEnabled"},
            {5, nullptr, "SetPowerDisabled"},
            {6, nullptr, "GetState"},
            {7, &IClkrstSession::SetClockRate, "SetClockRate"},
            {8, &IClkrstSession::GetClockRate, "GetClockRate"},
            {9, nullptr, "SetMinVClockRate"},
            {10, &IClkrstSession::GetPossibleClockRates, "GetPossibleClockRates"},
            {11, &IClkrstSession::GetDvfsTable, "GetDvfsTable"},
        };
        // clang-format on
        RegisterHandlers(functions);
    }

private:
    void SetClockRate(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        clock_rate = rp.Pop<u32>();
        LOG_DEBUG(Service_PCV, "called, clock_rate={}", clock_rate);

        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetClockRate(HLERequestContext& ctx) {
        const bool is_sw2 = Settings::IsCurrentProgramSwitch2();
        u32 reported_rate = clock_rate;
        if (device_code == DeviceCode::Cpu) {
            switch (Settings::values.cpu_clock.GetValue()) {
            case Settings::CpuClock::Boost:
                reported_rate = is_sw2 ? 1400000000U : 1785000000U;
                break;
            case Settings::CpuClock::Overclock:
                reported_rate = is_sw2 ? 1700000000U : 2040000000U;
                break;
            case Settings::CpuClock::Custom:
                reported_rate =
                    std::clamp<u32>(Settings::values.custom_cpu_clock_mhz.GetValue(), 510U, 2600U) *
                    1000000U;
                break;
            default:
                if (reported_rate == 0) {
                    reported_rate = is_sw2 ? 1101000000U : 1020000000U;
                }
                break;
            }
        } else if (device_code == DeviceCode::Gpu) {
            switch (Settings::values.gpu_clock.GetValue()) {
            case Settings::GpuClock::Boost:
                reported_rate = is_sw2 ? 1007250000U : 921600000U;
                break;
            case Settings::GpuClock::Overclock:
                reported_rate = is_sw2 ? 1100000000U : 1228800000U;
                break;
            case Settings::GpuClock::Custom:
                reported_rate =
                    std::clamp<u32>(Settings::values.custom_gpu_clock_mhz.GetValue(), 153U, 1600U) *
                    1000000U;
                break;
            default:
                if (reported_rate == 0) {
                    reported_rate = is_sw2 ? 561000000U : 768000000U;
                }
                break;
            }
        } else if (device_code == DeviceCode::Emc && reported_rate == 0) {
            reported_rate = is_sw2 ? 2133000000U : 1600000000U;
        }
        LOG_DEBUG(Service_PCV, "called, device_code={}, reported_rate={}", device_code,
                  reported_rate);

        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(reported_rate);
    }

    void GetPossibleClockRates(HLERequestContext& ctx) {
        WriteClockRatesResponse(ctx, device_code);
    }

    void GetDvfsTable(HLERequestContext& ctx) {
        WriteDvfsResponse(ctx, device_code);
    }

    DeviceCode device_code;
    u32 clock_rate{};
};

class CLKRST final : public ServiceFramework<CLKRST> {
public:
    explicit CLKRST(Core::System& system_, const char* name) : ServiceFramework{system_, name} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, &CLKRST::OpenSession, "OpenSession"},
            {1, &CLKRST::GetTemperatureThresholds, "GetTemperatureThresholds"},
            {2, &CLKRST::SetTemperature, "SetTemperature"},
            {3, &CLKRST::GetModuleStateTable, "GetModuleStateTable"},
            {4, nullptr, "GetModuleStateTableEvent"},
            {5, &CLKRST::GetModuleStateTableMaxCount, "GetModuleStateTableMaxCount"},
        };
        // clang-format on

        RegisterHandlers(functions);
    }

private:
    void OpenSession(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto device_code = static_cast<DeviceCode>(rp.Pop<u32>());
        const auto unknown_input = rp.Pop<u32>();

        LOG_DEBUG(Service_PCV, "called, device_code={}, input={}", device_code, unknown_input);

        IPC::ResponseBuilder rb{ctx, 2, 0, 1};
        rb.Push(ResultSuccess);
        rb.PushIpcInterface<IClkrstSession>(ctx, system, device_code);
    }

    void GetTemperatureThresholds(HLERequestContext& ctx) {
        static constexpr std::array<s32, 2> thresholds{65000, 85000};
        if (ctx.GetWriteBufferSize() >= sizeof(thresholds)) {
            ctx.WriteBuffer(thresholds);
        }
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(static_cast<u32>(thresholds.size()));
    }

    void SetTemperature(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetModuleStateTable(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(0);
    }

    void GetModuleStateTableMaxCount(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(64);
    }
};

class CLKRST_A final : public ServiceFramework<CLKRST_A> {
public:
    explicit CLKRST_A(Core::System& system_) : ServiceFramework{system_, "clkrst:a"} {
        static const FunctionInfo functions[] = {
            {0, &CLKRST_A::ReleaseControl, "ReleaseControl"},
        };
        RegisterHandlers(functions);
    }

private:
    void ReleaseControl(HLERequestContext& ctx) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }
};

void LoopProcess(Core::System& system) {
    auto server_manager = std::make_unique<ServerManager>(system);

    server_manager->RegisterNamedService("pcv", std::make_shared<PCV>(system));
    server_manager->RegisterNamedService("clkrst", std::make_shared<CLKRST>(system, "clkrst"));
    server_manager->RegisterNamedService("clkrst:i", std::make_shared<CLKRST>(system, "clkrst:i"));
    server_manager->RegisterNamedService("clkrst:a", std::make_shared<CLKRST_A>(system));
    ServerManager::RunServer(std::move(server_manager));
}

} // namespace Service::PCV
