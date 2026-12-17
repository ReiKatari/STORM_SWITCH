// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <mutex>
#include <span>
#include <unordered_map>
#include <vector>

#include <opus.h>
#include <opus_multistream.h>

#include "common/alignment.h"
#include "common/logging.h"
#include "common/swap.h"
#include "core/core.h"
#include "core/hle/ipc.h"
#include "core/hle/kernel/k_event.h"
#include "core/hle/kernel/k_readable_event.h"
#include "core/hle/kernel/k_transfer_memory.h"
#include "core/hle/service/audio/hardware_opus_decoder.h"
#include "core/hle/service/audio/hardware_opus_decoder_manager.h"
#include "core/hle/service/cmif_serialization.h"
#include "core/hle/service/ipc_helpers.h"
#include "core/hle/service/kernel_helpers.h"
#include "core/memory.h"

namespace Service::Audio {

using namespace AudioCore::OpusDecoder;

namespace {

constexpr u32 CodecTypeStub = 0U;
constexpr u32 CodecTypeOpus = 1U;
constexpr u32 CodecTypeOpusMultiStream = 2U;

struct CodecTask {
    u16 manager_id;
    u16 instance_id;
    u16 io_buffer_id;
    u16 seq;
    u32 input_size;
    u8 reset;
    u8 is_last_task;
    u16 reserved;
};
static_assert(sizeof(CodecTask) == 0x10);

struct ResultSlot {
    u16 manager_id;
    u16 instance_id;
    u16 io_buffer_id;
    u16 seq;
    u64 time_span_ns;
    u32 out_bytes;
    u32 result;
    std::array<u8, 0x28> reserved{};
};
static_assert(sizeof(ResultSlot) == 0x40);

struct OpusDecoderDeleter {
    void operator()(::OpusDecoder* ptr) const noexcept {
        if (ptr != nullptr) {
            opus_decoder_destroy(ptr);
        }
    }
};

struct OpusMSDecoderDeleter {
    void operator()(::OpusMSDecoder* ptr) const noexcept {
        if (ptr != nullptr) {
            opus_multistream_decoder_destroy(ptr);
        }
    }
};

struct CodecInstance {
    u32 codec_type{};
    u32 sample_rate{48000U};
    u32 channel_count{2U};
    u64 frame_duration_ns{20'000'000ULL};
    u32 default_frame_samples{960U};
    u32 total_stream_count{};
    u32 stereo_stream_count{};
    std::unique_ptr<::OpusDecoder, OpusDecoderDeleter> opus_decoder{};
    std::unique_ptr<::OpusMSDecoder, OpusMSDecoderDeleter> opus_ms_decoder{};
};

struct ManagerSharedConfig {
    u64 tmem_addr{};
    u64 tmem_size{};
    u64 guest_buf_addr{};
    u64 guest_buf_size{};
    u64 io_base_addr{};
    u64 ring_addr{};
    u64 buf_end{};
    u32 io_pool_offset{};
    u32 io_pool_size{};
    u32 result_ring_offset{};
    u32 result_ring_size{};
    u32 io_in_buf_size{};
    u32 io_out_buf_size{};
    u32 max_io_buffer_count{};
    u32 slot_count{};
};

u32 ReadNx2PayloadWords(HLERequestContext& ctx, std::array<u32, 32>& out_words,
                        u32& out_copy_handles, u32& out_move_handles) {
    out_words.fill(0);
    out_copy_handles = 0;
    out_move_handles = 0;

    const u32* cmd_buf = ctx.CommandBuffer();
    IPC::CommandHeader cmd_hdr{};
    std::memcpy(&cmd_hdr, cmd_buf, sizeof(cmd_hdr));

    u32 offset = 2;
    if (cmd_hdr.enable_handle_descriptor) {
        IPC::HandleDescriptorHeader hdl_hdr{};
        std::memcpy(&hdl_hdr, cmd_buf + offset, sizeof(hdl_hdr));
        out_copy_handles = hdl_hdr.num_handles_to_copy;
        out_move_handles = hdl_hdr.num_handles_to_move;
        offset += 1U + (hdl_hdr.send_current_pid ? 2U : 0U) + out_copy_handles + out_move_handles;
    }
    offset += cmd_hdr.num_buf_x_descriptors * 2U +
              (cmd_hdr.num_buf_a_descriptors + cmd_hdr.num_buf_b_descriptors +
               cmd_hdr.num_buf_w_descriptors) *
                  3U;

    const u32 payload_end =
        (std::min)(static_cast<u32>(IPC::COMMAND_BUFFER_LENGTH), offset + cmd_hdr.data_size.Value());
    const u32 start_off =
        ctx.IsTipc() ? ctx.GetDataPayloadOffset() : (ctx.GetDataPayloadOffset() + 2U);
    const u32 avail = (start_off < payload_end) ? (std::min)(u32{32U}, payload_end - start_off) : 0U;
    for (u32 i = 0; i < avail; ++i) {
        out_words[i] = cmd_buf[start_off + i];
    }
    return avail;
}

} // namespace

class IHardwareAudioCodecManagerSession final
    : public ServiceFramework<IHardwareAudioCodecManagerSession> {
public:
    explicit IHardwareAudioCodecManagerSession(Core::System& system_,
                                               Kernel::KTransferMemory* tmem_,
                                               ManagerSharedConfig config_)
        : ServiceFramework{system_, "IHardwareAudioCodecManagerSession"},
          service_context{system_, "IHardwareAudioCodecManagerSession"}, tmem{tmem_},
          config{config_} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, &IHardwareAudioCodecManagerSession::InitializeInstance, "InitializeInstance"},
            {1, &IHardwareAudioCodecManagerSession::FinalizeInstance, "FinalizeInstance"},
            {10, &IHardwareAudioCodecManagerSession::SubmitTask, "SubmitTask"},
        };
        // clang-format on
        RegisterHandlers(functions);

        process_event = service_context.CreateEvent("hwacod:ProcessEvent");
    }

    ~IHardwareAudioCodecManagerSession() override {
        {
            std::scoped_lock lock{mutex};
            instances.clear();
            if (tmem != nullptr) {
                tmem->Close(system.Kernel());
                tmem = nullptr;
            }
        }
        service_context.CloseEvent(process_event);
    }

    Kernel::KReadableEvent& GetEvent() {
        return process_event->GetReadableEvent();
    }

private:
    void InitializeInstance(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u32 instance_id = rp.Pop<u32>();
        const auto param_buf = ctx.ReadBuffer();

        CodecInstance inst{};
        std::array<u8, 256> mappings{};
        if (param_buf.size() >= 0x18) {
            u64 codec_type_raw = 0ULL;
            std::memcpy(&codec_type_raw, param_buf.data() + 0x00, sizeof(u64));
            inst.codec_type = static_cast<u32>(codec_type_raw);
            std::memcpy(&inst.sample_rate, param_buf.data() + 0x08, sizeof(u32));
            std::memcpy(&inst.channel_count, param_buf.data() + 0x0c, sizeof(u32));
            std::memcpy(&inst.frame_duration_ns, param_buf.data() + 0x10, sizeof(u64));
            if (param_buf.size() >= 0x20) {
                std::memcpy(&inst.total_stream_count, param_buf.data() + 0x18, sizeof(u32));
                std::memcpy(&inst.stereo_stream_count, param_buf.data() + 0x1c, sizeof(u32));
            }
            if (param_buf.size() >= 0x11f) {
                std::memcpy(mappings.data(), param_buf.data() + 0x20, 255);
            }
        }

        if (inst.sample_rate == 0U) {
            inst.sample_rate = 48000U;
        }
        if (inst.channel_count == 0U) {
            inst.channel_count = 2U;
        }
        if (inst.frame_duration_ns > 0ULL) {
            const u64 computed_samples =
                (inst.frame_duration_ns * inst.sample_rate) / 1'000'000'000ULL;
            if (computed_samples > 0ULL) {
                inst.default_frame_samples =
                    static_cast<u32>((std::clamp<u64>)(computed_samples, 120ULL, 5760ULL));
            }
        }

        int opus_err = OPUS_OK;
        if (inst.codec_type == CodecTypeOpus) {
            inst.opus_decoder.reset(
                opus_decoder_create(static_cast<opus_int32>(inst.sample_rate),
                                    static_cast<int>(inst.channel_count), &opus_err));
            if (opus_err != OPUS_OK || !inst.opus_decoder) {
                LOG_WARNING(Service_Audio,
                            "hwacod InitializeInstance id={} opus_decoder_create failed err={}",
                            instance_id, opus_err);
                inst.opus_decoder.reset();
            }
        } else if (inst.codec_type == CodecTypeOpusMultiStream) {
            inst.opus_ms_decoder.reset(opus_multistream_decoder_create(
                static_cast<opus_int32>(inst.sample_rate), static_cast<int>(inst.channel_count),
                static_cast<int>(inst.total_stream_count),
                static_cast<int>(inst.stereo_stream_count), mappings.data(), &opus_err));
            if (opus_err != OPUS_OK || !inst.opus_ms_decoder) {
                LOG_WARNING(Service_Audio,
                            "hwacod InitializeInstance id={} opus_multistream_decoder_create "
                            "failed err={}",
                            instance_id, opus_err);
                inst.opus_ms_decoder.reset();
            }
        }

        const u32 logged_type = inst.codec_type;
        const u32 logged_rate = inst.sample_rate;
        const u32 logged_ch = inst.channel_count;
        const u64 logged_dur = inst.frame_duration_ns;
        const u32 logged_total_streams = inst.total_stream_count;
        const u32 logged_stereo_streams = inst.stereo_stream_count;

        {
            std::scoped_lock lock{mutex};
            instances[instance_id] = std::move(inst);
        }

        static u32 log_count = 0;
        if (log_count < 8U) {
            ++log_count;
            LOG_INFO(Service_Audio,
                     "hwacod ManagerSession::InitializeInstance (cmd=0) id={} type={} rate={} "
                     "ch={} dur_ns={} streams={}/{} buf_size={:#x}",
                     instance_id, logged_type, logged_rate, logged_ch, logged_dur,
                     logged_total_streams, logged_stereo_streams, param_buf.size());
        }

        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void FinalizeInstance(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u32 instance_id = rp.Pop<u32>();
        {
            std::scoped_lock lock{mutex};
            instances.erase(instance_id);
        }
        static bool logged = false;
        if (!logged) {
            logged = true;
            LOG_INFO(Service_Audio,
                     "hwacod ManagerSession::FinalizeInstance (cmd=1) id={}", instance_id);
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    void SubmitTask(HLERequestContext& ctx) {
        const auto task_buf = ctx.ReadBuffer();
        const std::size_t task_count = task_buf.size() / sizeof(CodecTask);

        {
            std::scoped_lock lock{mutex};
            auto& memory = system.ApplicationMemory();

            for (std::size_t i = 0; i < task_count; ++i) {
                CodecTask task{};
                std::memcpy(&task, task_buf.data() + i * sizeof(CodecTask), sizeof(CodecTask));

                auto it = instances.find(task.instance_id);
                CodecInstance* inst = (it != instances.end()) ? &it->second : nullptr;
                const u32 channel_count =
                    (inst != nullptr && inst->channel_count > 0U) ? inst->channel_count : 2U;
                const u32 default_samples =
                    (inst != nullptr && inst->default_frame_samples > 0U)
                        ? inst->default_frame_samples
                        : 960U;

                const u64 io_stride =
                    static_cast<u64>(config.io_in_buf_size) + config.io_out_buf_size;
                const bool io_valid =
                    config.io_base_addr != 0ULL && config.io_in_buf_size > 0U &&
                    config.io_out_buf_size > 0U &&
                    task.io_buffer_id < config.max_io_buffer_count &&
                    io_stride > 0ULL &&
                    (static_cast<u64>(task.io_buffer_id) + 1ULL) * io_stride <=
                        (config.buf_end - config.io_base_addr);

                const bool ring_valid =
                    config.ring_addr != 0ULL && config.slot_count > 0U &&
                    config.ring_addr + 0x80ULL +
                            static_cast<u64>(config.slot_count) * sizeof(ResultSlot) <=
                        config.buf_end;

                u32 out_bytes = 0U;
                const auto t_start = std::chrono::steady_clock::now();

                if (io_valid) {
                    const u64 in_va =
                        config.io_base_addr + static_cast<u64>(task.io_buffer_id) * io_stride;
                    const u64 out_va = in_va + config.io_in_buf_size;
                    const u32 read_len = (std::min)(task.input_size, config.io_in_buf_size);

                    if (in_scratch.size() < config.io_in_buf_size) {
                        in_scratch.resize(config.io_in_buf_size);
                    }
                    if (out_scratch.size() < config.io_out_buf_size) {
                        out_scratch.resize(config.io_out_buf_size);
                    }

                    if (read_len > 0U) {
                        memory.ReadBlock(Common::ProcessAddress{in_va}, in_scratch.data(),
                                         read_len);
                    }

                    const u32 max_samples =
                        config.io_out_buf_size / (channel_count * static_cast<u32>(sizeof(s16)));
                    int decoded_samples = 0;

                    if (inst != nullptr && inst->codec_type != CodecTypeStub && read_len > 0U &&
                        max_samples > 0U) {
                        const u8* opus_ptr = in_scratch.data();
                        u32 opus_size = read_len;

                        if (read_len > 8U) {
                            u32 be_size = 0U;
                            std::memcpy(&be_size, in_scratch.data(), sizeof(u32));
                            be_size = Common::swap32(be_size);
                            if (be_size > 0U && static_cast<u64>(be_size) + 8ULL <= read_len) {
                                opus_ptr = in_scratch.data() + 8;
                                opus_size = be_size;
                            }
                        }

                        if (inst->codec_type == CodecTypeOpus && inst->opus_decoder) {
                            if (task.reset != 0U) {
                                opus_decoder_ctl(inst->opus_decoder.get(), OPUS_RESET_STATE);
                            }
                            decoded_samples = opus_decode(
                                inst->opus_decoder.get(), opus_ptr,
                                static_cast<opus_int32>(opus_size),
                                reinterpret_cast<opus_int16*>(out_scratch.data()),
                                static_cast<int>(max_samples), 0);
                        } else if (inst->codec_type == CodecTypeOpusMultiStream &&
                                   inst->opus_ms_decoder) {
                            if (task.reset != 0U) {
                                opus_multistream_decoder_ctl(inst->opus_ms_decoder.get(),
                                                             OPUS_RESET_STATE);
                            }
                            decoded_samples = opus_multistream_decode(
                                inst->opus_ms_decoder.get(), opus_ptr,
                                static_cast<opus_int32>(opus_size),
                                reinterpret_cast<opus_int16*>(out_scratch.data()),
                                static_cast<int>(max_samples), 0);
                        }
                    }

                    if (decoded_samples > 0) {
                        out_bytes = static_cast<u32>(decoded_samples) * channel_count *
                                    static_cast<u32>(sizeof(s16));
                    } else {
                        if (inst != nullptr && inst->codec_type != CodecTypeStub &&
                            decoded_samples < 0) {
                            LOG_WARNING(Service_Audio,
                                        "hwacod SubmitTask decode failed inst={} io_buf={} "
                                        "in_size={} err={}",
                                        task.instance_id, task.io_buffer_id, task.input_size,
                                        decoded_samples);
                        }
                        const u32 fallback_samples = (std::min)(default_samples, max_samples);
                        out_bytes = fallback_samples * channel_count *
                                    static_cast<u32>(sizeof(s16));
                        if (out_bytes > 0U) {
                            std::memset(out_scratch.data(), 0, out_bytes);
                        }
                    }

                    if (out_bytes > 0U) {
                        memory.WriteBlock(Common::ProcessAddress{out_va}, out_scratch.data(),
                                          out_bytes);
                    }
                }

                const auto t_end = std::chrono::steady_clock::now();
                const u64 elapsed_ns = static_cast<u64>(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(t_end - t_start).count());
                const u64 time_span_ns = (std::max<u64>)(elapsed_ns, 1000ULL);

                if (ring_valid) {
                    u32 write_idx =
                        memory.Read32(Common::ProcessAddress{config.ring_addr + 0x04ULL});
                    if (write_idx >= config.slot_count) {
                        write_idx = ring_write_idx % config.slot_count;
                    }

                    ResultSlot slot{};
                    slot.manager_id = task.manager_id;
                    slot.instance_id = task.instance_id;
                    slot.io_buffer_id = task.io_buffer_id;
                    slot.seq = task.seq;
                    slot.time_span_ns = time_span_ns;
                    slot.out_bytes = out_bytes;
                    slot.result = 0U;

                    const u64 slot_va =
                        config.ring_addr + 0x80ULL +
                        static_cast<u64>(write_idx) * sizeof(ResultSlot);
                    memory.WriteBlock(Common::ProcessAddress{slot_va}, &slot, sizeof(slot));
                    std::atomic_thread_fence(std::memory_order_release);

                    const u32 next_write_idx = (write_idx + 1U) % config.slot_count;
                    memory.Write32(Common::ProcessAddress{config.ring_addr + 0x04ULL},
                                   next_write_idx);
                    ring_write_idx = next_write_idx;

                    if (logged_tasks < 3U) {
                        ++logged_tasks;
                        LOG_INFO(Service_Audio,
                                 "hwacod SubmitTask #{}: inst={} io_buf={} seq={} in_sz={} "
                                 "out_bytes={} write_idx={}->{} reset={}",
                                 logged_tasks, task.instance_id, task.io_buffer_id, task.seq,
                                 task.input_size, out_bytes, write_idx, next_write_idx,
                                 task.reset);
                    }
                } else if (logged_tasks < 3U) {
                    ++logged_tasks;
                    LOG_WARNING(Service_Audio,
                                "hwacod SubmitTask #{}: invalid ring/io config (io_valid={} "
                                "ring_valid={} inst={} io_buf={})",
                                logged_tasks, io_valid, ring_valid, task.instance_id,
                                task.io_buffer_id);
                }
            }
        }

        if (process_event != nullptr) {
            process_event->Signal(system.Kernel());
        }
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
    }

    KernelHelpers::ServiceContext service_context;
    Kernel::KEvent* process_event{};
    std::mutex mutex;
    Kernel::KTransferMemory* tmem{};
    ManagerSharedConfig config{};
    std::unordered_map<u32, CodecInstance> instances;
    std::vector<u8> in_scratch;
    std::vector<u8> out_scratch;
    u32 ring_write_idx{};
    u32 logged_tasks{};
};

class IHardwareAudioCodecClientSession final
    : public ServiceFramework<IHardwareAudioCodecClientSession> {
public:
    explicit IHardwareAudioCodecClientSession(Core::System& system_)
        : ServiceFramework{system_, "IHardwareAudioCodecClientSession"} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, &IHardwareAudioCodecClientSession::GetInstanceWorkBufferSize, "GetInstanceWorkBufferSize"},
            {1, &IHardwareAudioCodecClientSession::GetManagerWorkBufferSize, "GetManagerWorkBufferSize"},
            {10, &IHardwareAudioCodecClientSession::OpenManagerSession, "OpenManagerSession"},
        };
        // clang-format on
        RegisterHandlers(functions);
    }

    ~IHardwareAudioCodecClientSession() override = default;

private:
    void GetInstanceWorkBufferSize(HLERequestContext& ctx) {
        const auto param_buf = ctx.ReadBuffer();
        static bool logged = false;
        if (!logged) {
            logged = true;
            LOG_INFO(Service_Audio,
                     "hwacod ClientSession::GetInstanceWorkBufferSize (cmd=0) buf_size={:#x} -> "
                     "0x10000",
                     param_buf.size());
        }
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(0x10000U);
    }

    void GetManagerWorkBufferSize(HLERequestContext& ctx) {
        IPC::RequestParser rp{ctx};
        const u32 max_io_buffer_count = rp.Pop<u32>();
        const u32 work_buffer_size =
            Common::AlignUp(0x1000U + std::min<u32>(max_io_buffer_count, 4096U) * 0x100U, 0x1000U);
        static bool logged = false;
        if (!logged) {
            logged = true;
            LOG_INFO(Service_Audio,
                     "hwacod ClientSession::GetManagerWorkBufferSize (cmd=1) "
                     "max_io_buffer_count={} -> {:#x}",
                     max_io_buffer_count, work_buffer_size);
        }
        IPC::ResponseBuilder rb{ctx, 3};
        rb.Push(ResultSuccess);
        rb.Push<u32>(work_buffer_size);
    }

    void OpenManagerSession(HLERequestContext& ctx) {
        std::array<u32, 32> w{};
        u32 copy_handles = 0;
        u32 move_handles = 0;
        const u32 avail = ReadNx2PayloadWords(ctx, w, copy_handles, move_handles);

        Kernel::KTransferMemory* tmem_ptr = nullptr;
        u64 tmem_addr = 0ULL;
        u64 tmem_size = (static_cast<u64>(w[25]) << 32) | w[24];
        if (copy_handles >= 1U) {
            auto tmem_obj = ctx.GetObjectFromHandle<Kernel::KTransferMemory>(ctx.GetCopyHandle(0));
            if (tmem_obj.IsNotNull()) {
                Kernel::KTransferMemory* raw = tmem_obj.GetPointerUnsafe();
                if (raw != nullptr && raw->Open(system.Kernel())) {
                    tmem_ptr = raw;
                    tmem_addr = GetInteger(raw->GetSourceAddress());
                    if (tmem_size == 0ULL) {
                        tmem_size = raw->GetSize();
                    }
                }
            }
        }

        ManagerSharedConfig config{};
        config.tmem_addr = tmem_addr;
        config.tmem_size = tmem_size;
        config.guest_buf_addr = (static_cast<u64>(w[27]) << 32) | w[26];
        config.guest_buf_size = (static_cast<u64>(w[29]) << 32) | w[28];
        config.io_pool_offset = w[9];
        config.io_pool_size = w[8];
        config.result_ring_offset = w[11];
        config.result_ring_size = w[10];
        config.io_in_buf_size = w[15];
        config.io_out_buf_size = w[16];
        config.max_io_buffer_count = w[17];
        config.slot_count = (config.max_io_buffer_count > 0U) ? (config.max_io_buffer_count + 1U)
                                                               : 0U;

        if (config.guest_buf_addr != 0ULL && config.guest_buf_size > 0ULL) {
            config.io_base_addr = config.guest_buf_addr + config.io_pool_offset;
            config.ring_addr = config.guest_buf_addr + config.result_ring_offset;
            config.buf_end = config.guest_buf_addr + config.guest_buf_size;
        } else if (tmem_addr != 0ULL && tmem_size > 0ULL) {
            config.io_pool_offset = 0U;
            config.result_ring_offset = w[6];
            config.result_ring_size = w[5];
            config.io_base_addr = tmem_addr;
            config.ring_addr = tmem_addr + config.result_ring_offset;
            config.buf_end = tmem_addr + tmem_size;
        }

        static bool logged = false;
        if (!logged) {
            logged = true;
            LOG_INFO(Service_Audio,
                     "hwacod ClientSession::OpenManagerSession (cmd=10) avail={} copy={} "
                     "tmem={:#x}+{:#x} guest={:#x}+{:#x} io_off={:#x} io_in={:#x} io_out={:#x} "
                     "ring_off={:#x} ring_sz={:#x} io_cnt={} slots={}",
                     avail, copy_handles, config.tmem_addr, config.tmem_size,
                     config.guest_buf_addr, config.guest_buf_size, config.io_pool_offset,
                     config.io_in_buf_size, config.io_out_buf_size, config.result_ring_offset,
                     config.result_ring_size, config.max_io_buffer_count, config.slot_count);
        }

        constexpr u32 out_value = 1U;
        auto session = std::make_shared<IHardwareAudioCodecManagerSession>(system, tmem_ptr, config);

        IPC::ResponseBuilder rb{ctx, 3, 1, 1};
        rb.Push(ResultSuccess);
        rb.Push<u32>(out_value);
        rb.PushCopyObjects(ctx, session->GetEvent());
        rb.PushIpcInterface<IHardwareAudioCodecManagerSession>(ctx, std::move(session));
    }
};

IHardwareOpusDecoderManager::IHardwareOpusDecoderManager(Core::System& system_)
    : ServiceFramework{system_, "hwopus"}, system{system_}, impl{system} {
    // clang-format off
    static const FunctionInfo functions[] = {
        {0, D<&IHardwareOpusDecoderManager::OpenHardwareOpusDecoder>, "OpenHardwareOpusDecoder"},
        {1, D<&IHardwareOpusDecoderManager::GetWorkBufferSize>, "GetWorkBufferSize"},
        {2, D<&IHardwareOpusDecoderManager::OpenHardwareOpusDecoderForMultiStream>, "OpenOpusDecoderForMultiStream"},
        {3, D<&IHardwareOpusDecoderManager::GetWorkBufferSizeForMultiStream>, "GetWorkBufferSizeForMultiStream"},
        {4, D<&IHardwareOpusDecoderManager::OpenHardwareOpusDecoderEx>, "OpenHardwareOpusDecoderEx"},
        {5, D<&IHardwareOpusDecoderManager::GetWorkBufferSizeEx>, "GetWorkBufferSizeEx"},
        {6, D<&IHardwareOpusDecoderManager::OpenHardwareOpusDecoderForMultiStreamEx>, "OpenHardwareOpusDecoderForMultiStreamEx"},
        {7, D<&IHardwareOpusDecoderManager::GetWorkBufferSizeForMultiStreamEx>, "GetWorkBufferSizeForMultiStreamEx"},
        {8, D<&IHardwareOpusDecoderManager::GetWorkBufferSizeExEx>, "GetWorkBufferSizeExEx"},
        {9, D<&IHardwareOpusDecoderManager::GetWorkBufferSizeForMultiStreamExEx>, "GetWorkBufferSizeForMultiStreamExEx"},
        {100, &IHardwareOpusDecoderManager::GetHardwareOpusDecoderManager, "GetHardwareOpusDecoderManager"},
    };
    // clang-format on
    RegisterHandlers(functions);
}

IHardwareOpusDecoderManager::~IHardwareOpusDecoderManager() = default;

Result IHardwareOpusDecoderManager::OpenHardwareOpusDecoder(
    Out<SharedPointer<IHardwareOpusDecoder>> out_decoder, OpusParameters params, u32 tmem_size,
    InCopyHandle<Kernel::KTransferMemory> tmem_handle) {
    LOG_DEBUG(Service_Audio, "sample_rate {} channel_count {} transfer_memory_size {:#x}",
              params.sample_rate, params.channel_count, tmem_size);

    auto decoder{std::make_shared<IHardwareOpusDecoder>(system, impl.GetHardwareOpus())};
    OpusParametersEx ex{
        .sample_rate = params.sample_rate,
        .channel_count = params.channel_count,
        .use_large_frame_size = false,
    };
    R_TRY(decoder->Initialize(ex, tmem_handle.Get(), tmem_size));

    *out_decoder = decoder;
    R_SUCCEED();
}

Result IHardwareOpusDecoderManager::GetWorkBufferSize(Out<u32> out_size, OpusParameters params) {
    R_TRY(impl.GetWorkBufferSize(params, *out_size));
    LOG_DEBUG(Service_Audio, "sample_rate {} channel_count {} -- returned size {:#x}",
              params.sample_rate, params.channel_count, *out_size);
    R_SUCCEED();
}

Result IHardwareOpusDecoderManager::OpenHardwareOpusDecoderForMultiStream(
    Out<SharedPointer<IHardwareOpusDecoder>> out_decoder,
    InLargeData<OpusMultiStreamParameters, BufferAttr_HipcPointer> params, u32 tmem_size,
    InCopyHandle<Kernel::KTransferMemory> tmem_handle) {
    LOG_DEBUG(Service_Audio,
              "sample_rate {} channel_count {} total_stream_count {} stereo_stream_count {} "
              "transfer_memory_size {:#x}",
              params->sample_rate, params->channel_count, params->total_stream_count,
              params->stereo_stream_count, tmem_size);

    auto decoder{std::make_shared<IHardwareOpusDecoder>(system, impl.GetHardwareOpus())};

    OpusMultiStreamParametersEx ex{
        .sample_rate = params->sample_rate,
        .channel_count = params->channel_count,
        .total_stream_count = params->total_stream_count,
        .stereo_stream_count = params->stereo_stream_count,
        .use_large_frame_size = false,
        .mappings{},
    };
    std::memcpy(ex.mappings.data(), params->mappings.data(), sizeof(params->mappings));
    R_TRY(decoder->Initialize(ex, tmem_handle.Get(), tmem_size));

    *out_decoder = decoder;
    R_SUCCEED();
}

Result IHardwareOpusDecoderManager::GetWorkBufferSizeForMultiStream(
    Out<u32> out_size, InLargeData<OpusMultiStreamParameters, BufferAttr_HipcPointer> params) {
    R_TRY(impl.GetWorkBufferSizeForMultiStream(*params, *out_size));
    LOG_DEBUG(Service_Audio, "size {:#x}", *out_size);
    R_SUCCEED();
}

Result IHardwareOpusDecoderManager::OpenHardwareOpusDecoderEx(
    Out<SharedPointer<IHardwareOpusDecoder>> out_decoder, OpusParametersEx params, u32 tmem_size,
    InCopyHandle<Kernel::KTransferMemory> tmem_handle) {
    LOG_DEBUG(Service_Audio, "sample_rate {} channel_count {} transfer_memory_size {:#x}",
              params.sample_rate, params.channel_count, tmem_size);

    auto decoder{std::make_shared<IHardwareOpusDecoder>(system, impl.GetHardwareOpus())};
    R_TRY(decoder->Initialize(params, tmem_handle.Get(), tmem_size));

    *out_decoder = decoder;
    R_SUCCEED();
}

Result IHardwareOpusDecoderManager::GetWorkBufferSizeEx(Out<u32> out_size,
                                                        OpusParametersEx params) {
    R_TRY(impl.GetWorkBufferSizeEx(params, *out_size));
    LOG_DEBUG(Service_Audio, "size {:#x}", *out_size);
    R_SUCCEED();
}

Result IHardwareOpusDecoderManager::OpenHardwareOpusDecoderForMultiStreamEx(
    Out<SharedPointer<IHardwareOpusDecoder>> out_decoder,
    InLargeData<OpusMultiStreamParametersEx, BufferAttr_HipcPointer> params, u32 tmem_size,
    InCopyHandle<Kernel::KTransferMemory> tmem_handle) {
    LOG_DEBUG(Service_Audio,
              "sample_rate {} channel_count {} total_stream_count {} stereo_stream_count {} "
              "use_large_frame_size {}"
              "transfer_memory_size {:#x}",
              params->sample_rate, params->channel_count, params->total_stream_count,
              params->stereo_stream_count, params->use_large_frame_size, tmem_size);

    auto decoder{std::make_shared<IHardwareOpusDecoder>(system, impl.GetHardwareOpus())};

    R_TRY(decoder->Initialize(*params, tmem_handle.Get(), tmem_size));

    *out_decoder = decoder;
    R_SUCCEED();
}

Result IHardwareOpusDecoderManager::GetWorkBufferSizeForMultiStreamEx(
    Out<u32> out_size, InLargeData<OpusMultiStreamParametersEx, BufferAttr_HipcPointer> params) {
    R_TRY(impl.GetWorkBufferSizeForMultiStreamEx(*params, *out_size));
    LOG_DEBUG(Service_Audio,
              "sample_rate {} channel_count {} total_stream_count {} stereo_stream_count {} "
              "use_large_frame_size {} -- returned size {:#x}",
              params->sample_rate, params->channel_count, params->total_stream_count,
              params->stereo_stream_count, params->use_large_frame_size, *out_size);
    R_SUCCEED();
}

Result IHardwareOpusDecoderManager::GetWorkBufferSizeExEx(Out<u32> out_size,
                                                          OpusParametersEx params) {
    R_TRY(impl.GetWorkBufferSizeExEx(params, *out_size));
    LOG_DEBUG(Service_Audio, "size {:#x}", *out_size);
    R_SUCCEED();
}

Result IHardwareOpusDecoderManager::GetWorkBufferSizeForMultiStreamExEx(
    Out<u32> out_size, InLargeData<OpusMultiStreamParametersEx, BufferAttr_HipcPointer> params) {
    R_TRY(impl.GetWorkBufferSizeForMultiStreamExEx(*params, *out_size));
    LOG_DEBUG(Service_Audio, "size {:#x}", *out_size);
    R_SUCCEED();
}

void IHardwareOpusDecoderManager::GetHardwareOpusDecoderManager(HLERequestContext& ctx) {
    LOG_DEBUG(Service_Audio, "Switch 2 hwopus cmd 100 GetHardwareOpusDecoderManager called");
    IPC::ResponseBuilder rb{ctx, 2, 0, 1};
    rb.Push(ResultSuccess);
    rb.PushIpcInterface<IHardwareAudioCodecClientSession>(ctx, system);
}

} // namespace Service::Audio
