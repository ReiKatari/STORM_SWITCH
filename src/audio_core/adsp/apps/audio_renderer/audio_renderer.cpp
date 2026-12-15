// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <chrono>

#include "audio_core/adsp/apps/audio_renderer/audio_renderer.h"
#include "audio_core/audio_core.h"
#include "audio_core/common/common.h"
#include "audio_core/sink/sink.h"
#include "common/cpu_features.h"
#include "common/logging.h"
#include "common/settings.h"
#include "common/thread.h"
#include "core/core.h"
#include "core/core_timing.h"
#include "core/hardware_properties.h"

namespace AudioCore::ADSP::AudioRenderer {

namespace {
// 0.12 seconds in Switch 1 CNTFREQ ticks (2,304,000 / 19,200,000).
constexpr u64 MaxProcessTimeTicks{2'304'000ULL};
constexpr u64 UsPerSecond{1'000'000ULL};

[[nodiscard]] u64 GuestTicksToUs(u64 ticks, u64 cntfrq) noexcept {
    const u64 freq{cntfrq != 0 ? cntfrq : Core::Hardware::CNTFREQ};
    return (ticks / freq) * UsPerSecond + ((ticks % freq) * UsPerSecond) / freq;
}
} // namespace

AudioRenderer::AudioRenderer(Core::System& system_, Sink::Sink& sink_)
    : system{system_}, sink{sink_} {}

AudioRenderer::~AudioRenderer() {
    Stop();
}

void AudioRenderer::Start() {
    CreateSinkStreams();

    mailbox.Initialize(AppMailboxId::AudioRenderer);

    main_thread = std::jthread([this](std::stop_token stop_token) { Main(stop_token); });

    mailbox.Send(Direction::DSP, Message::InitializeOK);
    if (mailbox.Receive(Direction::Host) != Message::InitializeOK) {
        LOG_ERROR(Service_Audio, "Host Audio Renderer -- Failed to receive shutdown "
                                 "message response from ADSP!");
        return;
    }
    running = true;
}

void AudioRenderer::Stop() {
    if (!running) {
        return;
    }

    mailbox.Send(Direction::DSP, Message::Shutdown);
    if (mailbox.Receive(Direction::Host) != Message::Shutdown) {
        LOG_ERROR(Service_Audio, "Host Audio Renderer -- Failed to receive shutdown "
                                 "message response from ADSP!");
    }
    main_thread.request_stop();
    main_thread.join();

    for (auto& stream : streams) {
        if (stream) {
            stream->Stop();
            sink.CloseStream(stream);
            stream = nullptr;
        }
    }
    running = false;
}

void AudioRenderer::Signal() {
    signalled_tick = system.CoreTiming().GetGlobalTimeNs().count();
    Send(Direction::DSP, Message::Render);
}

void AudioRenderer::Wait() {
    auto msg = Receive(Direction::Host);
    if (msg != Message::RenderResponse) {
        LOG_ERROR(Service_Audio,
                  "Did not receive the expected render response from the AudioRenderer! Expected "
                  "{}, got {}",
                  Message::RenderResponse, msg);
    }
    PostDSPClearCommandBuffer();
}

void AudioRenderer::Send(Direction dir, u32 message) {
    mailbox.Send(dir, std::move(message));
}

u32 AudioRenderer::Receive(Direction dir) {
    return mailbox.Receive(dir);
}

void AudioRenderer::SetCommandBuffer(s32 session_id, CpuAddr buffer, u64 size, u64 time_limit,
                                     u64 applet_resource_user_id, Kernel::KProcess* process,
                                     bool reset) noexcept {
    command_buffers[session_id].buffer = buffer;
    command_buffers[session_id].size = size;
    command_buffers[session_id].time_limit = time_limit;
    command_buffers[session_id].applet_resource_user_id = applet_resource_user_id;
    command_buffers[session_id].process = process;
    command_buffers[session_id].reset_buffer = reset;
}

void AudioRenderer::PostDSPClearCommandBuffer() noexcept {
    for (auto& buffer : command_buffers) {
        buffer.buffer = 0;
        buffer.size = 0;
        buffer.reset_buffer = false;
    }
}

u32 AudioRenderer::GetRemainCommandCount(s32 session_id) const noexcept {
    return command_buffers[session_id].remaining_command_count;
}

void AudioRenderer::ClearRemainCommandCount(s32 session_id) noexcept {
    if (session_id >= 0 && static_cast<size_t>(session_id) < command_buffers.size()) {
        command_buffers[session_id].remaining_command_count = 0;
        command_buffers[session_id].reset_buffer = true;
        command_buffers[session_id].buffer = 0;
        command_buffers[session_id].size = 0;
        if (streams[session_id]) {
            streams[session_id]->ClearQueue();
        }
    }
}

void AudioRenderer::ClearAllRemainCommandCounts() noexcept {
    for (auto& buffer : command_buffers) {
        buffer.remaining_command_count = 0;
        buffer.reset_buffer = true;
        buffer.buffer = 0;
        buffer.size = 0;
    }
    for (auto* stream : streams) {
        if (stream) {
            stream->ClearQueue();
        }
    }
}

u64 AudioRenderer::GetRenderingStartTick(s32 session_id) const noexcept {
    return (1000 * command_buffers[session_id].render_time_taken_us) + signalled_tick;
}

void AudioRenderer::CreateSinkStreams() {
    u32 channels{sink.GetDeviceChannels()};
    for (u32 i = 0; i < MaxRendererSessions; i++) {
        std::string name{fmt::format("ADSP_RenderStream-{}", i)};
        streams[i] =
            sink.AcquireSinkStream(system, channels, name, ::AudioCore::Sink::StreamType::Render);
#ifdef __ANDROID__
        streams[i]->SetRingSize(Settings::IsCurrentProgramSwitch2() ? 16 : 8);
#else
        streams[i]->SetRingSize(Settings::IsCurrentProgramSwitch2() ? 12 : 8);
#endif
    }
}

void AudioRenderer::Main(std::stop_token stop_token) {
    Common::SetCurrentThreadName("DSP_AudioRenderer_Main");
    Common::SetCurrentThreadPriority(Common::ThreadPriority::High);

    // TODO: Create buffer map/unmap thread + mailbox
    // TODO: Create gMix devices, initialize them here

    if (mailbox.Receive(Direction::DSP) != Message::InitializeOK) {
        LOG_ERROR(Service_Audio, "ADSP Audio Renderer -- Failed to receive initialize message from host!");
        return;
    }

    mailbox.Send(Direction::Host, Message::InitializeOK);

    while (!stop_token.stop_requested()) {
        auto msg{mailbox.Receive(Direction::DSP)};
        switch (msg) {
        case Message::Shutdown:
            mailbox.Send(Direction::Host, Message::Shutdown);
            return;

        case Message::Render: {
            if (system.IsShuttingDown()) {
                mailbox.Send(Direction::Host, Message::RenderResponse);
                continue;
            }
            const u64 guest_cntfrq{Common::g_wall_clock.GetGuestCNTFRQ()};
            const u64 max_process_time_us{GuestTicksToUs(MaxProcessTimeTicks, guest_cntfrq)};
            std::array<bool, MaxRendererSessions> buffers_reset{};
            std::array<u64, MaxRendererSessions> render_times_taken_us{};
            const auto start_time_us{system.CoreTiming().GetGlobalTimeUs().count()};
            bool waited_free_space = false;

            for (u32 index = 0; index < MaxRendererSessions; index++) {
                auto& command_buffer{command_buffers[index]};
                auto& command_list_processor{command_list_processors[index]};

                // Check this buffer is valid, as it may not be used.
                if (command_buffer.buffer != 0) {
                    // If there are no remaining commands (from the previous list),
                    // this is a new command list, initialize it.
                    if (command_buffer.remaining_command_count == 0) {
                        command_list_processor.Initialize(system, *command_buffer.process,
                            command_buffer.buffer,
                            command_buffer.size, streams[index]);
                    }

                    if (command_buffer.reset_buffer && !buffers_reset[index]) {
                        streams[index]->ClearQueue();
                        buffers_reset[index] = true;
                    }

                    u64 max_time_us{max_process_time_us};
                    if (index == 1 && command_buffer.applet_resource_user_id ==
                                          command_buffers[0].applet_resource_user_id) {
                        max_time_us = render_times_taken_us[0] >= max_process_time_us
                                          ? 0ULL
                                          : max_process_time_us - render_times_taken_us[0];
                    }

                    const u64 buffer_time_limit_us{
                        GuestTicksToUs(command_buffer.time_limit, guest_cntfrq)};
                    max_time_us = (std::min)(buffer_time_limit_us, max_time_us);
                    command_list_processor.SetProcessTimeMax(max_time_us);

                    if (!waited_free_space) {
                        streams[index]->WaitFreeSpace(stop_token);
                        waited_free_space = true;
                    }

                    // Process the command list (Process returns elapsed duration in microseconds).
                    render_times_taken_us[index] = command_list_processor.Process(index);

                    const auto end_time_us{system.CoreTiming().GetGlobalTimeUs().count()};

                    command_buffer.remaining_command_count =
                        command_list_processor.GetRemainingCommandCount();
                    command_buffer.render_time_taken_us =
                        end_time_us > start_time_us ? static_cast<u64>(end_time_us - start_time_us)
                                                    : 0ULL;
                }
            }
            mailbox.Send(Direction::Host, Message::RenderResponse);
        } break;
        default:
            LOG_WARNING(Service_Audio, "ADSP AudioRenderer received an invalid message, msg={:02X}!", msg);
            break;
        }
    }
}

} // namespace AudioCore::ADSP::AudioRenderer
