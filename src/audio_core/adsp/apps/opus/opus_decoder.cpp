// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <chrono>

#include "audio_core/adsp/apps/opus/opus_decode_object.h"
#include "audio_core/adsp/apps/opus/opus_multistream_decode_object.h"
#include "audio_core/adsp/apps/opus/shared_memory.h"
#include "audio_core/audio_core.h"
#include "audio_core/common/common.h"
#include "common/logging.h"
#include "common/thread.h"
#include "core/core.h"
#include "core/core_timing.h"

namespace AudioCore::ADSP::OpusDecoder {

namespace {
constexpr size_t OpusStreamCountMax = 255;

bool IsValidChannelCount(u32 channel_count) {
    return channel_count >= 1 && channel_count <= 8;
}

void GetMultiStreamLayout(u32 channel_count, s32& out_streams, s32& out_coupled,
                          std::array<u8, 8>& out_mapping) {
    out_mapping = {0, 1, 2, 3, 4, 5, 6, 7};
    switch (channel_count) {
    case 4:
        out_streams = 2;
        out_coupled = 2;
        break;
    case 6:
        out_streams = 4;
        out_coupled = 2;
        out_mapping = {0, 4, 1, 2, 3, 5, 6, 7};
        break;
    case 8:
        out_streams = 5;
        out_coupled = 3;
        out_mapping = {0, 6, 1, 2, 3, 4, 5, 7};
        break;
    default:
        out_coupled = static_cast<s32>(channel_count / 2);
        out_streams = static_cast<s32>(channel_count) - out_coupled;
        break;
    }
}

u32 GetSingleOrMultiWorkBufferSize(u32 channel_count) {
    if (channel_count <= 2) {
        return OpusDecodeObject::GetWorkBufferSize(channel_count);
    }
    s32 streams = 0;
    s32 coupled = 0;
    std::array<u8, 8> mapping{};
    GetMultiStreamLayout(channel_count, streams, coupled, mapping);
    return static_cast<u32>(sizeof(OpusMultiStreamDecodeObject)) +
           static_cast<u32>(opus_multistream_decoder_get_size(streams, coupled));
}

bool IsValidMultiStreamChannelCount(u32 channel_count) {
    return channel_count <= OpusStreamCountMax;
}

bool IsValidMultiStreamStreamCounts(s32 total_stream_count, s32 stereo_stream_count) {
    return IsValidMultiStreamChannelCount(total_stream_count) && total_stream_count > 0 &&
           stereo_stream_count >= 0 && stereo_stream_count <= total_stream_count;
}
} // namespace

OpusDecoder::OpusDecoder(Core::System& system_) : system{system_} {
    init_thread = std::jthread([this](std::stop_token stop_token) { Init(stop_token); });
}

OpusDecoder::~OpusDecoder() {
    init_thread.request_stop();
    if (init_thread.joinable()) {
        init_thread.join();
    }
    if (!running.exchange(false, std::memory_order_acq_rel)) {
        return;
    }

    // Shutdown the thread
    Send(Direction::DSP, Message::Shutdown);
    auto msg = Receive(Direction::Host);
    ASSERT_MSG(msg == Message::ShutdownOK, "Expected Opus shutdown code {}, got {}",
               Message::ShutdownOK, msg);
    main_thread.request_stop();
    if (main_thread.joinable()) {
        main_thread.join();
    }
    for (auto& [_, entry] : multistream_fallbacks) {
        if (entry.decoder) {
            opus_multistream_decoder_destroy(entry.decoder);
        }
    }
    multistream_fallbacks.clear();
}

void OpusDecoder::Send(Direction dir, u32 message) {
    mailbox.Send(dir, std::move(message));
}

u32 OpusDecoder::Receive(Direction dir, std::stop_token stop_token) {
    return mailbox.Receive(dir, stop_token);
}

void OpusDecoder::Init(std::stop_token stop_token) {
    Common::SetCurrentThreadName("DSP_OpusDecoder_Init");

    if (Receive(Direction::DSP, stop_token) != Message::Start) {
        LOG_ERROR(Service_Audio,
                  "DSP OpusDecoder failed to receive Start message. Opus initialization failed.");
        return;
    }
    main_thread = std::jthread([this](std::stop_token st) { Main(st); });
    running = true;
    Send(Direction::Host, Message::StartOK);
}

void OpusDecoder::Main(std::stop_token stop_token) {
    Common::SetCurrentThreadName("DSP_OpusDecoder_Main");

    while (!stop_token.stop_requested()) {
        auto msg = Receive(Direction::DSP, stop_token);
        switch (msg) {
        case Shutdown:
            Send(Direction::Host, Message::ShutdownOK);
            return;

        case GetWorkBufferSize: {
            auto channel_count = static_cast<u32>(shared_memory->host_send_data[0]);

            ASSERT(IsValidChannelCount(channel_count));

            shared_memory->dsp_return_data[0] = GetSingleOrMultiWorkBufferSize(channel_count);
            Send(Direction::Host, Message::GetWorkBufferSizeOK);
        } break;

        case InitializeDecodeObject: {
            auto buffer = shared_memory->host_send_data[0];
            auto buffer_size = shared_memory->host_send_data[1];
            auto sample_rate = static_cast<s32>(shared_memory->host_send_data[2]);
            auto channel_count = static_cast<u32>(shared_memory->host_send_data[3]);

            ASSERT(sample_rate >= 0);
            ASSERT(IsValidChannelCount(channel_count));
            ASSERT(buffer_size >= GetSingleOrMultiWorkBufferSize(channel_count));

            if (channel_count <= 2) {
                auto& decoder_object = OpusDecodeObject::Initialize(buffer, buffer);
                shared_memory->dsp_return_data[0] =
                    decoder_object.InitializeDecoder(sample_rate, channel_count);
            } else {
                if (auto it = multistream_fallbacks.find(buffer);
                    it != multistream_fallbacks.end()) {
                    if (it->second.decoder) {
                        opus_multistream_decoder_destroy(it->second.decoder);
                    }
                    multistream_fallbacks.erase(it);
                }
                s32 streams = 0;
                s32 coupled = 0;
                std::array<u8, 8> mapping{};
                GetMultiStreamLayout(channel_count, streams, coupled, mapping);
                int opus_err = OPUS_OK;
                ::OpusMSDecoder* ms_decoder = opus_multistream_decoder_create(
                    sample_rate, static_cast<int>(channel_count), streams, coupled, mapping.data(),
                    &opus_err);
                if (opus_err == OPUS_OK && ms_decoder != nullptr) {
                    multistream_fallbacks[buffer] =
                        MultiStreamFallback{ms_decoder, channel_count, 0};
                }
                shared_memory->dsp_return_data[0] = opus_err;
            }

            Send(Direction::Host, Message::InitializeDecodeObjectOK);
        } break;

        case ShutdownDecodeObject: {
            auto buffer = shared_memory->host_send_data[0];
            [[maybe_unused]] auto buffer_size = shared_memory->host_send_data[1];

            if (auto it = multistream_fallbacks.find(buffer); it != multistream_fallbacks.end()) {
                if (it->second.decoder) {
                    opus_multistream_decoder_destroy(it->second.decoder);
                }
                multistream_fallbacks.erase(it);
                shared_memory->dsp_return_data[0] = OPUS_OK;
            } else {
                auto& decoder_object = OpusDecodeObject::Initialize(buffer, buffer);
                shared_memory->dsp_return_data[0] = decoder_object.Shutdown();
            }

            Send(Direction::Host, Message::ShutdownDecodeObjectOK);
        } break;

        case DecodeInterleaved: {
            auto start_time = system.CoreTiming().GetGlobalTimeUs();

            auto buffer = shared_memory->host_send_data[0];
            auto input_data = shared_memory->host_send_data[1];
            auto input_data_size = shared_memory->host_send_data[2];
            auto output_data = shared_memory->host_send_data[3];
            auto output_data_size = shared_memory->host_send_data[4];
            auto final_range = static_cast<u32>(shared_memory->host_send_data[5]);
            auto reset_requested = shared_memory->host_send_data[6];

            u32 decoded_samples{0};
            s32 error_code{OPUS_OK};

            if (auto it = multistream_fallbacks.find(buffer); it != multistream_fallbacks.end()) {
                auto* ms = it->second.decoder;
                if (!ms) {
                    error_code = OPUS_INVALID_STATE;
                } else {
                    if (reset_requested) {
                        error_code = opus_multistream_decoder_ctl(ms, OPUS_RESET_STATE);
                    }
                    if (error_code == OPUS_OK) {
                        const int frame_samples = opus_multistream_decode(
                            ms, reinterpret_cast<const u8*>(input_data),
                            static_cast<opus_int32>(input_data_size),
                            reinterpret_cast<opus_int16*>(output_data),
                            static_cast<opus_int32>(output_data_size), 0);
                        if (frame_samples < 0) {
                            error_code = frame_samples;
                        } else {
                            decoded_samples = static_cast<u32>(frame_samples);
                            u32 actual_range = 0;
                            opus_multistream_decoder_ctl(
                                ms, OPUS_GET_FINAL_RANGE_REQUEST, &actual_range);
                            if (final_range && actual_range != final_range) {
                                error_code = OPUS_INVALID_PACKET;
                            }
                        }
                    }
                }
            } else {
                auto& decoder_object = OpusDecodeObject::Initialize(buffer, buffer);
                if (reset_requested) {
                    error_code = decoder_object.ResetDecoder();
                }

                if (error_code == OPUS_OK) {
                    error_code = decoder_object.Decode(decoded_samples, output_data,
                                                       output_data_size, input_data,
                                                       input_data_size);
                }

                if (error_code == OPUS_OK) {
                    if (final_range && decoder_object.GetFinalRange() != final_range) {
                        error_code = OPUS_INVALID_PACKET;
                    }
                }
            }

            auto end_time = system.CoreTiming().GetGlobalTimeUs();
            shared_memory->dsp_return_data[0] = error_code;
            shared_memory->dsp_return_data[1] = decoded_samples;
            shared_memory->dsp_return_data[2] = (end_time - start_time).count();

            Send(Direction::Host, Message::DecodeInterleavedOK);
        } break;

        case MapMemory: {
            [[maybe_unused]] auto buffer = shared_memory->host_send_data[0];
            [[maybe_unused]] auto buffer_size = shared_memory->host_send_data[1];
            Send(Direction::Host, Message::MapMemoryOK);
        } break;

        case UnmapMemory: {
            [[maybe_unused]] auto buffer = shared_memory->host_send_data[0];
            [[maybe_unused]] auto buffer_size = shared_memory->host_send_data[1];
            Send(Direction::Host, Message::UnmapMemoryOK);
        } break;

        case GetWorkBufferSizeForMultiStream: {
            auto total_stream_count = static_cast<s32>(shared_memory->host_send_data[0]);
            auto stereo_stream_count = static_cast<s32>(shared_memory->host_send_data[1]);

            ASSERT(IsValidMultiStreamStreamCounts(total_stream_count, stereo_stream_count));

            shared_memory->dsp_return_data[0] = OpusMultiStreamDecodeObject::GetWorkBufferSize(
                total_stream_count, stereo_stream_count);
            Send(Direction::Host, Message::GetWorkBufferSizeForMultiStreamOK);
        } break;

        case InitializeMultiStreamDecodeObject: {
            auto buffer = shared_memory->host_send_data[0];
            auto buffer_size = shared_memory->host_send_data[1];
            auto sample_rate = static_cast<s32>(shared_memory->host_send_data[2]);
            auto channel_count = static_cast<s32>(shared_memory->host_send_data[3]);
            auto total_stream_count = static_cast<s32>(shared_memory->host_send_data[4]);
            auto stereo_stream_count = static_cast<s32>(shared_memory->host_send_data[5]);
            // Nintendo seem to have a bug here, they try to use &host_send_data[6] for the channel
            // mappings, but [6] is never set, and there is not enough room in the argument data for
            // more than 40 channels, when 255 are possible.
            // It also means the mapping values are undefined, though likely always 0,
            // and the mappings given by the game are ignored. The mappings are copied to this
            // dedicated buffer host side, so let's do as intended.
            auto mappings = shared_memory->channel_mapping.data();

            ASSERT(IsValidMultiStreamStreamCounts(total_stream_count, stereo_stream_count));
            ASSERT(sample_rate >= 0);
            ASSERT(buffer_size >= OpusMultiStreamDecodeObject::GetWorkBufferSize(
                                      total_stream_count, stereo_stream_count));

            auto& decoder_object = OpusMultiStreamDecodeObject::Initialize(buffer, buffer);
            shared_memory->dsp_return_data[0] = decoder_object.InitializeDecoder(
                sample_rate, total_stream_count, channel_count, stereo_stream_count, mappings);

            Send(Direction::Host, Message::InitializeMultiStreamDecodeObjectOK);
        } break;

        case ShutdownMultiStreamDecodeObject: {
            auto buffer = shared_memory->host_send_data[0];
            [[maybe_unused]] auto buffer_size = shared_memory->host_send_data[1];

            auto& decoder_object = OpusMultiStreamDecodeObject::Initialize(buffer, buffer);
            shared_memory->dsp_return_data[0] = decoder_object.Shutdown();

            Send(Direction::Host, Message::ShutdownMultiStreamDecodeObjectOK);
        } break;

        case DecodeInterleavedForMultiStream: {
            auto start_time = system.CoreTiming().GetGlobalTimeUs();

            auto buffer = shared_memory->host_send_data[0];
            auto input_data = shared_memory->host_send_data[1];
            auto input_data_size = shared_memory->host_send_data[2];
            auto output_data = shared_memory->host_send_data[3];
            auto output_data_size = shared_memory->host_send_data[4];
            auto final_range = static_cast<u32>(shared_memory->host_send_data[5]);
            auto reset_requested = shared_memory->host_send_data[6];

            u32 decoded_samples{0};

            auto& decoder_object = OpusMultiStreamDecodeObject::Initialize(buffer, buffer);
            s32 error_code{OPUS_OK};
            if (reset_requested) {
                error_code = decoder_object.ResetDecoder();
            }

            if (error_code == OPUS_OK) {
                error_code = decoder_object.Decode(decoded_samples, output_data, output_data_size,
                                                   input_data, input_data_size);
            }

            if (error_code == OPUS_OK) {
                if (final_range && decoder_object.GetFinalRange() != final_range) {
                    error_code = OPUS_INVALID_PACKET;
                }
            }

            auto end_time = system.CoreTiming().GetGlobalTimeUs();
            shared_memory->dsp_return_data[0] = error_code;
            shared_memory->dsp_return_data[1] = decoded_samples;
            shared_memory->dsp_return_data[2] = (end_time - start_time).count();

            Send(Direction::Host, Message::DecodeInterleavedForMultiStreamOK);
        } break;

        default:
            LOG_ERROR(Service_Audio, "Invalid OpusDecoder command {}", msg);
            continue;
        }
    }
}

} // namespace AudioCore::ADSP::OpusDecoder
