// SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2022 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "audio_core/adsp/apps/audio_renderer/command_list_processor.h"
#include "audio_core/renderer/command/effect/biquad_filter.h"
#include "audio_core/renderer/command/effect/multi_tap_biquad_filter.h"

namespace AudioCore::Renderer {

void MultiTapBiquadFilterCommand::Dump(
    [[maybe_unused]] const AudioRenderer::CommandListProcessor& processor, std::string& string) {
    string += fmt::format(
        "MultiTapBiquadFilterCommand\n\tinput {:02X}\n\toutput {:02X}\n\tneeds_init ({}, {})\n",
        input, output, needs_init[0], needs_init[1]);
}

void MultiTapBiquadFilterCommand::Process(const AudioRenderer::CommandListProcessor& processor) {
    if (!Verify(processor)) {
        LOG_ERROR(Service_Audio,
                  "Invalid MultiTapBiquadFilterCommand (taps={}, input={}, output={})",
                  filter_tap_count, input, output);
        return;
    }

    if (filter_tap_count == 0) {
        return;
    }

    auto input_buffer{
        processor.mix_buffers.subspan(input * processor.sample_count, processor.sample_count)};
    auto output_buffer{
        processor.mix_buffers.subspan(output * processor.sample_count, processor.sample_count)};

    for (u32 i = 0; i < filter_tap_count; i++) {
        auto state{reinterpret_cast<VoiceState::BiquadFilterState*>(states[i])};
        if (needs_init[i]) {
            *state = {};
        }

        // Cascade tap 0 from input_buffer -> output_buffer, and taps i >= 1 in-place on output_buffer.
        const std::span<const s32> src_buffer = (i == 0) ? input_buffer : output_buffer;

        // REV15+: Use native float coefficients if available
        if (use_float_coefficients) {
            ApplyBiquadFilterFloat2(output_buffer, src_buffer, biquads_float[i].numerator,
                                    biquads_float[i].denominator, *state, processor.sample_count);
        } else {
            ApplyBiquadFilterFloat(output_buffer, src_buffer, biquads[i].b, biquads[i].a, *state,
                                   processor.sample_count);
        }
    }
}

bool MultiTapBiquadFilterCommand::Verify(const AudioRenderer::CommandListProcessor& processor) {
    if (filter_tap_count > MaxBiquadFilters) {
        return false;
    }
    if (input < 0 || output < 0 || static_cast<u32>(input) >= processor.buffer_count ||
        static_cast<u32>(output) >= processor.buffer_count) {
        return false;
    }
    const size_t sample_count = processor.sample_count;
    if ((static_cast<size_t>(input) + 1) * sample_count > processor.mix_buffers.size() ||
        (static_cast<size_t>(output) + 1) * sample_count > processor.mix_buffers.size()) {
        return false;
    }
    for (u32 i = 0; i < filter_tap_count; i++) {
        if (states[i] == 0) {
            return false;
        }
    }
    return true;
}

} // namespace AudioCore::Renderer
