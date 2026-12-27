// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <span>
#include <vector>

#include "audio_core/audio_core.h"
#include "audio_core/common/common.h"
#include "audio_core/sink/sink_stream.h"
#include "common/common_types.h"
#include "common/fixed_point.h"
#include "common/scope_exit.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/core_timing.h"

namespace AudioCore::Sink {

void SinkStream::AppendBuffer(SinkBuffer& buffer, std::span<s16> samples) {
    if (type == StreamType::In)
        return;

    constexpr s32 min = (std::numeric_limits<s16>::min)();
    constexpr s32 max = (std::numeric_limits<s16>::max)();

    auto yuzu_volume = Settings::Volume();
    if (yuzu_volume > 1.0f) {
        // Continuous monotonic boost curve without the old 101% volume dip
        yuzu_volume = 1.0f + 0.5f * std::log2(yuzu_volume);
    }
    auto const volume = system_volume * device_volume * yuzu_volume;

    // Soft-knee limiter above 85% full-scale to prevent harsh digital clipping on 5.1->2.0 downmix
    const auto soft_limit_s16 = [min, max](f32 v) -> s16 {
        constexpr f32 inv_scale = 1.0f / 32768.0f;
        const f32 norm = v * inv_scale;
        const f32 abs_norm = std::abs(norm);
        if (abs_norm <= 0.85f) {
            return static_cast<s16>(std::clamp(static_cast<s32>(v), min, max));
        }
        const f32 excess = (abs_norm - 0.85f) / 0.15f;
        const f32 shaped = 0.85f + 0.15f * std::tanh(excess);
        const f32 out = std::copysign(shaped * 32767.0f, norm);
        return static_cast<s16>(std::clamp(static_cast<s32>(out), min, max));
    };

    if (system_channels > device_channels) {
        static constexpr std::array<f32, 4> tcoeff{1.0f, 0.596f, 0.354f, 0.707f};
        for (u32 r_offs = 0, w_offs = 0; r_offs < samples.size(); r_offs += system_channels, w_offs += device_channels) {
            std::array<f32, 6> ccoeff{0.f};
            for (u32 i = 0; i < system_channels; ++i)
                ccoeff[i] = f32(samples[r_offs + i]);

            std::array<f32, 6> rcoeff{
                ccoeff[u32(Channels::FrontLeft)],
                ccoeff[u32(Channels::BackLeft)],
                ccoeff[u32(Channels::Center)],
                ccoeff[u32(Channels::LFE)],
                ccoeff[u32(Channels::BackRight)],
                ccoeff[u32(Channels::FrontRight)],
            };

            const f32 left  = rcoeff[0] * tcoeff[0] + rcoeff[2] * tcoeff[1] + rcoeff[3] * tcoeff[2] + rcoeff[1] * tcoeff[3];
            const f32 right = rcoeff[5] * tcoeff[0] + rcoeff[2] * tcoeff[1] + rcoeff[3] * tcoeff[2] + rcoeff[4] * tcoeff[3];

            samples[w_offs + 0] = soft_limit_s16(left * volume);
            samples[w_offs + 1] = soft_limit_s16(right * volume);
        }

        queue.EmplaceWait(buffer);
        samples_buffer.Push(samples.subspan(0, samples.size() / system_channels * device_channels));
    } else if (system_channels < device_channels) {
        const std::size_t out_size = samples.size() / system_channels * device_channels;
        if (upmix_scratch.size() != out_size) {
            upmix_scratch.resize(out_size);
        }
        std::fill(upmix_scratch.begin(), upmix_scratch.end(), s16{0});
        for (u32 r_offs = 0, w_offs = 0; r_offs < samples.size(); r_offs += system_channels, w_offs += device_channels)
            for (u32 channel = 0; channel < system_channels; ++channel)
                upmix_scratch[w_offs + channel] = s16(std::clamp(s32(f32(samples[r_offs + channel]) * volume), min, max));

        queue.EmplaceWait(buffer);
        samples_buffer.Push(upmix_scratch);
    } else {
        if (volume != 1.0f) {
            for (u32 i = 0; i < samples.size(); ++i)
                samples[i] = s16(std::clamp(s32(f32(samples[i]) * volume), min, max));
        }

        queue.EmplaceWait(buffer);
        samples_buffer.Push(samples);
    }

    has_received_audio.store(true, std::memory_order_release);
    ++queued_buffers;
}

std::vector<s16> SinkStream::ReleaseBuffer(u64 num_samples) {
    std::vector<s16> samples;
    {
        std::scoped_lock consumer_lk{consumer_mutex};
        samples = samples_buffer.Pop(num_samples);
    }

    // TODO: Up-mix to 6 channels if the game expects it.
    // For audio input this is unlikely to ever be the case though.

    constexpr s32 min = (std::numeric_limits<s16>::min)();
    constexpr s32 max = (std::numeric_limits<s16>::max)();
    const bool apply_aec_ns =
        input_aec_enabled.load(std::memory_order_acquire) || Settings::IsCurrentProgramSwitch2();
    if (apply_aec_ns) {
        // Switch 2 GameChat pass-through: noise-gate + echo attenuation + soft limiter.
        const f32 base_gain = system_volume * device_volume * 3.0f;
        const f32 echo_atten = has_received_audio.load(std::memory_order_acquire) ? 0.65f : 1.0f;
        const f32 gain = base_gain * echo_atten;
        for (u32 i = 0; i < samples.size(); i++) {
            const f32 raw = static_cast<f32>(samples[i]);
            input_noise_gate_env = 0.95f * input_noise_gate_env + 0.05f * std::abs(raw);
            const f32 gate = input_noise_gate_env < 96.0f ? (input_noise_gate_env / 96.0f) : 1.0f;
            const f32 scaled = raw * gain * gate;
            const f32 limited = std::tanh(scaled / 32767.0f) * 32767.0f;
            samples[i] = s16(std::clamp(s32(limited), min, max));
        }
    } else {
        // Incoming mic volume seems to always be very quiet, so multiply by an additional 8 here.
        auto volume{system_volume * device_volume * 8};
        for (u32 i = 0; i < samples.size(); i++)
            samples[i] = s16(std::clamp(s32(f32(samples[i]) * volume), min, max));
    }

    if (samples.size() < num_samples)
        samples.resize(num_samples, 0);
    return samples;
}

void SinkStream::ClearQueue() {
    std::scoped_lock lk{consumer_mutex, release_mutex};

    samples_buffer.Pop();
    SinkBuffer tmp;
    while (queue.TryPop(tmp));

    queued_buffers = 0;
    playing_buffer = {};
    playing_buffer.consumed = true;
    has_received_audio.store(false, std::memory_order_relaxed);
    underrun_streak = 0;
    clean_callbacks = 0;
    priming_after_underrun = false;
    priming_callbacks = 0;
    pacer_ratio = 1.0;
    pacer_frac = 0.0;
    pacer_prev_frame.fill(0);
    pacer_has_prev = false;
    pacer_next_frame.fill(0);
    pacer_has_next = false;
}

void SinkStream::ProcessAudioIn(std::span<const s16> input_buffer, std::size_t num_frames) {
    const std::size_t num_channels = GetDeviceChannels();
    const std::size_t frame_size = num_channels;
    const std::size_t frame_size_bytes = frame_size * sizeof(s16);
    size_t frames_written{0};

    // If we're paused or going to shut down, we don't want to consume buffers as coretiming is
    // paused and we'll desync, so just return.
    if (system.IsPaused() || system.IsShuttingDown())
        return;

    while (frames_written < num_frames) {
        // If the playing buffer has been consumed or has no frames, we need a new one
        if (playing_buffer.consumed || playing_buffer.frames == 0) {
            if (!queue.TryPop(playing_buffer)) {
                // If no buffer was available we've underrun, just push the samples and
                // continue.
                samples_buffer.Push(&input_buffer[frames_written * frame_size], (num_frames - frames_written) * frame_size);
                frames_written = num_frames;
                continue;
            }
            // Successfully dequeued a new buffer.
            queued_buffers--;
        }

        // Get the minimum frames available between the currently playing buffer, and the
        // amount we have left to fill
        size_t frames_available{std::min<u64>(playing_buffer.frames - playing_buffer.frames_played, num_frames - frames_written)};

        samples_buffer.Push(&input_buffer[frames_written * frame_size], frames_available * frame_size);

        frames_written += frames_available;
        playing_buffer.frames_played += frames_available;

        // If that's all the frames in the current buffer, add its samples and mark it as
        // consumed
        if (playing_buffer.frames_played >= playing_buffer.frames)
            playing_buffer.consumed = true;
    }

    if (frames_written > 0) {
        std::memcpy(&last_frame[0], &input_buffer[(frames_written - 1) * frame_size], frame_size_bytes);
    }

    // update sample counts fuer audio-ins
    {
        std::scoped_lock lk{sample_count_lock};
        last_sample_count_update_time = system.CoreTiming().GetGlobalTimeNs();
        min_played_sample_count = max_played_sample_count;
        max_played_sample_count += frames_written;
    }
}

void SinkStream::ProcessAudioOutAndRender(std::span<s16> output_buffer, std::size_t num_frames) {
    const std::size_t num_channels = GetDeviceChannels();
    const std::size_t frame_size = num_channels;
    const std::size_t frame_size_bytes = frame_size * sizeof(s16);
    size_t frames_written{0};
    size_t actual_frames_written{0};

    if (system.IsPaused() || system.IsShuttingDown()) {
        if (system.IsShuttingDown()) {
            std::scoped_lock lk{release_mutex};
            queued_buffers.store(0);
            release_cv.notify_one();
        }
        for (size_t i = 0; i < num_frames; i++)
            std::memset(&output_buffer[i * frame_size], 0, frame_size_bytes);
        return;
    }

    bool had_underrun{false};
    {
        std::scoped_lock consumer_lk{consumer_mutex};
        auto fade_remaining = [&]() {
            if (frames_written > 0) {
                std::memcpy(last_frame.data(), &output_buffer[(frames_written - 1) * frame_size],
                            frame_size_bytes);
            }
            // Fade held last_frame gently toward zero during underrun to avoid clicks/DC buzz.
            for (size_t i = frames_written; i < num_frames; i++) {
                std::memcpy(&output_buffer[i * frame_size], last_frame.data(), frame_size_bytes);
                for (u32 ch = 0; ch < frame_size; ++ch) {
                    last_frame[ch] = static_cast<s16>((static_cast<s32>(last_frame[ch]) * 7) / 8);
                }
            }
            frames_written = num_frames;
        };

        if (priming_after_underrun) {
            const u32 target_cushion = adaptive_cushion_buffers.load(std::memory_order_acquire);
            if (queued_buffers.load(std::memory_order_acquire) < target_cushion &&
                priming_callbacks < 4) {
                ++priming_callbacks;
                fade_remaining();
                pacer_frac = 0.0;
                pacer_has_prev = false;
                pacer_has_next = false;
            } else {
                priming_after_underrun = false;
                priming_callbacks = 0;
            }
        }

        // Update zero-allocation OutputPacer ratio with deadband hysteresis.
        const bool can_pace = frame_size > 0 && frame_size <= pacer_prev_frame.size();
        if (can_pace && frames_written < num_frames &&
            has_received_audio.load(std::memory_order_acquire)) {
            constexpr double kMinRatio = 0.988;
            constexpr double kMaxRatio = 1.012;
            constexpr double kMaxStep = 0.0005;
            constexpr double kPassthroughEps = 1e-6;

            const u32 ring = max_queue_size > 0 ? max_queue_size : 4u;
            const u32 cushion = adaptive_cushion_buffers.load(std::memory_order_acquire);
            const u32 margin = (std::max)(u32{1}, ring / 4u);
            const u32 max_target = (ring > 1u) ? (ring - 1u) : 1u;
            const u32 target = std::clamp((ring / 2u) + cushion, u32{1}, max_target);
            const u32 low_bound = (target > margin) ? (target - margin) : u32{1};
            const u32 high_bound = (std::max)(low_bound + 1u, (std::min)(ring, target + margin));
            const u32 depth = queued_buffers.load(std::memory_order_acquire);

            double desired_ratio = 1.0;
            if (depth < low_bound) {
                const double scale = static_cast<double>(low_bound - depth) /
                                     (std::max)(1.0, static_cast<double>(low_bound));
                desired_ratio = std::clamp(1.0 - (1.0 - kMinRatio) * scale, kMinRatio, 1.0);
            } else if (depth > high_bound) {
                const double scale = static_cast<double>(depth - high_bound) /
                                     (std::max)(1.0, static_cast<double>(margin));
                desired_ratio = std::clamp(1.0 + (kMaxRatio - 1.0) * scale, 1.0, kMaxRatio);
            }

            const double step = std::clamp(desired_ratio - pacer_ratio, -kMaxStep, kMaxStep);
            pacer_ratio = std::clamp(pacer_ratio + step, kMinRatio, kMaxRatio);
            if (std::abs(pacer_ratio - 1.0) <= kPassthroughEps) {
                pacer_ratio = 1.0;
            }
        }

        auto pull_guest_frames = [&](s16* dst, std::size_t want_frames) -> std::size_t {
            std::size_t pulled = 0;
            while (pulled < want_frames) {
                if (playing_buffer.consumed || playing_buffer.frames == 0) {
                    std::unique_lock lk{release_mutex};
                    if (!queue.TryPop(playing_buffer)) {
                        lk.unlock();
                        if (has_received_audio.load(std::memory_order_acquire)) {
                            had_underrun = true;
                        }
                        break;
                    }
                    --queued_buffers;
                    lk.unlock();
                    release_cv.notify_one();
                }

                const std::size_t avail = static_cast<std::size_t>(
                    std::min<u64>(playing_buffer.frames - playing_buffer.frames_played,
                                    want_frames - pulled));
                samples_buffer.Pop(&dst[pulled * frame_size], avail * frame_size);
                pulled += avail;
                actual_frames_written += avail;
                playing_buffer.frames_played += avail;
                if (playing_buffer.frames_played >= playing_buffer.frames) {
                    playing_buffer.consumed = true;
                }
            }
            return pulled;
        };

        if (frames_written < num_frames && (!can_pace || pacer_ratio == 1.0)) {
            // Exact zero-cost passthrough inside deadband.
            if (can_pace && pacer_has_next) {
                std::memcpy(&output_buffer[frames_written * frame_size], pacer_next_frame.data(),
                            frame_size_bytes);
                ++frames_written;
                pacer_has_next = false;
            }
            pacer_frac = 0.0;

            const std::size_t remaining = num_frames - frames_written;
            const std::size_t pulled =
                pull_guest_frames(&output_buffer[frames_written * frame_size], remaining);
            frames_written += pulled;

            if (frames_written < num_frames) {
                fade_remaining();
                pacer_has_prev = false;
                pacer_has_next = false;
            } else if (can_pace && frames_written > 0) {
                std::memcpy(pacer_prev_frame.data(),
                            &output_buffer[(frames_written - 1) * frame_size], frame_size_bytes);
                pacer_has_prev = true;
            }
        } else if (frames_written < num_frames) {
            // Zero-allocation pitch-preserving linear interpolation outside deadband.
            if (!pacer_has_prev) {
                if (pull_guest_frames(pacer_prev_frame.data(), 1) == 0) {
                    fade_remaining();
                    pacer_frac = 0.0;
                    pacer_has_prev = false;
                    pacer_has_next = false;
                } else {
                    std::memcpy(&output_buffer[frames_written * frame_size],
                                pacer_prev_frame.data(), frame_size_bytes);
                    ++frames_written;
                    pacer_has_prev = true;
                    pacer_has_next = false;
                    pacer_frac = 0.0;
                }
            }

            constexpr std::size_t kOutChunkMax = 200;
            constexpr std::size_t kSrcBufFrames = 256;
            std::array<s16, kSrcBufFrames * 6> src_buf{};

            while (frames_written < num_frames) {
                const std::size_t out_chunk =
                    std::min<std::size_t>(num_frames - frames_written, kOutChunkMax);
                const double end_pos = pacer_frac + static_cast<double>(out_chunk) * pacer_ratio;
                const std::size_t end_idx = static_cast<std::size_t>(end_pos);
                const std::size_t total_needed = end_idx + 2;

                std::size_t have = 1;
                std::memcpy(&src_buf[0], pacer_prev_frame.data(), frame_size_bytes);
                if (pacer_has_next) {
                    std::memcpy(&src_buf[frame_size], pacer_next_frame.data(), frame_size_bytes);
                    have = 2;
                }
                if (have < total_needed) {
                    have += pull_guest_frames(&src_buf[have * frame_size], total_needed - have);
                }

                if (have >= total_needed) {
                    for (std::size_t i = 0; i < out_chunk; ++i) {
                        const double pos = pacer_frac + static_cast<double>(i + 1) * pacer_ratio;
                        const std::size_t idx = static_cast<std::size_t>(pos);
                        const double alpha = pos - static_cast<double>(idx);
                        const s16* const f0 = &src_buf[idx * frame_size];
                        const s16* const f1 = &src_buf[(idx + 1) * frame_size];
                        s16* const dst = &output_buffer[(frames_written + i) * frame_size];
                        for (std::size_t ch = 0; ch < frame_size; ++ch) {
                            const double s0 = static_cast<double>(f0[ch]);
                            const double s1 = static_cast<double>(f1[ch]);
                            const double sample = s0 + (s1 - s0) * alpha;
                            const s32 rounded =
                                static_cast<s32>(sample >= 0.0 ? sample + 0.5 : sample - 0.5);
                            dst[ch] = static_cast<s16>(std::clamp(rounded, -32768, 32767));
                        }
                    }
                    frames_written += out_chunk;
                    pacer_frac = end_pos - static_cast<double>(end_idx);
                    std::memcpy(pacer_prev_frame.data(), &src_buf[end_idx * frame_size],
                                frame_size_bytes);
                    std::memcpy(pacer_next_frame.data(), &src_buf[(end_idx + 1) * frame_size],
                                frame_size_bytes);
                    pacer_has_prev = true;
                    pacer_has_next = true;
                } else {
                    for (std::size_t i = 0; i < out_chunk; ++i) {
                        const double pos = pacer_frac + static_cast<double>(i + 1) * pacer_ratio;
                        const std::size_t idx = static_cast<std::size_t>(pos);
                        if (idx + 1 < have) {
                            const double alpha = pos - static_cast<double>(idx);
                            const s16* const f0 = &src_buf[idx * frame_size];
                            const s16* const f1 = &src_buf[(idx + 1) * frame_size];
                            s16* const dst = &output_buffer[frames_written * frame_size];
                            for (std::size_t ch = 0; ch < frame_size; ++ch) {
                                const double s0 = static_cast<double>(f0[ch]);
                                const double s1 = static_cast<double>(f1[ch]);
                                const double sample = s0 + (s1 - s0) * alpha;
                                const s32 rounded =
                                    static_cast<s32>(sample >= 0.0 ? sample + 0.5 : sample - 0.5);
                                dst[ch] = static_cast<s16>(std::clamp(rounded, -32768, 32767));
                            }
                            ++frames_written;
                        } else if (idx < have) {
                            std::memcpy(&output_buffer[frames_written * frame_size],
                                        &src_buf[idx * frame_size], frame_size_bytes);
                            ++frames_written;
                        } else {
                            break;
                        }
                    }
                    fade_remaining();
                    pacer_frac = 0.0;
                    pacer_has_prev = false;
                    pacer_has_next = false;
                    break;
                }
            }
        }

        if (had_underrun) {
            clean_callbacks = 0;
            ++underrun_streak;
            ++total_underruns;
            if (underrun_streak >= 3) {
                underrun_streak = 0;
                const u32 max_cushion =
                    (max_queue_size > 1) ? (std::min)(u32{4}, max_queue_size - 1) : u32{4};
                const u32 cur = adaptive_cushion_buffers.load(std::memory_order_relaxed);
                if (cur < max_cushion) {
                    adaptive_cushion_buffers.store(cur + 1, std::memory_order_release);
                }
                priming_after_underrun = true;
                priming_callbacks = 0;
                OnUnderrunBurst(total_underruns);
            }
        } else if (actual_frames_written > 0) {
            underrun_streak = 0;
            if (++clean_callbacks >= 500) {
                clean_callbacks = 0;
                const u32 cur = adaptive_cushion_buffers.load(std::memory_order_relaxed);
                if (cur > 0) {
                    adaptive_cushion_buffers.store(cur - 1, std::memory_order_release);
                }
            }
        }
    }

    if (frames_written > 0) {
        std::memcpy(last_frame.data(), &output_buffer[(frames_written - 1) * frame_size], frame_size_bytes);
    }

    // EDEN_NX2_AUDIO_LEVEL: log the output peak about every two seconds (is a game audible?).
    if (static const bool meter = Settings::GetDebugOverride("EDEN_NX2_AUDIO_LEVEL") != nullptr; meter) {
        for (size_t i = 0; i < num_frames * frame_size; ++i) {
            level_peak = std::max<s32>(level_peak, std::abs(static_cast<s32>(output_buffer[i])));
        }
        level_frames += num_frames;
        if (level_frames >= TargetSampleRate * 2) {
            LOG_INFO(Audio, "Audio output peak over {} frames: {} of 32767", level_frames, level_peak);
            level_frames = 0;
            level_peak = 0;
        }
    }

    {
        std::scoped_lock lk{sample_count_lock};
        last_sample_count_update_time = system.CoreTiming().GetGlobalTimeNs();
        min_played_sample_count = max_played_sample_count;
        max_played_sample_count += actual_frames_written;
    }
}

u64 SinkStream::GetExpectedPlayedSampleCount() {
    std::scoped_lock lk{sample_count_lock};
    auto cur_time{system.CoreTiming().GetGlobalTimeNs()};
    auto time_delta{cur_time - last_sample_count_update_time};
    auto exp_played_sample_count{min_played_sample_count + (TargetSampleRate * time_delta) / std::chrono::seconds{1}};

    // Add 25ms of latency in sample reporting to allow for some leeway in scheduler timings
    return std::min<u64>(exp_played_sample_count, max_played_sample_count) + TargetSampleCount * 5;
}

void SinkStream::WaitFreeSpace(std::stop_token stop_token) {
    std::unique_lock lk{release_mutex};

    auto can_continue = [this, &stop_token]() {
        return stop_token.stop_requested() || paused || queued_buffers < max_queue_size;
    };

    release_cv.wait_for(lk, std::chrono::milliseconds(7), can_continue);

    if (queued_buffers > max_queue_size + 3) {
        release_cv.wait_for(lk, std::chrono::milliseconds(15), can_continue);
    }
}

void SinkStream::SignalPause() {
    {
        std::scoped_lock lk{release_mutex};
        paused = true;
    }
    release_cv.notify_one();
}

} // namespace AudioCore::Sink
