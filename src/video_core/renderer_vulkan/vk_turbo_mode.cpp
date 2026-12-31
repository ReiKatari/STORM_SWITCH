// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2022 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#ifdef _WIN32
#include <windows.h>
#include <timeapi.h>
#pragma comment(lib, "winmm.lib")
#endif

#ifdef __ANDROID__
#include <fcntl.h>
#include <unistd.h>
#include <cstdlib>
#include <cstring>
#if defined(ARCHITECTURE_arm64)
#include <adrenotools/driver.h>
#endif
#endif

#include <string>
#include <utility>
#include <vector>

#include "common/literals.h"
#include "common/logging.h"
#include "common/scope_exit.h"
#include "common/settings.h"
#include "common/thermal_governor.h"
#include "video_core/renderer_vulkan/renderer_vulkan.h"
#include "video_core/renderer_vulkan/vk_turbo_mode.h"
#include "video_core/host_shaders/vulkan_turbo_mode_comp_spv.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"

namespace Vulkan {

using namespace Common::Literals;

TurboMode::TurboMode(const vk::Instance& instance, const vk::InstanceDispatch& dld) {
    m_last_submission_ns.store(
        std::chrono::steady_clock::now().time_since_epoch().count(), std::memory_order_relaxed);
    m_thread = std::jthread([this, &instance, &dld](auto stop_token) {
        Run(stop_token, instance, dld);
    });
}

TurboMode::~TurboMode() {
    m_thread.request_stop();
    m_submission_cv.notify_all();
#if defined(__ANDROID__) && defined(ARCHITECTURE_arm64)
    adrenotools_set_turbo(false);
#endif
}

void TurboMode::QueueSubmitted() {
    m_last_submission_ns.store(
        std::chrono::steady_clock::now().time_since_epoch().count(), std::memory_order_relaxed);
    if (m_timer_released_on_pause.load(std::memory_order_acquire) &&
        m_timer_released_on_pause.exchange(false, std::memory_order_acq_rel)) {
        {
            std::scoped_lock lk{m_submission_lock};
            m_resume_requested.store(true, std::memory_order_release);
        }
        m_submission_cv.notify_one();
    }
}

void TurboMode::Run(std::stop_token stop_token, const vk::Instance& instance,
                    const vk::InstanceDispatch& dld) {
    auto should_suppress_turbo = []() noexcept {
        auto& governor = Common::ThermalGovernor::Instance();
        governor.Poll();
        return Settings::values.eco_thermal_mode.GetValue() ||
               Settings::values.eco_frame_pacing.GetValue() ||
               governor.Level() >= Common::ThermalLevel::Light;
    };
    const bool eco_mode = should_suppress_turbo();
#ifdef _WIN32
    class ScopedTimerPeriod {
    public:
        ScopedTimerPeriod() noexcept = default;
        ~ScopedTimerPeriod() noexcept {
            Release();
        }
        void Acquire() noexcept {
            if (!active) {
                active = (timeBeginPeriod(1) == TIMERR_NOERROR);
            }
        }
        void Release() noexcept {
            if (active) {
                timeEndPeriod(1);
                active = false;
            }
        }
        [[nodiscard]] bool IsActive() const noexcept {
            return active;
        }
        ScopedTimerPeriod(const ScopedTimerPeriod&) = delete;
        ScopedTimerPeriod& operator=(const ScopedTimerPeriod&) = delete;

    private:
        bool active{false};
    };

    ScopedTimerPeriod timer_period;
    timer_period.Acquire();
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED);
    bool priority_elevated = false;
    if (!eco_mode) {
        SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
        priority_elevated = true;

        PROCESS_POWER_THROTTLING_STATE throttling{};
        throttling.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
        throttling.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED |
                                 PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
        throttling.StateMask = 0;
        SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &throttling,
                              sizeof(throttling));

        LOG_INFO(Render_Vulkan, "STORM Turbo Mode enabled: Desktop GPU clock keep-alive and unthrottled scheduling active");
    } else {
        LOG_INFO(Render_Vulkan, "STORM Eco/Thermal Guard active: 1ms frame timer enabled, process priority elevation skipped");
    }
    SCOPE_EXIT {
        timer_period.Release();
        SetPriorityClass(GetCurrentProcess(), NORMAL_PRIORITY_CLASS);
        SetThreadExecutionState(ES_CONTINUOUS);
    };
#elif defined(__ANDROID__)
    std::vector<std::pair<const char*, std::string>> saved_sysfs_nodes;
    auto write_node = [](const char* path, const char* val) {
        int fd = open(path, O_WRONLY);
        if (fd >= 0) {
            (void)write(fd, val, std::strlen(val));
            close(fd);
        }
    };
    auto read_node = [](const char* path) -> std::string {
        int fd = open(path, O_RDONLY);
        if (fd < 0) {
            return {};
        }
        char buf[128]{};
        const ssize_t n = read(fd, buf, sizeof(buf) - 1);
        close(fd);
        return n > 0 ? std::string(buf, static_cast<size_t>(n)) : std::string{};
    };

    if (!eco_mode) {
#if defined(ARCHITECTURE_arm64)
        adrenotools_set_turbo(true);
#endif
        static const char* const gpu_perf_nodes[] = {
            "/sys/devices/platform/mali.0/power_policy",
            "/sys/devices/platform/13000000.mali/power_policy",
            "/sys/devices/platform/13040000.mali/power_policy",
            "/sys/class/devfreq/13000000.mali/governor",
            "/sys/class/devfreq/13040000.mali/governor",
            "/sys/class/devfreq/mali.0/governor",
            "/sys/class/kgsl/kgsl-3d0/force_clk_on",
            "/sys/class/kgsl/kgsl-3d0/force_bus_on",
            "/sys/class/kgsl/kgsl-3d0/force_rail_on",
            "/sys/class/kgsl/kgsl-3d0/max_pwrlevel",
        };
        for (const auto* node : gpu_perf_nodes) {
            std::string prev = read_node(node);
            if (!prev.empty()) {
                saved_sysfs_nodes.emplace_back(node, std::move(prev));
            }
            if (std::strstr(node, "governor")) {
                write_node(node, "performance\n");
            } else if (std::strstr(node, "power_policy")) {
                write_node(node, "always_on\n");
            } else {
                write_node(node, "1\n");
            }
        }
        LOG_INFO(Render_Vulkan, "STORM Turbo Mode enabled: Mobile GPU turbo active (with clean sysfs rollback)");
    } else {
        LOG_INFO(Render_Vulkan, "STORM Eco Thermal Mode active: skipping Android GPU turbo overrides to reduce heat/battery draw");
    }
    SCOPE_EXIT {
#if defined(ARCHITECTURE_arm64)
        adrenotools_set_turbo(false);
#endif
        for (const auto& [path, orig_val] : saved_sysfs_nodes) {
            write_node(path, orig_val.c_str());
        }
    };
#endif

#if defined(__linux__) && !defined(__ANDROID__)
    // Linux Handheld PC (ROG Ally AMD RDNA3, Steam Deck, Legion Go):
    // Keep a lightweight Vulkan auxiliary command queue alive to prevent aggressive RDNA3/Arc
    // power-saving downclocks (800 MHz drop) between CPU-limited frames.
    if (!eco_mode) try {
        Device turbo_device = CreateDevice(instance, dld, VK_NULL_HANDLE);
        MemoryAllocator alloc(turbo_device);

        const VkBufferCreateInfo buffer_ci{
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .size = 64,
            .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .queueFamilyIndexCount = 0,
            .pQueueFamilyIndices = nullptr,
        };
        vk::Buffer dummy_buffer = alloc.CreateBuffer(buffer_ci, MemoryUsage::DeviceLocal);

        const VkCommandPoolCreateInfo pool_ci{
            .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
            .pNext = nullptr,
            .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
            .queueFamilyIndex = turbo_device.GetGraphicsFamily(),
        };
        vk::CommandPool cmd_pool = turbo_device.GetLogical().CreateCommandPool(pool_ci);
        auto cmd_bufs = cmd_pool.Allocate(1);
        vk::CommandBuffer cmd_buf{cmd_bufs[0], turbo_device.GetDispatchLoader()};

        const VkFenceCreateInfo fence_ci{
            .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
        };
        vk::Fence fence = turbo_device.GetLogical().CreateFence(fence_ci);

        while (!stop_token.stop_requested()) {
            const auto now_ns = std::chrono::steady_clock::now().time_since_epoch().count();
            const auto last_ns = m_last_submission_ns.load(std::memory_order_relaxed);
            // Only keep GPU clocked up while actively submitting frames (avoid idle/paused burn).
            const auto elapsed_ns = now_ns - last_ns;
            if (elapsed_ns >= 45'000'000LL && elapsed_ns < 2'000'000'000LL) {
                cmd_buf.Begin({
                    .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                    .pNext = nullptr,
                    .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
                    .pInheritanceInfo = nullptr,
                });
                cmd_buf.FillBuffer(*dummy_buffer, 0, 64, 0);
                cmd_buf.End();

                const VkCommandBuffer raw_cmd = *cmd_buf;
                const VkSubmitInfo submit_info{
                    .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                    .pNext = nullptr,
                    .waitSemaphoreCount = 0,
                    .pWaitSemaphores = nullptr,
                    .pWaitDstStageMask = nullptr,
                    .commandBufferCount = 1,
                    .pCommandBuffers = &raw_cmd,
                    .signalSemaphoreCount = 0,
                    .pSignalSemaphores = nullptr,
                };
                turbo_device.GetGraphicsQueue().Submit(submit_info, *fence);
                fence.Wait();
                fence.Reset();
                m_last_submission_ns.store(now_ns, std::memory_order_relaxed);
            }

            std::unique_lock lk{m_submission_lock};
            m_submission_cv.wait_for(lk, stop_token, std::chrono::milliseconds{45}, [&] {
                return stop_token.stop_requested();
            });
        }
        return;
    } catch (const std::exception& e) {
        LOG_WARNING(Render_Vulkan, "Auxiliary TurboMode Vulkan keep-alive unavailable ({}), continuing with OS priority boost", e.what());
    } catch (...) {
        LOG_WARNING(Render_Vulkan, "Auxiliary TurboMode Vulkan keep-alive unavailable, continuing with OS priority boost");
    }
#endif

#if defined(__ANDROID__)
    bool turbo_currently_enabled = !eco_mode;
    auto read_max_thermal_celsius = []() -> int {
        static const char* const thermal_nodes[] = {
            "/sys/class/kgsl/kgsl-3d0/temp",
            "/sys/class/power_supply/battery/temp",
            "/sys/class/thermal/thermal_zone0/temp",
            "/sys/class/thermal/thermal_zone1/temp",
            "/sys/class/thermal/thermal_zone2/temp",
            "/sys/class/thermal/thermal_zone3/temp",
            "/sys/class/thermal/thermal_zone4/temp",
            "/sys/class/thermal/thermal_zone5/temp",
            "/sys/class/thermal/thermal_zone6/temp",
            "/sys/class/thermal/thermal_zone7/temp",
        };
        int max_c = 0;
        char buf[32]{};
        for (const char* tpath : thermal_nodes) {
            int fd = open(tpath, O_RDONLY);
            if (fd >= 0) {
                ssize_t n = read(fd, buf, sizeof(buf) - 1);
                close(fd);
                if (n > 0) {
                    buf[n] = '\0';
                    int raw = std::atoi(buf);
                    int c = raw;
                    if (std::strstr(tpath, "battery") != nullptr) {
                        c = (raw > 1000) ? (raw / 1000) : (raw / 10);
                        if (c >= 43) {
                            max_c = std::max(max_c, 78);
                        }
                    } else {
                        if (raw > 1000) c = raw / 1000;
                        else if (raw > 200) c = raw / 10;
                        if (c > 0 && c < 125) {
                            max_c = std::max(max_c, c);
                        }
                    }
                }
            }
        }
        return max_c;
    };
#endif

    while (!stop_token.stop_requested()) {
        {
            std::unique_lock lk{m_submission_lock};
            m_submission_cv.wait_for(lk, stop_token, std::chrono::seconds{2}, [&] {
                return stop_token.stop_requested() ||
                       m_resume_requested.load(std::memory_order_acquire);
            });
            m_resume_requested.store(false, std::memory_order_release);
        }
#ifdef _WIN32
        if (!stop_token.stop_requested()) {
            const auto now_ns = std::chrono::steady_clock::now().time_since_epoch().count();
            const auto last_ns = m_last_submission_ns.load(std::memory_order_relaxed);
            // G-11: Pair timeEndPeriod(1) when paused/idle (>= 2s without GPU submissions)
            // to restore normal Windows timer resolution and reduce idle power draw.
            const bool is_paused_or_idle = (now_ns - last_ns) >= 2'000'000'000LL;
            const bool suppress_now = should_suppress_turbo();
            if (priority_elevated && (suppress_now || is_paused_or_idle)) {
                SetPriorityClass(GetCurrentProcess(), NORMAL_PRIORITY_CLASS);
                priority_elevated = false;
            } else if (!priority_elevated && !suppress_now && !is_paused_or_idle) {
                SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
                priority_elevated = true;
            }
            if (is_paused_or_idle && timer_period.IsActive()) {
                timer_period.Release();
                m_timer_released_on_pause.store(true, std::memory_order_release);
                SetThreadExecutionState(ES_CONTINUOUS);
            } else if (!is_paused_or_idle && !timer_period.IsActive()) {
                m_timer_released_on_pause.store(false, std::memory_order_release);
                timer_period.Acquire();
                SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED);
            }
        }
#endif
#if defined(__ANDROID__)
        if (!stop_token.stop_requested()) {
            const bool suppress_now = should_suppress_turbo();
            const int temp_c = read_max_thermal_celsius();
            if (turbo_currently_enabled && (suppress_now || temp_c >= 76)) {
#if defined(ARCHITECTURE_arm64)
                adrenotools_set_turbo(false);
#endif
                write_node("/sys/class/kgsl/kgsl-3d0/force_clk_on", "0\n");
                write_node("/sys/class/kgsl/kgsl-3d0/force_bus_on", "0\n");
                write_node("/sys/class/kgsl/kgsl-3d0/force_rail_on", "0\n");
                write_node("/sys/devices/platform/mali.0/power_policy", "coarse_demand\n");
                write_node("/sys/devices/platform/13000000.mali/power_policy", "coarse_demand\n");
                write_node("/sys/devices/platform/13040000.mali/power_policy", "coarse_demand\n");
                write_node("/sys/class/devfreq/13000000.mali/governor", "simple_ondemand\n");
                write_node("/sys/class/devfreq/13040000.mali/governor", "simple_ondemand\n");
                write_node("/sys/class/devfreq/mali.0/governor", "simple_ondemand\n");
                turbo_currently_enabled = false;
                LOG_INFO(Render_Vulkan,
                         "STORM Thermal/Eco Guard: Mobile GPU turbo stepped down (temp={}C, suppress={})",
                         temp_c, suppress_now);
            } else if (!turbo_currently_enabled && !suppress_now && (temp_c == 0 || temp_c <= 62)) {
#if defined(ARCHITECTURE_arm64)
                adrenotools_set_turbo(true);
#endif
                write_node("/sys/devices/platform/mali.0/power_policy", "always_on\n");
                write_node("/sys/devices/platform/13000000.mali/power_policy", "always_on\n");
                write_node("/sys/devices/platform/13040000.mali/power_policy", "always_on\n");
                write_node("/sys/class/devfreq/13000000.mali/governor", "performance\n");
                write_node("/sys/class/devfreq/13040000.mali/governor", "performance\n");
                write_node("/sys/class/devfreq/mali.0/governor", "performance\n");
                turbo_currently_enabled = true;
            }
        }
#endif
    }
}

} // namespace Vulkan
