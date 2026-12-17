// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <initializer_list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <fmt/format.h>

#include "common/logging.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/core_timing.h"
#include "core/hle/kernel/k_event.h"
#include "core/hle/service/ipc_helpers.h"
#include "core/hle/service/kernel_helpers.h"
#include "core/hle/service/service.h"
#include "core/hle/service/vi/conductor.h"

namespace Service {

inline void ExtTipcReplyWords(HLERequestContext& ctx, std::span<const u32> words) {
    IPC::ResponseBuilder rb{ctx, static_cast<u32>(2 + words.size())};
    rb.PushRaw<u32>(ResultSuccess.raw);
    for (const u32 w : words) {
        rb.Push<u32>(w);
    }
}

inline void ExtTipcReplyWords(HLERequestContext& ctx, std::initializer_list<u32> words) {
    ExtTipcReplyWords(ctx, std::span<const u32>{words.begin(), words.size()});
}

inline size_t ExtTipcDataOffset(const u32* cmd_buf) {
    if ((cmd_buf[1] & 0x80000000) == 0) {
        return 2;
    }
    const u32 desc = cmd_buf[2];
    return 3 + ((desc & 1) ? 2 : 0) + ((desc >> 1) & 0xF) + ((desc >> 5) & 0xF);
}

// ============================================================================
// S2-HLE-40: GameChat graphics session (nn::chat::gsv)
// ============================================================================
class INx2ChatGsvSession final : public ServiceFramework<INx2ChatGsvSession> {
public:
    explicit INx2ChatGsvSession(Core::System& system_)
        : ServiceFramework{system_, "nx2:chat:gsv"}, m_context{system_, "nx2:chat:gsv"} {
        RegisterHandlersTipc({
            {1, &INx2ChatGsvSession::GetEventId, "GetEventId"},
            {11, &INx2ChatGsvSession::GetEvent, "GetEvent"},
            {21, &INx2ChatGsvSession::StubZero, "Unknown21"},
            {103, &INx2ChatGsvSession::OpenVirtualDisplay, "OpenVirtualDisplay"},
            {104, &INx2ChatGsvSession::CloseVirtualDisplay, "CloseVirtualDisplay"},
            {105, &INx2ChatGsvSession::SetLayoutMode, "SetLayoutMode"},
            {106, &INx2ChatGsvSession::GetLayoutMode, "GetLayoutMode"},
            {121, &INx2ChatGsvSession::QueryChatGsvState, "QueryChatGsvState"},
        });
    }

    ~INx2ChatGsvSession() override {
        for (auto& [id, event] : m_events) {
            m_context.CloseEvent(event);
        }
    }

private:
    void SignalAllEvents() {
        for (auto& [id, event] : m_events) {
            if (event != nullptr) {
                event->Signal(system.Kernel());
            }
        }
    }

    void GetEventId(HLERequestContext& ctx) {
        const u32 id = m_next_event_id++ & 0x3FFU;
        LOG_DEBUG(Service, "nx2:chat:gsv TIPC 1 -> event id {}", id);
        ExtTipcReplyWords(ctx, {id});
    }

    void GetEvent(HLERequestContext& ctx) {
        const u32 id = ctx.CommandBuffer()[2] & 0x3FFU;
        auto*& event = m_events[id];
        if (event == nullptr) {
            event = m_context.CreateEvent(fmt::format("nx2:chat:gsv:Event{}", id));
            event->Signal(system.Kernel());
        }
        LOG_DEBUG(Service, "nx2:chat:gsv TIPC 11 id={}", id);
        IPC::ResponseBuilder rb{ctx, 2, 1, 0};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, event->GetReadableEvent());
    }

    void OpenVirtualDisplay(HLERequestContext& ctx) {
        const auto* w = ctx.CommandBuffer();
        const size_t data = ExtTipcDataOffset(w);
        const u32 arg_w = w[data];
        const u32 arg_h = w[data + 1];
        if (arg_w >= 160 && arg_w <= 3840 && arg_h >= 120 && arg_h <= 2160) {
            m_display_width = arg_w;
            m_display_height = arg_h;
        }
        m_virtual_display_open = true;
        SignalAllEvents();
        LOG_INFO(Service, "nx2:chat:gsv OpenVirtualDisplay {}x{}", m_display_width,
                 m_display_height);
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void CloseVirtualDisplay(HLERequestContext& ctx) {
        m_virtual_display_open = false;
        SignalAllEvents();
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void SetLayoutMode(HLERequestContext& ctx) {
        const auto* w = ctx.CommandBuffer();
        m_layout_mode = w[ExtTipcDataOffset(w)];
        SignalAllEvents();
        ExtTipcReplyWords(ctx, {});
    }

    void GetLayoutMode(HLERequestContext& ctx) {
        ExtTipcReplyWords(ctx, {m_layout_mode});
    }

    void StubZero(HLERequestContext& ctx) {
        ExtTipcReplyWords(ctx, {0});
    }

    void QueryChatGsvState(HLERequestContext& ctx) {
        ExtTipcReplyWords(ctx, {m_virtual_display_open ? 1U : 0U, m_member_count, m_audio_route,
                                m_layout_mode});
    }

    KernelHelpers::ServiceContext m_context;
    std::map<u32, Kernel::KEvent*> m_events;
    u32 m_next_event_id{0};
    bool m_virtual_display_open{false};
    u32 m_display_width{1280};
    u32 m_display_height{720};
    u32 m_layout_mode{0};
    u32 m_member_count{1};
    u32 m_audio_route{1};
};

// ============================================================================
// S2-HLE-38: Switch 2 Camera session (nn::camera::sdk) with frame ring
// ============================================================================
class INx2CameraSession final : public ServiceFramework<INx2CameraSession> {
public:
    enum class FrameFormat : u32 {
        Rgb24 = 1,
        Rgba32 = 2,
        Nv12 = 3,
    };

    struct FrameEntry {
        u32 width{};
        u32 height{};
        FrameFormat format{FrameFormat::Nv12};
        u64 sequence{};
        std::vector<u8> bytes{};
    };

    explicit INx2CameraSession(Core::System& system_)
        : ServiceFramework{system_, "nx2:camera"}, m_context{system_, "nx2:camera"} {
        static const FunctionInfo functions[] = {
            {3, &INx2CameraSession::OpenCamera, "OpenCamera"},
            {4, &INx2CameraSession::CloseCamera, "CloseCamera"},
            {10, &INx2CameraSession::StartCapture, "StartCapture"},
            {11, &INx2CameraSession::StopCapture, "StopCapture"},
            {21, &INx2CameraSession::GetCameraEvent, "GetCameraEvent"},
            {22, &INx2CameraSession::GetLatestFrameInfo, "GetLatestFrameInfo"},
            {23, &INx2CameraSession::ReadCapturedFrame, "ReadCapturedFrame"},
            {29, &INx2CameraSession::CheckImagePreference, "CheckImagePreference"},
        };
        RegisterHandlers(functions);
        m_event = m_context.CreateEvent("nx2:camera:Event");
        m_producer_state->event = m_event;
    }

    ~INx2CameraSession() override {
        {
            std::scoped_lock lk{m_producer_state->mutex};
            m_producer_state->alive = false;
            m_producer_state->capturing = false;
            m_producer_state->event = nullptr;
        }
        if (m_capture_timer) {
            system.CoreTiming().UnscheduleEvent(m_capture_timer,
                                                Core::Timing::UnscheduleEventType::NoWait);
        }
        m_context.CloseEvent(m_event);
    }

private:
    struct ProducerState {
        std::mutex mutex{};
        bool alive{true};
        bool capturing{false};
        u32 width{1280};
        u32 height{720};
        FrameFormat format{FrameFormat::Nv12};
        u64 sequence{0};
        std::deque<FrameEntry> ring{};
        Kernel::KEvent* event{};
    };

    static std::size_t FrameByteSize(u32 w, u32 h, FrameFormat fmt) {
        const std::size_t px = static_cast<std::size_t>(w) * h;
        switch (fmt) {
        case FrameFormat::Rgb24:
            return px * 3;
        case FrameFormat::Rgba32:
            return px * 4;
        case FrameFormat::Nv12:
        default:
            return px + px / 2;
        }
    }

    static void ProduceFrameLocked(ProducerState& st) {
        constexpr std::size_t MaxRing = 4;
        FrameEntry f{};
        f.width = st.width;
        f.height = st.height;
        f.format = st.format;
        f.sequence = ++st.sequence;
        const std::size_t bytes = FrameByteSize(f.width, f.height, f.format);
        f.bytes.resize(bytes);
        if (f.format == FrameFormat::Nv12) {
            const std::size_t y_size = static_cast<std::size_t>(f.width) * f.height;
            std::fill_n(f.bytes.begin(), y_size, static_cast<u8>(80 + (f.sequence * 4) % 96));
            std::fill_n(f.bytes.begin() + static_cast<std::ptrdiff_t>(y_size), bytes - y_size,
                        u8{128});
        } else {
            const std::size_t bpp = f.format == FrameFormat::Rgba32 ? 4 : 3;
            for (std::size_t i = 0; i + bpp <= bytes; i += bpp) {
                f.bytes[i + 0] = static_cast<u8>(64 + (f.sequence * 5) % 128);
                f.bytes[i + 1] = 128;
                f.bytes[i + 2] = 192;
                if (bpp == 4) {
                    f.bytes[i + 3] = 255;
                }
            }
        }
        if (st.ring.size() >= MaxRing) {
            st.ring.pop_front();
        }
        st.ring.push_back(std::move(f));
    }

    void EnsureCaptureTimerStarted() {
        {
            std::scoped_lock lk{m_producer_state->mutex};
            m_producer_state->capturing = true;
            if (m_producer_state->ring.empty()) {
                ProduceFrameLocked(*m_producer_state);
            }
            if (m_producer_state->event != nullptr) {
                m_producer_state->event->Signal(system.Kernel());
            }
        }
        if (!m_capture_timer) {
            m_capture_timer = Core::Timing::CreateEvent(
                "nx2:camera:Capture",
                [state = m_producer_state, &kernel = system.Kernel()](
                    s64, std::chrono::nanoseconds) -> std::optional<std::chrono::nanoseconds> {
                    std::scoped_lock lk{state->mutex};
                    if (!state->alive || !state->capturing) {
                        return std::nullopt;
                    }
                    ProduceFrameLocked(*state);
                    if (state->event != nullptr) {
                        state->event->Signal(kernel);
                    }
                    return std::chrono::nanoseconds{33'333'333};
                });
            constexpr auto FramePeriod = std::chrono::nanoseconds{33'333'333};
            system.CoreTiming().ScheduleLoopingEvent(FramePeriod, FramePeriod, m_capture_timer);
        }
    }

    void OpenCamera(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const auto name = rp.PopRaw<std::array<char, 16>>();
        const std::string_view name_view{name.data(), name.size()};
        const u64 camera_id = m_next_camera_id++;
        m_open_cameras.insert(camera_id);
        LOG_INFO(Service, "nx2:camera 3 OpenCamera name={} -> id {}",
                 name_view.substr(0, name_view.find('\0')), camera_id);
        IPC::ResponseBuilder rb{ctx, 4};
        rb.Push(ResultSuccess);
        rb.Push<u64>(camera_id);
    }

    void CloseCamera(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u64 camera_id = rp.Pop<u64>();
        m_open_cameras.erase(camera_id);
        if (m_open_cameras.empty()) {
            std::scoped_lock lk{m_producer_state->mutex};
            m_producer_state->capturing = false;
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void StartCapture(HLERequestContext& ctx) {
        (void)ctx.CommandBuffer();
        EnsureCaptureTimerStarted();
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void StopCapture(HLERequestContext& ctx) {
        {
            std::scoped_lock lk{m_producer_state->mutex};
            m_producer_state->capturing = false;
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void GetCameraEvent(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u64 id = rp.Pop<u64>();
        EnsureCaptureTimerStarted();
        LOG_DEBUG(Service, "nx2:camera 21 GetCameraEvent id={}", id);
        IPC::ResponseBuilder rb{ctx, 2, 1};
        rb.Push(ResultSuccess);
        rb.PushCopyObjects(ctx, m_event->GetReadableEvent());
    }

    void GetLatestFrameInfo(HLERequestContext& ctx) {
        std::scoped_lock lk{m_producer_state->mutex};
        if (m_producer_state->ring.empty()) {
            ProduceFrameLocked(*m_producer_state);
        }
        const auto& latest = m_producer_state->ring.back();
        IPC::ResponseBuilder rb{ctx, 7};
        rb.Push(ResultSuccess);
        rb.Push<u64>(latest.sequence);
        rb.Push<u32>(latest.width);
        rb.Push<u32>(latest.height);
        rb.Push<u32>(static_cast<u32>(latest.bytes.size()));
    }

    void ReadCapturedFrame(HLERequestContext& ctx) {
        FrameEntry frame{};
        {
            std::scoped_lock lk{m_producer_state->mutex};
            if (m_producer_state->ring.empty()) {
                ProduceFrameLocked(*m_producer_state);
            }
            frame = m_producer_state->ring.front();
            if (m_producer_state->ring.size() > 1) {
                m_producer_state->ring.pop_front();
            }
        }
        const std::size_t out_cap = ctx.GetWriteBufferSize(0);
        const std::size_t to_copy = (std::min)(out_cap, frame.bytes.size());
        if (to_copy > 0) {
            ctx.WriteBuffer(frame.bytes.data(), to_copy);
        }
        IPC::ResponseBuilder rb{ctx, 4};
        rb.Push(ResultSuccess);
        rb.Push<u64>(frame.sequence);
    }

    void CheckImagePreference(HLERequestContext& ctx) {
        const auto* w = ctx.CommandBuffer();
        const u32 packed_dim = w[10];
        const u32 cand_w = (packed_dim & 0xFFFFU) + 1;
        const u32 cand_h = (packed_dim >> 16) + 1;
        if (cand_w >= 160 && cand_w <= 1920 && cand_h >= 120 && cand_h <= 1080) {
            std::scoped_lock lk{m_producer_state->mutex};
            m_producer_state->width = cand_w;
            m_producer_state->height = cand_h;
            m_producer_state->format = w[14] == 1 ? FrameFormat::Rgba32 : FrameFormat::Nv12;
        }
        if (!m_logged_29) {
            m_logged_29 = true;
            LOG_INFO(Service, "nx2:camera 29 CheckImagePreference [8]={:#x} {}x{}",
                     w[8], m_producer_state->width, m_producer_state->height);
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    KernelHelpers::ServiceContext m_context;
    Kernel::KEvent* m_event{};
    std::shared_ptr<ProducerState> m_producer_state{std::make_shared<ProducerState>()};
    std::shared_ptr<Core::Timing::EventType> m_capture_timer;
    std::set<u64> m_open_cameras{};
    u64 m_next_camera_id{1};
    bool m_logged_29{false};
};

// ============================================================================
// S2-HLE-15, 16, 17: VI2 dynamic display state, crop parser & capability queries
// ============================================================================
struct Nx2Vi2CropRect {
    u32 x{};
    u32 y{};
    u32 width{};
    u32 height{};
};

struct Nx2Vi2State {
    bool has_layer_crop{false};
    Nx2Vi2CropRect layer_crop{};
    u32 scaling_mode{0};
    u32 vrr_enabled{0};
    u32 color_space{0};
    u32 hdr_eotf{0};
    u32 refresh_hz_override{0};
    bool layer_visible{true};
    u32 layer_z{0};
    bool display_powered{true};
};

inline u32 Nx2Vi2ResolveRefreshRateHz(const Nx2Vi2State& state) {
    if (const char* text = Settings::GetDebugOverride("EDEN_NX2_VSYNC_HZ")) {
        const long long hz = std::strtoll(text, nullptr, 10);
        if (hz >= 30 && hz <= 240) {
            return static_cast<u32>(hz);
        }
    }
    const u32 cfg_hz = Settings::values.nx2_vsync_hz.GetValue();
    if (cfg_hz >= 30 && cfg_hz <= 240) {
        return cfg_hz;
    }
    if (state.refresh_hz_override >= 30 && state.refresh_hz_override <= 240) {
        return state.refresh_hz_override;
    }
    return static_cast<u32>(VI::Conductor::GetActiveRefreshRateHz());
}

inline u32 Nx2Vi2IsVrrSupported(u32 refresh_hz) {
    return (refresh_hz >= 120 || !Settings::IsDockedMode()) ? 1U : 0U;
}

inline u64 Nx2Vi2ResolveMaxResolutionMode() {
    std::string mode_str;
    if (const char* forced = Settings::GetDebugOverride("EDEN_VI2_MAX_RESOLUTION_MODE")) {
        mode_str = forced;
    } else {
        mode_str = Settings::values.nx2_vi2_max_resolution_mode.GetValue();
    }
    if (!mode_str.empty()) {
        if (mode_str == "4k" || mode_str == "2160p") return 8;
        if (mode_str == "1440p") return 4;
        if (mode_str == "1080p") return 2;
        if (mode_str == "720p") return 1;
        return std::strtoull(mode_str.c_str(), nullptr, 0);
    }
    return Settings::IsDockedMode() ? 4 : 2;
}

inline std::pair<u32, u32> Nx2Vi2ResolveDisplaySize(u64 mode) {
    if (!Settings::IsDockedMode()) {
        return {1920, 1080};
    }
    switch (mode) {
    case 8:
        return {3840, 2160};
    case 4:
        return {2560, 1440};
    case 2:
        return {1920, 1080};
    case 1:
        return {1280, 720};
    default:
        return {2560, 1440};
    }
}

inline void Nx2Vi2ResolveHdrStatus(u32& out_format, u32& out_peak_nits) {
    if (Settings::values.enable_hdr10.GetValue()) {
        out_format = 2; // HDR10
        out_peak_nits = Settings::IsDockedMode() ? 1000U : 400U;
    } else {
        out_format = 1; // SDR
        out_peak_nits = 0U;
    }
}

inline bool Nx2Vi2TryTrackPresentCrop(const u32* w, Nx2Vi2State& state) {
    // Words 8..11 may carry an explicit (left, top, right, bottom) or (x, y, width, height) crop.
    const u32 a = w[8];
    const u32 b = w[9];
    const u32 c = w[10];
    const u32 d = w[11];
    if (a < c && b < d && c <= 3840 && d <= 2160 && (c - a) >= 320 && (d - b) >= 240) {
        state.layer_crop = {.x = a, .y = b, .width = c - a, .height = d - b};
        state.has_layer_crop = true;
        return true;
    }
    return false;
}

inline std::array<u32, 4> Nx2Vi2HandleQueryOrConfig(u32 cmd, const u32* w, Nx2Vi2State& state) {
    static std::mutex log_mutex;
    static std::set<u32> logged_cmds;
    {
        std::scoped_lock lk{log_mutex};
        if (logged_cmds.insert(cmd).second) {
            LOG_DEBUG(Service, "nx2:vi2 TIPC {} first-call [2]={:#x} [3]={:#x} [4]={:#x} [5]={:#x}",
                      cmd, w[2], w[3], w[4], w[5]);
        }
    }
    (void)state;
    // Undocumented Switch 2 vi2 TIPC commands expect zeroed success replies (matching 20.0.1 ABI);
    // returning guessed non-zero words corrupts client state (e.g. PresentClientBuffer slot=3840).
    return {0, 0, 0, 0};
}

} // namespace Service
