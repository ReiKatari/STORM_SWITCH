// SPDX-FileCopyrightText: Copyright 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <string>

#include "audio_core/adsp/apps/audio_renderer/command_list_processor.h"
#include "audio_core/renderer/command/command_list_header.h"
#include "audio_core/renderer/command/commands.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/core_timing.h"
#include "core/hle/kernel/k_process.h"
#include "core/memory.h"

namespace AudioCore::ADSP::AudioRenderer {

void CommandListProcessor::Initialize(Core::System& system_, Kernel::KProcess& process,
                                      CpuAddr buffer, u64 size, Sink::SinkStream* stream_) {
    system = &system_;
    memory = &process.GetMemory();
    stream = stream_;
    header = reinterpret_cast<Renderer::CommandListHeader*>(buffer);
    commands = reinterpret_cast<u8*>(buffer + sizeof(Renderer::CommandListHeader));
    commands_buffer_size = size;
    command_count = header->command_count;
    sample_count = header->sample_count;
    target_sample_rate = header->sample_rate;
    mix_buffers = header->samples_buffer;
    buffer_count = header->buffer_count;
    processed_command_count = 0;
}

void CommandListProcessor::SetProcessTimeMax(const u64 time) {
    max_process_time = time;
}

u32 CommandListProcessor::GetRemainingCommandCount() const {
    return command_count - processed_command_count;
}

Sink::SinkStream* CommandListProcessor::GetOutputSinkStream() const {
    return stream;
}

u64 CommandListProcessor::Process(u32 session_id) {
    const auto start_time_{system->CoreTiming().GetGlobalTimeUs().count()};
    const u64 start_time_u64{start_time_ > 0 ? static_cast<u64>(start_time_) : 0ULL};
    const auto finish_timing = [this, start_time_]() -> u64 {
        const auto now_s64{system->CoreTiming().GetGlobalTimeUs().count()};
        end_time = now_s64 > 0 ? static_cast<u64>(now_s64) : 0ULL;
        return now_s64 > start_time_ ? static_cast<u64>(now_s64 - start_time_) : 0ULL;
    };

    if (header == nullptr || commands == nullptr ||
        commands_buffer_size < sizeof(Renderer::CommandListHeader)) {
        return finish_timing();
    }

    const auto command_buffer_end{CpuAddr(header) + commands_buffer_size};

    if (processed_command_count > 0) {
        current_processing_time +=
            start_time_u64 >= end_time ? (start_time_u64 - end_time) : 0ULL;
    } else {
        start_time = start_time_u64;
        current_processing_time = 0;
    }

    const bool should_dump = Settings::values.dump_audio_commands.GetValue();
    std::string dump;
    if (should_dump) {
        dump = fmt::format("\nSession {}\n", session_id);
    }

    for (u32 index = processed_command_count; index < command_count; index++) {
        if (CpuAddr(commands) + sizeof(Renderer::ICommand) > command_buffer_end) {
            LOG_ERROR(Service_Audio,
                      "Command header exceeded command buffer (session={} idx={}/{}, buffer size {:08X}, offset {:08X}); aborting command list",
                      session_id, index, command_count, commands_buffer_size,
                      CpuAddr(commands) - CpuAddr(header));
            processed_command_count = command_count;
            return finish_timing();
        }

        auto& command{*reinterpret_cast<Renderer::ICommand*>(commands)};

        if (command.magic != 0xCAFEBABE) {
            LOG_ERROR(Service_Audio,
                      "Command has invalid magic (session={} idx={}/{})! Expected 0xCAFEBABE, got {:08X}; aborting command list",
                      session_id, index, command_count, command.magic);
            processed_command_count = command_count;
            return finish_timing();
        }

        if (command.size <= 0 ||
            CpuAddr(commands) + static_cast<u64>(command.size) > command_buffer_end) {
            LOG_ERROR(Service_Audio,
                      "Command exceeded command buffer (session={} idx={}/{} type={} cmd_size={}), buffer size {:08X}, command ends at {:08X}; aborting command list",
                      session_id, index, command_count, static_cast<u32>(command.type),
                      command.size, commands_buffer_size,
                      CpuAddr(commands) + static_cast<u64>(command.size) - CpuAddr(header));
            processed_command_count = command_count;
            return finish_timing();
        }

        if (should_dump) {
            command.Dump(*this, dump);
        }

        if (!command.Verify(*this)) {
            break;
        }

        if (command.enabled) {
            command.Process(*this);
        } else if (should_dump) {
            dump += "\tDisabled!\n";
        }

        processed_command_count++;
        commands += command.size;

        // Enforce the normalized time limit after advancing at least one command to prevent
        // command starvation when remaining budget is zero or tight.
        const auto now_s64{system->CoreTiming().GetGlobalTimeUs().count()};
        const u64 elapsed_us{now_s64 > start_time_ ? static_cast<u64>(now_s64 - start_time_) : 0ULL};
        if (elapsed_us >= max_process_time) {
            break;
        }
    }

    if (should_dump && dump != last_dump) {
        LOG_WARNING(Service_Audio, "{}", dump);
        last_dump = dump;
    }

    return finish_timing();
}

} // namespace AudioCore::ADSP::AudioRenderer
