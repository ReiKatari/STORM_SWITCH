#include <algorithm>
#include <chrono>
#include <cstring>
#include <thread>
#include <vector>

#include "common/compat_registry.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/file_sys/common_funcs.h"
#include "core/file_sys/errors.h"
#include "core/hle/service/cmif_serialization.h"
#include "core/hle/service/ipc_helpers.h"
#include "core/hle/service/filesystem/fsp/fs_i_storage.h"

namespace Service::FileSystem {

IStorage::IStorage(Core::System& system_, FileSys::VirtualFile backend_)
    : ServiceFramework{system_, "IStorage"}, backend(std::move(backend_)) {
    // C-01: Unthrottled native storage speed by default. Enable cartridge speed emulation only
    // when explicitly configured (globally or per-game profile) or for confirmed timing-race titles.
    if (Settings::values.emulate_cartridge_speed.GetValue()) {
        bytes_per_second = Settings::CurrentProgramIsSwitch2()
                               ? Switch2CartridgeReadBytesPerSecond
                               : ReadBytesPerSecond;
    } else if (Settings::CurrentProgramIsSwitch2() &&
               Common::Compat::HasQuirk(system.GetApplicationProcessProgramID(),
                                        Common::Compat::Quirk::ThrottleSwitch2CartridgeReads)) {
        bytes_per_second = AgeOfImprisonmentReadBytesPerSecond;
    }
    static const FunctionInfo functions[] = {
        {0, D<&IStorage::Read>, "Read"},
        {1, D<&IStorage::Write>, "Write"},
        {2, D<&IStorage::Flush>, "Flush"},
        {3, D<&IStorage::SetSize>, "SetSize"},
        {4, D<&IStorage::GetSize>, "GetSize"},
        {5, D<&IStorage::OperateRange>, "OperateRange"},
        {6, &IStorage::BatchRead, "BatchRead"},
    };
    RegisterHandlers(functions);
}

Result IStorage::Read(
    OutBuffer<BufferAttr_HipcMapAlias | BufferAttr_HipcMapTransferAllowsNonSecure | BufferAttr_HipcAutoSelect | BufferAttr_HipcPointer> out_bytes,
    s64 offset, s64 length) {
    if (!backend) {
        LOG_ERROR(Service_FS, "IStorage::Read: backend is null! Returning ResultTargetNotFound (offset={:#x}, length={})", offset, length);
        R_RETURN(FileSys::ResultTargetNotFound);
    }
    if (length < 0) {
        LOG_ERROR(Service_FS, "IStorage::Read: invalid length {}! Returning ResultInvalidSize", length);
        R_RETURN(FileSys::ResultInvalidSize);
    }
    if (offset < 0) {
        LOG_ERROR(Service_FS, "IStorage::Read: invalid offset {:#x}! Returning ResultInvalidOffset", offset);
        R_RETURN(FileSys::ResultInvalidOffset);
    }

    if (length == 0 || out_bytes.empty()) {
        R_SUCCEED();
    }
    if (out_bytes.data() == nullptr && length > 0) {
        LOG_ERROR(Service_FS, "IStorage::Read: out_bytes.data() is null for length={}! Returning ResultNullptrArgument (0x2F5E02)", length);
        R_RETURN(FileSys::ResultNullptrArgument);
    }

    if (bytes_per_second > 0) {
        const auto now = std::chrono::steady_clock::now();
        if (now < next_read_tick) {
            std::this_thread::sleep_for(next_read_tick - now);
        }
        next_read_tick = std::chrono::steady_clock::now() +
                         std::chrono::nanoseconds{std::min(length, MaxChargedReadSize) *
                                                  1'000'000'000 / bytes_per_second};
    }

    const std::size_t to_read = std::min<std::size_t>(static_cast<std::size_t>(length), out_bytes.size());
    const std::size_t read_bytes = backend->Read(out_bytes.data(), to_read, offset);
#ifdef _DEBUG
    if (offset == 0 || length <= 128) {
        std::string hex_preview;
        const std::size_t preview_len = std::min<std::size_t>(read_bytes, 16);
        for (std::size_t i = 0; i < preview_len; ++i) {
            hex_preview += fmt::format("{:02X} ", out_bytes[i]);
        }
        LOG_TRACE(Service_FS, "IStorage::Read: backend='{}' offset={:#x} length={} read_bytes={} data=[{}]",
                  backend->GetName(), offset, length, read_bytes, hex_preview);
    } else {
        LOG_TRACE(Service_FS, "IStorage::Read: backend='{}' offset={:#x} length={} read_bytes={}",
                  backend->GetName(), offset, length, read_bytes);
    }
#endif
    if (read_bytes < static_cast<std::size_t>(length)) {
        LOG_WARNING(Service_FS, "IStorage::Read: short read for '{}'! Requested {}, read {}. Zero-filling remainder.",
                    backend->GetName(), length, read_bytes);
        if (out_bytes.size() >= static_cast<std::size_t>(length)) {
            std::memset(out_bytes.data() + read_bytes, 0, length - read_bytes);
        }
    }

    R_SUCCEED();
}

Result IStorage::GetSize(Out<u64> out_size) {
    R_UNLESS(backend != nullptr, FileSys::ResultTargetNotFound);
    *out_size = backend->GetSize();

    LOG_TRACE(Service_FS, "IStorage::GetSize: backend='{}' size={}", backend->GetName(), *out_size);

    R_SUCCEED();
}

Result IStorage::Write(
    InBuffer<BufferAttr_HipcMapAlias | BufferAttr_HipcMapTransferAllowsNonSecure | BufferAttr_HipcAutoSelect | BufferAttr_HipcPointer> buffer,
    s64 offset, s64 length) {
    LOG_WARNING(Service_FS, "IStorage::Write called on read-only storage!");
    R_RETURN(FileSys::ResultWriteNotPermitted);
}

Result IStorage::Flush() {
    R_SUCCEED();
}

Result IStorage::SetSize(s64 size) {
    R_RETURN(FileSys::ResultUnsupportedSetSizeForIndirectStorage);
}

Result IStorage::OperateRange(Out<FsRangeInfo> out_info, u32 operation_type, s64 offset, s64 size) {
    LOG_DEBUG(Service_FS, "IStorage::OperateRange: op={}, offset={:#x}, size={}", operation_type, offset, size);
    FsRangeInfo info{};
    info.speed_emulation_type = bytes_per_second > 0 ? 1 : 0;
    *out_info = info;
    R_SUCCEED();
}

void IStorage::BatchRead(HLERequestContext& ctx) {
    if (!backend) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(FileSys::ResultTargetNotFound);
        return;
    }

    auto throttle_read = [this](s64 total_len) {
        if (bytes_per_second > 0 && total_len > 0) {
            const auto now = std::chrono::steady_clock::now();
            if (now < next_read_tick) {
                std::this_thread::sleep_for(next_read_tick - now);
            }
            next_read_tick = std::chrono::steady_clock::now() +
                             std::chrono::nanoseconds{std::min(total_len, MaxChargedReadSize) *
                                                      1'000'000'000 / bytes_per_second};
        }
    };

    // Scatter-gather mode: input buffer carries range descriptors ({offset, size} or {offset, size, dst_offset}).
    if (ctx.CanReadBuffer()) {
        const auto ranges_buf = ctx.ReadBuffer();
        if (!ctx.CanWriteBuffer()) {
            IPC::ResponseBuilder rb{ctx, 2};
            rb.Push(FileSys::ResultNullptrArgument);
            return;
        }
        const std::size_t out_size = ctx.GetWriteBufferSize();
        std::vector<u8> out_buf(out_size, 0);
        s64 total_read = 0;

        if (ranges_buf.size() >= 24 && (ranges_buf.size() % 24) == 0 &&
            (ranges_buf.size() % 16) != 0) {
            struct ScatterRangeEx {
                s64 offset;
                s64 size;
                u64 dst_offset;
            };
            const std::size_t count = ranges_buf.size() / sizeof(ScatterRangeEx);
            for (std::size_t i = 0; i < count; ++i) {
                ScatterRangeEx r{};
                std::memcpy(&r, ranges_buf.data() + i * sizeof(ScatterRangeEx), sizeof(r));
                if (r.offset < 0 || r.size < 0) {
                    IPC::ResponseBuilder rb{ctx, 2};
                    rb.Push(r.offset < 0 ? FileSys::ResultInvalidOffset : FileSys::ResultInvalidSize);
                    return;
                }
                if (r.size == 0 || r.dst_offset >= out_size) {
                    continue;
                }
                const std::size_t to_read = std::min<std::size_t>(
                    static_cast<std::size_t>(r.size), out_size - static_cast<std::size_t>(r.dst_offset));
                total_read += static_cast<s64>(
                    backend->Read(out_buf.data() + r.dst_offset, to_read, r.offset));
            }
        } else {
            struct ScatterRange {
                s64 offset;
                s64 size;
            };
            const std::size_t count = ranges_buf.size() / sizeof(ScatterRange);
            std::size_t cursor = 0;
            for (std::size_t i = 0; i < count && cursor < out_size; ++i) {
                ScatterRange r{};
                std::memcpy(&r, ranges_buf.data() + i * sizeof(ScatterRange), sizeof(r));
                if (r.offset < 0 || r.size < 0) {
                    IPC::ResponseBuilder rb{ctx, 2};
                    rb.Push(r.offset < 0 ? FileSys::ResultInvalidOffset : FileSys::ResultInvalidSize);
                    return;
                }
                if (r.size == 0) {
                    continue;
                }
                const std::size_t to_read =
                    std::min<std::size_t>(static_cast<std::size_t>(r.size), out_size - cursor);
                total_read +=
                    static_cast<s64>(backend->Read(out_buf.data() + cursor, to_read, r.offset));
                cursor += to_read;
            }
        }

        throttle_read(total_read);
        ctx.WriteBuffer(out_buf);
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
        return;
    }

    // Legacy single-range BatchRead(offset, length)
    IPC::RequestParser rp{ctx};
    const s64 offset = rp.Pop<s64>();
    const s64 length = rp.Pop<s64>();
    LOG_DEBUG(Service_FS, "IStorage::BatchRead (HOS 23.0.0+): offset={:#x}, length={}", offset,
              length);
    if (length < 0) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(FileSys::ResultInvalidSize);
        return;
    }
    if (offset < 0) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(FileSys::ResultInvalidOffset);
        return;
    }
    if (length == 0 || !ctx.CanWriteBuffer()) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(ResultSuccess);
        return;
    }

    throttle_read(length);
    const std::size_t to_read =
        std::min<std::size_t>(static_cast<std::size_t>(length), ctx.GetWriteBufferSize());
    std::vector<u8> out_buf(to_read, 0);
    backend->Read(out_buf.data(), to_read, offset);
    ctx.WriteBuffer(out_buf);
    IPC::ResponseBuilder rb{ctx, 2};
    rb.Push(ResultSuccess);
}

} // namespace Service::FileSystem
