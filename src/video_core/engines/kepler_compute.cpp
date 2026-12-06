// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <bit>
#include <bitset>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include "common/assert.h"
#include "common/logging.h"
#include "common/settings.h"
#include "shader_recompiler/exception.h"
#include "core/core.h"
#include "video_core/engines/fermi_2d.h"
#include "video_core/engines/kepler_compute.h"
#include "video_core/engines/native_upscale.h"
#include "video_core/oot_network.h"
#include "video_core/fire_emblem_upscale.h"
#include "video_core/engines/maxwell_3d.h"
#include "video_core/memory_manager.h"
#ifdef ARCHITECTURE_x86_64
#include "video_core/macro_turing_jit.h"
#endif
#include "video_core/native_query_trace.h"
#include "video_core/nx2.h"
#include "video_core/rasterizer_interface.h"
#include "video_core/textures/decoders.h"

namespace Tegra::Engines {

KeplerCompute::KeplerCompute(MemoryManager& memory_manager_)
    : memory_manager{memory_manager_}
    , upload_state{memory_manager, regs.upload}
{
    execution_mask.reset();
    execution_mask[KEPLER_COMPUTE_REG_INDEX(exec_upload)] = true;
    execution_mask[KEPLER_COMPUTE_REG_INDEX(data_upload)] = true;
    execution_mask[KEPLER_COMPUTE_REG_INDEX(launch)] = true;
    // Everything ProcessNativeMethod acts on besides storing the value; the QMD and 0x5a
    // trace range too while native draw diagnostics trace it.
    native_plain_methods.set();
    for (const u32 method : {0x45U, 0x46U, 0x47U, 0x48U, 0xaeU, 0xafU, 0xb0U, 0x107U,
                             0x154U, 0x155U, 0x156U, 0x157U, 0x158U, 0x159U, 0x15aU,
                             0x15bU, 0x15cU, 0x15dU, 0x37bU, 0x6c3U,
                             static_cast<u32>(KEPLER_COMPUTE_REG_INDEX(exec_upload)),
                             static_cast<u32>(KEPLER_COMPUTE_REG_INDEX(data_upload))}) {
        native_plain_methods[method] = false;
    }
    static const bool native_draw_diag_ctor = std::getenv("EDEN_NATIVE_DRAW_DIAGNOSTICS") != nullptr;
    if (native_draw_diag_ctor) {
        native_plain_methods[0x5a] = false;
        for (u32 method = 0xc6; method <= 0x108; ++method) {
            native_plain_methods[method] = false;
        }
    }
}

KeplerCompute::~KeplerCompute() = default;

void KeplerCompute::BindRasterizer(VideoCore::RasterizerInterface* rasterizer_) {
    rasterizer = rasterizer_;
    upload_state.BindRasterizer(rasterizer);
}

void KeplerCompute::ConsumeSinkImpl(Core::System& system) {
    for (auto [method, value] : method_sink) {
        if (method < Regs::NUM_REGS) {
            regs.reg_array[method] = value;
        }
    }
    method_sink.clear();
}

bool KeplerCompute::ProcessNativeMethod(Core::System& system, u32 method, u32 argument, bool is_last_call) {
    if (native_context) {
        if (method == 0x45 || method == 0x47) native_compute_uploaded = true;
        native_macro = native_compute_uploaded ? &native_context->compute_engine : &native_context->engine;
        native_macro_positions = native_compute_uploaded ? std::span<u32>{native_context->compute_positions} : std::span<u32>{native_context->positions};
    }
    if (method >= native_registers.size()) {
        LOG_ERROR(HW_GPU, "Native compute method out of range: {:#x}", method);
        return true;
    }
    if (method >= 0xe00) {
        if (!native_executing_macro) {
            if (method & 1) { LOG_ERROR(HW_GPU, "Native compute macro starts on argument method"); return true; }
            native_executing_macro = method;
        }
        native_parameters.push_back(argument);
        if (!is_last_call) return true;
        const u32 entry = ((*native_executing_macro - 0xe00) / 2) % native_macro_positions.size();
        native_executing_macro.reset();
        const u32 start = native_macro_positions[entry];
        const auto emit = [&](u32 address, u32 value) {
            static u32 diagnostic_writes{};
            if (diagnostic_writes++ < 4096) LOG_DEBUG(HW_GPU, "Native compute MME emit method={:#x}, value={:#x}", address, value);
            if (((address >= 0x154 && address <= 0x15d) || address == 0x37b) &&
                native_macro->HandleNativeDmaMethod(memory_manager, rasterizer, address, value,
                                                    &native_parameters)) [[unlikely]] {
                return true;
            }
            if (address >= 0xe00) return false;
            CallMethod(system, address, value, true);
            return true;
        };
#ifdef ARCHITECTURE_x86_64
        // Compiled macro code, as for 3D macros (macro_turing_jit.h); EDEN_NX2_MME_JIT=0 off.
        static const bool use_jit = [] {
            const char* value = std::getenv("EDEN_NX2_MME_JIT");
            return value == nullptr || value[0] != '0';
        }();
        if (use_jit) {
            if (!native_macro->native_jit) {
                native_macro->native_jit = std::make_shared<TuringMacroJit>();
            }
            native_macro->native_jit->Prepare(native_macro->native_code,
                                              native_macro->native_code_generation);
            const auto result = native_macro->native_jit->Execute(
                start, native_parameters,
                std::span<u32>{native_macro->native_interpreter.dram},
                [&](u32 address) { return address < native_registers.size() ? native_registers[address] : 0U; },
                emit);
            if (!result.success) {
                static u32 mme_jit_warns{};
                if (mme_jit_warns++ < 16) {
                    LOG_WARNING(HW_GPU, "Native compute MME (JIT) skipped: start={:#x}, pc={:#x}, consumed={}/{}, error={}",
                                start, result.pc, result.consumed, native_parameters.size(), result.error);
                }
            }
            native_parameters.clear();
            return true;
        }
#endif
        const auto result = native_macro->native_interpreter.Execute(native_macro->native_code,
            start, native_parameters,
            [&](u32 address) { return address < native_registers.size() ? native_registers[address] : 0U; },
            emit);
        if (!result.success) {
            static const bool native_draw_diag_mme = std::getenv("EDEN_NATIVE_DRAW_DIAGNOSTICS") != nullptr;
            if (native_draw_diag_mme) {
                std::ofstream dump("native-compute-mme.bin", std::ios::binary);
                dump.write(reinterpret_cast<const char*>(native_macro->native_code.data()), sizeof(native_macro->native_code));
            }
            static u32 mme_interp_warns{};
            if (mme_interp_warns++ < 16) {
                LOG_WARNING(HW_GPU, "Native compute MME skipped: start={:#x}, pc={:#x}, consumed={}/{}, error={}, parameters={:08x}",
                    native_macro_positions[entry], result.pc, result.consumed, native_parameters.size(), result.error,
                    fmt::join(native_parameters, ","));
            }
        }
        native_parameters.clear();
        return true;
    }
    native_registers[method] = argument;
    if (((method >= 0x154 && method <= 0x15d) || method == 0x37b) &&
        native_macro->HandleNativeDmaMethod(memory_manager, rasterizer, method, argument, nullptr)) [[unlikely]] {
        return true;
    }
    if (method == 0x5a || (method >= 0xc6 && method <= 0x108)) {
        VideoCommon::TraceNativeQuery(12, memory_manager.GetID(), method, 0, 0, argument, 0);
    }
    if (method == 0x107) {
        const GPUVAddr address = ((GPUVAddr{native_registers[0xc6]} << 32) |
            native_registers[0xc7]) << 8;
        const GPUVAddr program = (GPUVAddr{native_registers[0xc8 + 49] & 0x1ffff} << 32) |
            native_registers[0xc8 + 48];
        const u32 control = native_registers[0xa7];
        LOG_DEBUG(HW_GPU, "Native inline QMD: address={:#x}, program={:#x}, control={:#x}, grid={}/{}/{}",
            address, program, control, native_registers[0xc8 + 12],
            native_registers[0xc8 + 13] & 0xffff, native_registers[0xc8 + 14] & 0xffff);
        static const bool native_draw_diag_iqmd = std::getenv("EDEN_NATIVE_DRAW_DIAGNOSTICS") != nullptr;
        if (native_draw_diag_iqmd) [[unlikely]] {
            std::ofstream dump("native-inline-qmd.bin", std::ios::binary);
            dump.write(reinterpret_cast<const char*>(native_registers.data() + 0xc8), 256);
            std::ofstream registers("native-inline-compute-registers.bin", std::ios::binary);
            registers.write(reinterpret_cast<const char*>(native_registers.data()), sizeof(native_registers));
            if (memory_manager.IsFullyMappedRange(program, 0x10000)) {
                std::vector<u8> code(0x10000);
                memory_manager.ReadBlockUnsafe(program, code.data(), code.size());
                std::ofstream shader("native-inline-compute-shader.bin", std::ios::binary);
                shader.write(reinterpret_cast<const char*>(code.data()), code.size());
            }
        }
        if (!memory_manager.IsFullyMappedRange(address, 256)) {
            native_macro->native_execution_failed = true;
            LOG_ERROR(HW_GPU, "Unmapped native inline QMD destination");
            return true;
        }
        rasterizer->AccelerateInlineToMemory(address, 256,
            std::span<const u8>{reinterpret_cast<const u8*>(native_registers.data() + 0xc8), 256});
        if ((control & (1U << 24)) || !(native_registers[0xcc] & (1U << 12))) {
            const u32 previous = native_registers[0xad];
            native_registers[0xad] = static_cast<u32>(address >> 8);
            ProcessNativeMethod(system, 0xb0, 3, true);
            native_registers[0xad] = previous;
        }
        return true;
    }
    switch (method) {
    case 0x45: native_macro->ClearCode(argument); return true;
    case 0x46: native_macro->AddCode(0, argument); return true;
    case 0x47: native_bind_pointer = argument; return true;
    case 0x48:
        if (native_bind_pointer < native_macro_positions.size()) native_macro_positions[native_bind_pointer++] = argument;
        else LOG_ERROR(HW_GPU, "Native compute macro bind out of bounds");
        return true;
    case 0xae: case 0xaf: case 0xb0: {
        const GPUVAddr qmd_address = GPUVAddr{native_registers[0xad]} << 8;
        VideoCommon::TraceNativeQuery(9, memory_manager.GetID(), qmd_address,
            memory_manager.GpuToCpuAddress(qmd_address).value_or(0), method, argument, 0);
        if (method == 0xae || (method == 0xaf && !(argument & 2)) ||
            (method == 0xb0 && ((argument & 15) == 0 || (argument & 15) == 1))) return true;
        static const bool native_draw_diag_inc = std::getenv("EDEN_NATIVE_DRAW_DIAGNOSTICS") != nullptr;
        if (native_draw_diag_inc && (argument & 15) == 12) [[unlikely]] {
            static u32 captured{};
            if (captured++ == 0 && memory_manager.IsFullyMappedRange(qmd_address, 256)) {
                std::array<u32, 64> descriptor{};
                memory_manager.ReadBlockUnsafe(qmd_address, descriptor.data(), sizeof(descriptor));
                std::ofstream dump("native-increment-qmd.bin", std::ios::binary);
                dump.write(reinterpret_cast<const char*>(descriptor.data()), sizeof(descriptor));
                LOG_WARNING(HW_GPU, "Native increment dependency descriptor: address={:#x}, words={:08x}",
                    qmd_address, fmt::join(descriptor, ","));
            }
        }
        const auto error = native_qmd.Signal(qmd_address, argument,
            [&](u64 address, NativeQmdScheduler::Descriptor& descriptor) {
                if (!memory_manager.IsFullyMappedRange(address, sizeof(descriptor))) return false;
                if (rasterizer != nullptr &&
                    memory_manager.IsMemoryDirty(address, sizeof(descriptor), VideoCommon::CacheType::BufferCache)) {
                    memory_manager.FlushRegion(address, sizeof(descriptor), VideoCommon::CacheType::BufferCache);
                }
                memory_manager.ReadBlockUnsafe(address, descriptor.data(), sizeof(descriptor));
                static constexpr std::array<u32, 2> ReleaseSlotBases{24U, 52U};
                for (u32 slot = 0; slot < 2; ++slot) {
                    const u32 base = ReleaseSlotBases[slot];
                    const u32 flags = descriptor[base + 1];
                    if (!(flags & (1U << 23))) continue;
                    const GPUVAddr destination = (GPUVAddr{flags & 0x1ffff} << 32) | descriptor[base];
                    VideoCommon::TraceNativeQuery(7 + slot, memory_manager.GetID(), destination,
                        memory_manager.GpuToCpuAddress(destination).value_or(0),
                        descriptor[4], descriptor[base + 2], flags);
                }
                return true;
            },
            [&](u64 address, u32 payload, u32 flags) {
                if (!memory_manager.IsFullyMappedRange(address, sizeof(payload))) return false;
                if (flags & (1U << 26)) {
                    rasterizer->SignalFence([this, address, payload] {
                        const u32 value = memory_manager.Read<u32>(address) + payload;
                        memory_manager.Write<u32>(address, value);
                        const auto cpu_addr = memory_manager.GpuToCpuAddress(address);
                        if (cpu_addr) {
                            Tegra::Nx2SemaphoreWaiters::Get().OnWrite(*cpu_addr, value);
                        }
                        if (const u64 mirror = Tegra::Nx2SemaphoreMirror(address);
                            mirror != 0 && memory_manager.IsFullyMappedRange(mirror, sizeof(value))) {
                            memory_manager.Write<u32>(mirror, value);
                            if (const auto mirror_cpu = memory_manager.GpuToCpuAddress(mirror)) {
                                Tegra::Nx2SemaphoreWaiters::Get().OnWrite(*mirror_cpu, value);
                            }
                        }

                        VideoCommon::TraceNativeQuery(1, memory_manager.GetID(), address,
                            cpu_addr.value_or(0), 0, value, 1U << 26);
                    });
                } else {
                    VideoCommon::QueryPropertiesFlags query_flags = VideoCommon::QueryPropertiesFlags::IsAFence;
                    if ((flags & (1U << 28)) || (flags & (1U << 27)) || (flags & (1U << 26))) {
                        query_flags |= VideoCommon::QueryPropertiesFlags::HasTimeout;
                    }
                    rasterizer->Query(address, VideoCommon::QueryType::Payload,
                        query_flags, payload, 0);
                    if (const u64 mirror = Tegra::Nx2SemaphoreMirror(address);
                        mirror != 0 && memory_manager.IsFullyMappedRange(mirror, sizeof(payload))) {
                        rasterizer->Query(mirror, VideoCommon::QueryType::Payload,
                            query_flags, payload, 0);
                    }
                }
                return true;
            }, [&](const auto& descriptor) { return DispatchNativeCompute(descriptor); });
        if (error.empty()) {
            LOG_DEBUG(HW_GPU, "Native QMD control action={:#x}, QMD={:#x}", argument, qmd_address);
            return true;
        }
        static u32 native_qmd_warns{};
        if (native_qmd_warns++ < 16) {
            LOG_WARNING(HW_GPU, "Native QMD skipped: {}", error);
        }
        static const bool native_draw_diag_skip = std::getenv("EDEN_NATIVE_DRAW_DIAGNOSTICS") != nullptr;
        if (native_draw_diag_skip) [[unlikely]] {
            std::array<u32, 128> qmd{};
            if (memory_manager.IsFullyMappedRange(qmd_address, sizeof(qmd))) {
                memory_manager.ReadBlockUnsafe(qmd_address, qmd.data(), sizeof(qmd));
                std::ofstream dump("native-qmd.bin", std::ios::binary);
                dump.write(reinterpret_cast<const char*>(qmd.data()), sizeof(qmd));
                std::ofstream macros("native-dispatch-mme.bin", std::ios::binary);
                macros.write(reinterpret_cast<const char*>(native_macro->native_code.data()), sizeof(native_macro->native_code));
                std::ofstream registers("native-dispatch-registers.bin", std::ios::binary);
                registers.write(reinterpret_cast<const char*>(native_registers.data()), sizeof(native_registers));
            }
        }
        return true;
    }
    default:
        // The inline upload register block is shared with the older class.
        if (method < Regs::NUM_REGS) regs.reg_array[method] = argument;
        return method != KEPLER_COMPUTE_REG_INDEX(exec_upload) && method != KEPLER_COMPUTE_REG_INDEX(data_upload);
    }
}

void KeplerCompute::CallMethod(Core::System& system, u32 method, u32 method_argument, bool is_last_call) {
    if (native_mode) {
        // Most of the compute class's register writes (QMD fields replayed by its macros for
        // each of thousands of dispatches a second) only store the value: ~4% of title 1's GPU
        // thread went through ProcessNativeMethod's checks for them.
        if (method < native_plain_methods.size() && native_plain_methods[method]) {
            native_registers[method] = method_argument;
            if (method < Regs::NUM_REGS) {
                regs.reg_array[method] = method_argument;
            }
            return;
        }
        if (ProcessNativeMethod(system, method, method_argument, is_last_call)) return;
    }
    if (method >= Regs::NUM_REGS) {
        LOG_ERROR(HW_GPU, "Compute register out of range: {:#x}", method);
        return;
    }

    regs.reg_array[method] = method_argument;

    switch (method) {
    case KEPLER_COMPUTE_REG_INDEX(exec_upload): {
        UploadInfo info{.upload_address = upload_address,
                        .exec_address = upload_state.ExecTargetAddress(),
                        .copy_size = upload_state.GetUploadSize(),
                        .was_dirty = upload_dirty};
        uploads.push_back(info);
        upload_state.ProcessExec(regs.exec_upload.linear != 0);
        break;
    }
    case KEPLER_COMPUTE_REG_INDEX(data_upload): {
        upload_address = current_dma_segment;
        upload_dirty = current_dirty;
        current_dirty = false;
        upload_state.ProcessData(method_argument, is_last_call);
        break;
    }
    case KEPLER_COMPUTE_REG_INDEX(launch): {
        const GPUVAddr launch_desc_loc = regs.launch_desc_loc.Address();

        for (auto& data : uploads) {
            if (data.exec_address >= launch_desc_loc) {
                const GPUVAddr offset = data.exec_address - launch_desc_loc;
                if (offset / sizeof(u32) == LAUNCH_REG_INDEX(grid_dim_x)) {
                    const bool source_dirty = memory_manager.IsMemoryDirty(data.upload_address, data.copy_size);
                    if (data.was_dirty || source_dirty) {
                        indirect_compute = {data.upload_address};
                    }
                }
            }
        }
        uploads.clear();
        ProcessLaunch();
        indirect_compute = std::nullopt;
        break;
    }
    default:
        break;
    }
}

void KeplerCompute::CallMultiMethod(Core::System& system, u32 method, const u32* base_start, u32 amount, u32 methods_pending) {
    if (native_mode) {
        for (u32 i = 0; i < amount; ++i) CallMethod(system, method, base_start[i], methods_pending - i <= 1);
        return;
    }
    switch (method) {
    case KEPLER_COMPUTE_REG_INDEX(data_upload):
        upload_address = current_dma_segment;
        upload_dirty = current_dirty;
        current_dirty = false;
        upload_state.ProcessData(base_start, amount);
        return;
    default:
        for (u32 i = 0; i < amount; i++) {
            CallMethod(system, method, base_start[i], methods_pending - i <= 1);
        }
        break;
    }
}

bool KeplerCompute::DispatchNativeCompute(const NativeQmdScheduler::Descriptor& qmd) {
    launch_description = {};
    launch_description.grid_dim_x.Assign(qmd[12]);
    launch_description.grid_dim_y.Assign(qmd[13] & 0xffff);
    launch_description.grid_dim_z.Assign(qmd[14] & 0xffff);
    launch_description.shared_alloc.Assign(qmd[17] & 0x3ffff);
    launch_description.block_dim_x.Assign(qmd[18] >> 16);
    launch_description.block_dim_y.Assign(qmd[19] & 0xffff);
    launch_description.block_dim_z.Assign(qmd[19] >> 16);
    launch_description.const_buffer_enable_mask.Assign(qmd[20] & 0xff);
    launch_description.local_pos_alloc.Assign(qmd[23] & 0xffffff);
    launch_description.local_crs_alloc.Assign(qmd[50] & 0xffffff);
    regs.code_loc.address_low = qmd[48];
    regs.code_loc.address_high = qmd[49] & 0x1ffff;
    for (u32 slot = 0; slot < NumConstBuffers; ++slot) {
        const u32 high = qmd[33 + slot * 2];
        auto& buffer = launch_description.const_buffer_config[slot];
        buffer.address_low = qmd[32 + slot * 2];
        buffer.address_high.Assign(high & 0x7fff);
        buffer.size.Assign(((high >> 19) & 0x1fff) << 4);
    }
    if (!launch_description.block_dim_x || !launch_description.block_dim_y || !launch_description.block_dim_z) {
        return true;
    }

    const GPUVAddr program_addr = regs.code_loc.Address();
    const u64 program_hdr =
        (program_addr != 0 && memory_manager.IsFullyMappedRange(program_addr, sizeof(u64)))
            ? memory_manager.Read<u64>(program_addr)
            : 0ULL;
    if (const auto it = rejected_native_compute.find(program_addr);
        it != rejected_native_compute.end() && it->second.first == program_hdr) {
        if (fe_prepass_programs.contains(program_addr)) {
            CaptureFireEmblemJitter();
            RememberDlssMotionVectors();
            return true;
        }
        if (it->second.second) {
            UpscaleInsteadOfNativeProgram();
        } else {
            RememberDlssMotionVectors();
            if (UpscaleInsteadOfNativeProgram()) {
                it->second.second = true;
            }
        }
        return true;
    }
    constexpr u64 OotProgramId = 0x0400486024DEC000ULL;
    if (!native_upscale_disabled &&
        (Settings::GetCurrentProgramID() & ~0x1FFFULL) == OotProgramId &&
        (launch_description.const_buffer_enable_mask & 1)) {
        const auto& cbuf = launch_description.const_buffer_config[0];
        const GPUVAddr cbuf_address = (GPUVAddr{cbuf.address_high} << 32) | cbuf.address_low;
        const auto image = [&](u32 offset) -> std::optional<Texture::TICEntry> {
            if (offset + sizeof(u32) > cbuf.size.Value() ||
                !memory_manager.IsFullyMappedRange(cbuf_address + offset, sizeof(u32))) {
                return std::nullopt;
            }
            const u32 handle = memory_manager.Read<u32>(cbuf_address + offset);
            if (handle == 0 || (handle & 0xfffff) > regs.tic.limit) {
                return std::nullopt;
            }
            return GetTICEntry(handle & 0xfffff);
        };
        const auto upscale_pair = [](const std::optional<Texture::TICEntry>& from,
                                     const std::optional<Texture::TICEntry>& to,
                                     bool same_format) {
            if (!from || !to || (same_format && from->format != to->format) ||
                from->Address() == 0 || to->Address() == 0 ||
                from->Address() == to->Address() || !from->IsBlockLinear() ||
                !to->IsBlockLinear()) {
                return false;
            }
            const u64 from_width = from->Width(), from_height = from->Height();
            const u64 to_width = to->Width(), to_height = to->Height();
            const u64 cross_a = to_width * from_height, cross_b = to_height * from_width;
            return from_width >= 64 && to_width > from_width && to_width <= from_width * 4 &&
                   (cross_a > cross_b ? cross_a - cross_b : cross_b - cross_a) * 32 <= cross_a;
        };
        const auto [reads, stores] = NativeImageHandles(regs.code_loc.Address());
        std::optional<Texture::TICEntry> replacement_input;
        std::optional<Texture::TICEntry> replacement_output;
        if (native_upscale_input && network_skip_remaining > 0 && !stores.empty()) {
            if (const auto store =
                    FindNativeUpscaleOutput(native_upscale_input, stores, image, upscale_pair)) {
                replacement_input = native_upscale_input;
                replacement_output = image(*store);
            }
        }
        bool skipping{};
        if (reads.size() == 1 && stores.empty() && reads.front() == 0x58) {
            RememberNativeUpscaleInput();
            if (native_upscale_input) {
                network_skip_remaining = 32;
                skipping = true;
            }
        } else if (!replacement_input && network_skip_remaining > 0) {
            if (--network_skip_remaining == 0) {
                native_upscale_input.reset();
            }
            skipping = true;
        }
        if (replacement_input && replacement_output) {
            const auto surface = [](const Texture::TICEntry& tic) -> std::optional<Fermi2D::Surface> {
                using RTFormat = Tegra::RenderTargetFormat;
                Fermi2D::Surface result{};
                switch (tic.format) {
                case Texture::TextureFormat::B10G11R11:
                    result.format = RTFormat::B10G11R11_FLOAT;
                    break;
                case Texture::TextureFormat::R16G16B16A16:
                    result.format = RTFormat::R16G16B16A16_FLOAT;
                    break;
                case Texture::TextureFormat::A8B8G8R8:
                    result.format = RTFormat::A8B8G8R8_UNORM;
                    break;
                case Texture::TextureFormat::A2B10G10R10:
                    result.format = RTFormat::A2B10G10R10_UNORM;
                    break;
                default:
                    return std::nullopt;
                }
                if (tic.Address() == 0 || !tic.IsBlockLinear()) {
                    return std::nullopt;
                }
                result.linear = Fermi2D::MemoryLayout::BlockLinear;
                result.block_width.Assign(tic.block_width);
                result.block_height.Assign(tic.block_height);
                result.block_depth.Assign(tic.block_depth);
                result.depth = 1;
                result.width = tic.Width();
                result.height = tic.Height();
                result.addr_upper = static_cast<u32>(tic.Address() >> 32);
                result.addr_lower = static_cast<u32>(tic.Address());
                return result;
            };
            const auto source = surface(*replacement_input);
            const auto dest = surface(*replacement_output);
            if (source && dest) {
                const bool movie_decodes_srgb = [&] {
                    const GPUVAddr program = regs.code_loc.Address();
                    std::array<u32, 0x400> block{};
                    bool threshold = false, exponent = false;
                    for (u64 offset = 0; offset < 0x20000 && !(threshold && exponent);
                         offset += sizeof(block)) {
                        if (!memory_manager.IsFullyMappedRange(program + offset, sizeof(block))) {
                            break;
                        }
                        memory_manager.ReadBlock(program + offset, block.data(), sizeof(block));
                        for (size_t word = 0; word < block.size(); word += 4) {
                            const u32 opcode = block[word] & 0xfff;
                            threshold |= opcode == 0x434 && block[word + 1] == 0x292d292d;
                            exponent |= opcode == 0x832 && block[word + 1] == 0x40cc40cc;
                        }
                    }
                    return threshold && exponent;
                }();
                const Fermi2D::Config config{
                    .operation = movie_decodes_srgb ? Fermi2D::Operation::SrcCopySrgbToLinear
                                                    : Fermi2D::Operation::SrcCopy,
                    .filter = Fermi2D::Filter::Bilinear,
                    .must_accelerate = true,
                    .dst_x0 = 0,
                    .dst_y0 = 0,
                    .dst_x1 = static_cast<s32>(replacement_output->Width()),
                    .dst_y1 = static_cast<s32>(replacement_output->Height()),
                    .src_x0 = 0,
                    .src_y0 = 0,
                    .src_x1 = static_cast<s32>(replacement_input->Width()),
                    .src_y1 = static_cast<s32>(replacement_input->Height()),
                };
                const bool done = rasterizer->AccelerateSurfaceCopy(*source, *dest, config);
                LOG_DEBUG(HW_GPU,
                          "Native network pass {:#x} replaced by input copy {}->{} ({}): {}",
                          regs.code_loc.Address(), replacement_input->Address(),
                          replacement_output->Address(), movie_decodes_srgb ? "sRGB" : "plain", done);
                native_upscale_input.reset();
                network_skip_remaining = 0;
                if (done) {
                    return true;
                }
                native_upscale_disabled = true;
                skipping = false;
            }
        }
        if (skipping) {
            return true;
        }
    }
    try {
        rasterizer->DispatchCompute();
    } catch (const VideoCommon::FireEmblemUpscale::DispatchReplaced&) {
        return true;
    } catch (const Shader::Exception& error) {
        RememberDlssMotionVectors();
        const bool upscaled = UpscaleInsteadOfNativeProgram();
        if (program_addr != 0) {
            rejected_native_compute[program_addr] = {program_hdr, upscaled};
        }
        static u32 rejected_count{};
        if (rejected_count++ < 32) {
            LOG_WARNING(HW_GPU, "Native compute dispatch skipped at {:#x} (upscaled={}): {}",
                        program_addr, upscaled, error.what());
        }
        return true;
    }
    return true;
}

std::pair<std::vector<u32>, std::vector<u32>> KeplerCompute::NativeImageHandles(GPUVAddr program) {
    static std::unordered_map<GPUVAddr, std::pair<std::vector<u32>, std::vector<u32>>> cache;
    if (const auto it = cache.find(program); it != cache.end()) {
        return it->second;
    }
    std::pair<std::vector<u32>, std::vector<u32>> handles;
    const auto add = [](std::vector<u32>& list, u32 offset) {
        if (std::find(list.begin(), list.end(), offset) == list.end()) {
            list.push_back(offset);
        }
    };
    std::array<u32, 0x400> block{};
    bool exited = false;
    for (u64 offset = 0; offset < 0x40000 && !exited; offset += sizeof(block)) {
        if (!memory_manager.IsFullyMappedRange(program + offset, sizeof(block))) {
            break;
        }
        memory_manager.ReadBlock(program + offset, block.data(), sizeof(block));
        for (size_t word = 0; word < block.size() && !exited; word += 4) {
            const u32 opcode = block[word] & 0xfff;
            const u32 binding = (block[word + 1] >> 22) & 0x1f;
            const u32 handle = ((block[word + 1] >> 8) & 0x3fff) * 4;
            switch (opcode) {
            case 0xb60:
            case 0xb63:
            case 0xb66:
            case 0xb6d:
                if (binding == 0) {
                    add(handles.first, handle);
                }
                break;
            case 0xb9b:
                if (binding == 0) {
                    add(handles.second, handle);
                }
                break;
            case 0x94d:
                exited = ((block[word] >> 12) & 0xf) == 7;
                break;
            default:
                break;
            }
        }
    }
    return cache.emplace(program, std::move(handles)).first->second;
}

void KeplerCompute::RememberNativeUpscaleInput() {
    native_upscale_input.reset();
    const auto [reads, stores] = NativeImageHandles(regs.code_loc.Address());
    if (reads.size() != 1 || !stores.empty()) {
        return;
    }
    const auto& cbuf = launch_description.const_buffer_config[0];
    if (reads.front() + sizeof(u32) > cbuf.size.Value()) {
        return;
    }
    const GPUVAddr address = (GPUVAddr{cbuf.address_high} << 32) | cbuf.address_low;
    if (!memory_manager.IsFullyMappedRange(address + reads.front(), sizeof(u32))) {
        return;
    }
    const u32 handle = memory_manager.Read<u32>(address + reads.front());
    if (handle == 0 || (handle & 0xfffff) > regs.tic.limit) {
        return;
    }
    const auto input = GetTICEntry(handle & 0xfffff);
    if (input.Address() != 0 && input.IsBlockLinear() && input.Width() >= 64 &&
        input.Height() >= 64) {
        native_upscale_input = input;
    }
}

std::optional<Texture::TICEntry> KeplerCompute::ConstBuffer0Image(u32 offset) const {
    const auto& cbuf = launch_description.const_buffer_config[0];
    const GPUVAddr cbuf_address = (GPUVAddr{cbuf.address_high.Value()} << 32) | cbuf.address_low;
    if ((launch_description.const_buffer_enable_mask.Value() & 1U) == 0U ||
        cbuf.size.Value() < offset + sizeof(u32) ||
        !memory_manager.IsFullyMappedRange(cbuf_address + offset, sizeof(u32))) {
        return std::nullopt;
    }
    const u32 tic_index = memory_manager.Read<u32>(cbuf_address + offset) & 0xfffffU;
    if (tic_index > regs.tic.limit ||
        !memory_manager.IsFullyMappedRange(
            regs.tic.Address() + u64{tic_index} * sizeof(Texture::TICEntry),
            sizeof(Texture::TICEntry))) {
        return std::nullopt;
    }
    return GetTICEntry(tic_index);
}

bool KeplerCompute::BypassOotNetwork(u64 program_id, u64 native_key) {
    using namespace VideoCommon::OotNetwork;
    if (!BypassEnabled(program_id)) {
        return false;
    }
    auto* const bypass_state = rasterizer->OotNetworkBypass();
    if (!bypass_state) {
        return false;
    }
    Tegra::Engines::Maxwell3D::Regs::RenderTargetConfig tonemapped;
    {
        std::scoped_lock lock{bypass_state->mutex};
        tonemapped = bypass_state->tonemapped;
    }
    if (tonemapped.Address() == 0) {
        return false;
    }
    if (native_key == PrepassProgramKey || native_key == NetworkProgramKey) {
        return bypass_state->output_replaced.load(std::memory_order_relaxed);
    }
    if (native_key != OutputProgramKey) {
        return false;
    }
    const auto output = ConstBuffer0Image(OutputImageHandleOffset);
    if (!output || output->format != Texture::TextureFormat::B10G11R11 || output->Address() == 0 ||
        output->Address() == tonemapped.Address() || !output->IsBlockLinear() ||
        tonemapped.format != Tegra::RenderTargetFormat::B10G11R11_FLOAT ||
        tonemapped.tile_mode.is_pitch_linear || tonemapped.width != output->Width() ||
        tonemapped.height != output->Height()) {
        bypass_state->output_replaced.store(false, std::memory_order_relaxed);
        static bool warned = false;
        if (!std::exchange(warned, true)) {
            LOG_WARNING(HW_GPU,
                        "Ocarina of Time: unexpected network images; not replaced (tonemapped {}x{}, "
                        "output {})",
                        tonemapped.width, tonemapped.height,
                        output ? fmt::format("{}x{}", output->Width(), output->Height())
                               : std::string{"unreadable"});
        }
        return false;
    }
    Fermi2D::Surface destination{};
    destination.format = Tegra::RenderTargetFormat::B10G11R11_FLOAT;
    destination.linear = Fermi2D::MemoryLayout::BlockLinear;
    destination.block_width.Assign(output->block_width);
    destination.block_height.Assign(output->block_height);
    destination.block_depth.Assign(output->block_depth);
    destination.depth = 1;
    destination.width = output->Width();
    destination.height = output->Height();
    destination.addr_upper = static_cast<u32>(output->Address() >> 32);
    destination.addr_lower = static_cast<u32>(output->Address());
    Fermi2D::Surface source = destination;
    source.block_width.Assign(tonemapped.tile_mode.block_width);
    source.block_height.Assign(tonemapped.tile_mode.block_height);
    source.block_depth.Assign(tonemapped.tile_mode.block_depth);
    source.addr_upper = tonemapped.address_high;
    source.addr_lower = tonemapped.address_low;
    const s32 width = static_cast<s32>(output->Width());
    const s32 height = static_cast<s32>(output->Height());
    const Fermi2D::Config config{
        .operation = Fermi2D::Operation::SrcCopy,
        .filter = Fermi2D::Filter::Point,
        .must_accelerate = true,
        .dst_x0 = 0,
        .dst_y0 = 0,
        .dst_x1 = width,
        .dst_y1 = height,
        .src_x0 = 0,
        .src_y0 = 0,
        .src_x1 = width,
        .src_y1 = height,
    };
    const bool copied = rasterizer->AccelerateSurfaceCopy(source, destination, config);
    bypass_state->output_replaced.store(copied, std::memory_order_relaxed);
    static bool logged = false;
    if (!std::exchange(logged, true)) {
        LOG_INFO(HW_GPU,
                 "Ocarina of Time: anti-aliasing network bypassed ({}): {:#x} -> {:#x} {}x{}",
                 copied ? "copy of the tonemapped image" : "copy failed", tonemapped.Address(),
                 output->Address(), width, height);
    }
    return copied;
}

void KeplerCompute::RememberDlssMotionVectors() {
    if ((launch_description.const_buffer_enable_mask.Value() & 1U) == 0U) {
        return;
    }
    const auto& cbuf = launch_description.const_buffer_config[0];
    if (cbuf.size.Value() < 0x294) {
        return;
    }
    const GPUVAddr cbuf_address = (GPUVAddr{cbuf.address_high.Value()} << 32) | cbuf.address_low;
    if (cbuf_address == 0) {
        return;
    }
    const auto image = [&](u32 offset) -> std::optional<Texture::TICEntry> {
        const u32 tic_index = memory_manager.Read<u32>(cbuf_address + offset) & 0xfffffU;
        if (tic_index > regs.tic.limit) {
            return std::nullopt;
        }
        return GetTICEntry(tic_index);
    };
    const auto color = image(0x278), motion = image(0x290);
    if (!color || !motion || color->format != Texture::TextureFormat::B10G11R11 ||
        motion->format != Texture::TextureFormat::R16G16 || motion->Address() == 0 ||
        motion->Width() != color->Width() || motion->Height() != color->Height() ||
        !motion->IsBlockLinear()) {
        return;
    }
    dlss_motion_vectors = *motion;
    dlss_motion_color = color->Address();
    dlss_jitter = {std::bit_cast<f32>(memory_manager.Read<u32>(cbuf_address + 0x1b0)),
                   std::bit_cast<f32>(memory_manager.Read<u32>(cbuf_address + 0x1b4))};
}

void KeplerCompute::CaptureFireEmblemJitter() {
    if (const GPUVAddr cur_prog = regs.code_loc.Address(); cur_prog != 0) {
        fe_prepass_programs.insert(cur_prog);
    }
    (void)fe_upscale_jitter.Take();
    const auto& cbuf = launch_description.const_buffer_config[0];
    const GPUVAddr address = (GPUVAddr{cbuf.address_high.Value()} << 32) | cbuf.address_low;
    if ((launch_description.const_buffer_enable_mask.Value() & 1U) == 0U ||
        cbuf.size.Value() < 0x27c || address == 0 ||
        !memory_manager.IsFullyMappedRange(address, 0x27c)) {
        return;
    }
    const u32 index = memory_manager.Read<u32>(address + 0x278) & 0xfffffU;
    if (index > regs.tic.limit ||
        !memory_manager.IsFullyMappedRange(
            regs.tic.Address() + u64{index} * sizeof(Texture::TICEntry),
            sizeof(Texture::TICEntry))) {
        return;
    }
    const auto color = GetTICEntry(index);
    if (color.format != Texture::TextureFormat::B10G11R11 || !color.IsBlockLinear()) {
        return;
    }
    fe_upscale_jitter.Capture(
        color.Address(), color.Width(), color.Height(),
        {std::bit_cast<f32>(memory_manager.Read<u32>(address + 0x1b0)),
         std::bit_cast<f32>(memory_manager.Read<u32>(address + 0x1b4))});
}

bool KeplerCompute::TryFireEmblemSpatialUpscale() {
    const bool done = UpscaleInsteadOfNativeProgram(true);
    static u32 logged{};
    if (logged++ < 4) {
        LOG_INFO(HW_GPU, "Fire Emblem DLSS output: stand-in {} (temporal={})",
                 done ? "applied" : "unavailable; retaining native dispatch",
                 dlss_motion_vectors.has_value());
    }
    return done;
}

bool KeplerCompute::UpscaleInsteadOfNativeProgram(bool fire_emblem_only) {
    auto frame_jitter = fire_emblem_only ? fe_upscale_jitter.Take() : std::nullopt;
    if (frame_jitter) {
        fe_last_frame_jitter = frame_jitter;
    } else if (fire_emblem_only && fe_last_frame_jitter) {
        frame_jitter = fe_last_frame_jitter;
    }
    if ((launch_description.const_buffer_enable_mask.Value() & 1U) == 0U) {
        return false;
    }
    const auto& cbuf = launch_description.const_buffer_config[0];
    const GPUVAddr cbuf_address = (GPUVAddr{cbuf.address_high.Value()} << 32) | cbuf.address_low;
    if (cbuf_address == 0 || cbuf.size.Value() < (fire_emblem_only ? 0x34cU : 0x74U) ||
        !memory_manager.IsFullyMappedRange(cbuf_address, fire_emblem_only ? 0x34cU : 0x74U)) {
        return false;
    }
    const auto image = [&](u32 offset) -> std::optional<Texture::TICEntry> {
        if (offset + sizeof(u32) > cbuf.size.Value() ||
            !memory_manager.IsFullyMappedRange(cbuf_address + offset, sizeof(u32))) {
            return std::nullopt;
        }
        const u32 raw = memory_manager.Read<u32>(cbuf_address + offset);
        if (raw == 0) {
            return std::nullopt;
        }
        const u32 tic_index = raw & 0xfffffU;
        if (tic_index > regs.tic.limit ||
            !memory_manager.IsFullyMappedRange(
                regs.tic.Address() + u64{tic_index} * sizeof(Texture::TICEntry),
                sizeof(Texture::TICEntry))) {
            return std::nullopt;
        }
        return GetTICEntry(tic_index);
    };
    const auto plain_2d = [](const Texture::TICEntry& tic) {
        return (tic.texture_type == Texture::TextureType::Texture2D ||
                tic.texture_type == Texture::TextureType::Texture2DNoMipmap) &&
               tic.IsBlockLinear() && tic.Depth() == 1 && tic.BaseLayer() == 0 &&
               tic.Address() != 0;
    };
    const auto valid_aspect_and_scale = [](const Texture::TICEntry& in,
                                           const Texture::TICEntry& out) {
        if (in.Width() < 320 || in.Height() < 180 || out.Width() <= in.Width() ||
            out.Height() <= in.Height()) {
            return false;
        }
        const double lhs = static_cast<double>(in.Width()) * static_cast<double>(out.Height());
        const double rhs = static_cast<double>(out.Width()) * static_cast<double>(in.Height());
        return std::abs(lhs - rhs) <= 0.05 * rhs;
    };
    const auto usable = [&](const std::optional<Texture::TICEntry>& input,
                            const std::optional<Texture::TICEntry>& output) {
        return input && output && input->format == output->format &&
               IsNativeUpscaleFormat(input->format) && input->Address() != output->Address() &&
               plain_2d(*input) && plain_2d(*output) && valid_aspect_and_scale(*input, *output);
    };
    const auto converting_pair = [&](const std::optional<Texture::TICEntry>& input,
                                     const std::optional<Texture::TICEntry>& output) {
        return input && output && input->format != output->format &&
               IsNativeUpscaleFormat(input->format) && IsNativeUpscaleFormat(output->format) &&
               input->Address() != output->Address() && plain_2d(*input) && plain_2d(*output) &&
               valid_aspect_and_scale(*input, *output);
    };
    std::optional<Texture::TICEntry> input, output;
    bool fortunes_weave = false;
    if (fire_emblem_only) {
        input = image(0x328);
        output = image(0x348);
        if (!input || !output || !VideoCommon::FireEmblemUpscale::ValidPair(*input, *output) ||
            !memory_manager.IsFullyMappedRange(input->Address(), 1) ||
            !memory_manager.IsFullyMappedRange(output->Address(), 1)) {
            return false;
        }
        fortunes_weave = true;
    } else {
        // Donkey Kong Bananza's upscale passes bind cbuf0+0x60 / +0x70 before generic slots.
        input = image(0x60);
        output = image(0x70);
        if (!usable(input, output) && !converting_pair(input, output)) {
            input = image(0x90);
            output = image(0xa0);
            if (!usable(input, output) && !converting_pair(input, output)) {
                input = image(0x328);
                output = image(0x348);
                if (usable(input, output)) {
                    fortunes_weave = true;
                } else {
                    input.reset();
                    output.reset();
                    const u32 scan_limit = (std::min)(cbuf.size.Value(), 0x120U);
                    u64 best_out_area = 0;
                    u64 best_in_area = 0;
                    for (u32 src_off = 0x80; src_off + sizeof(u32) <= scan_limit;
                         src_off += sizeof(u32)) {
                        const auto cand_in = image(src_off);
                        if (!cand_in || !plain_2d(*cand_in) ||
                            !IsNativeUpscaleFormat(cand_in->format)) {
                            continue;
                        }
                        for (u32 dst_off = 0x80; dst_off + sizeof(u32) <= scan_limit;
                             dst_off += sizeof(u32)) {
                            if (dst_off == src_off) {
                                continue;
                            }
                            const auto cand_out = image(dst_off);
                            if (usable(cand_in, cand_out) || converting_pair(cand_in, cand_out)) {
                                const u64 out_area = u64{cand_out->Width()} * cand_out->Height();
                                const u64 in_area = u64{cand_in->Width()} * cand_in->Height();
                                if (out_area > best_out_area ||
                                    (out_area == best_out_area && in_area > best_in_area)) {
                                    best_out_area = out_area;
                                    best_in_area = in_area;
                                    input = cand_in;
                                    output = cand_out;
                                }
                            }
                        }
                    }
                    if (!input || !output) {
                        return false;
                    }
                }
            }
        }
    }
    using RTFormat = Tegra::RenderTargetFormat;
    const auto blit_format = [](const Texture::TICEntry& tic) -> std::optional<RTFormat> {
        switch (tic.format) {
        case Texture::TextureFormat::A2B10G10R10:
            return RTFormat::A2B10G10R10_UNORM;
        case Texture::TextureFormat::A8B8G8R8:
            return tic.r_type == Texture::ComponentType::UNORM && tic.srgb_conversion
                       ? RTFormat::A8B8G8R8_SRGB
                       : RTFormat::A8B8G8R8_UNORM;
        case Texture::TextureFormat::B10G11R11:
            return RTFormat::B10G11R11_FLOAT;
        case Texture::TextureFormat::R16G16B16A16:
            return RTFormat::R16G16B16A16_FLOAT;
        default:
            return std::nullopt;
        }
    };
    if (!blit_format(*input) || !blit_format(*output)) {
        return false;
    }
    const auto surface = [&](const Texture::TICEntry& tic) {
        Fermi2D::Surface result{};
        result.format = *blit_format(tic);
        result.linear = Fermi2D::MemoryLayout::BlockLinear;
        result.block_width.Assign(tic.block_width);
        result.block_height.Assign(tic.block_height);
        result.block_depth.Assign(tic.block_depth);
        result.depth = 1;
        result.width = tic.Width();
        result.height = tic.Height();
        result.addr_upper = static_cast<u32>(tic.Address() >> 32);
        result.addr_lower = static_cast<u32>(tic.Address());
        return result;
    };
    const GPUVAddr program = regs.code_loc.Address();
    const auto [known, inserted] = decodes_srgb.try_emplace(program, false);
    if (inserted) {
        bool threshold = false, exponent = false;
        std::array<u32, 0x400> block{};
        for (u64 offset = 0; offset < 0x20000 && !(threshold && exponent); offset += sizeof(block)) {
            if (!memory_manager.IsFullyMappedRange(program + offset, sizeof(block))) {
                break;
            }
            memory_manager.ReadBlock(program + offset, block.data(), sizeof(block));
            for (size_t word = 0; word < block.size(); word += 4) {
                const u32 opcode = block[word] & 0xfffU;
                threshold |= opcode == 0x434U && block[word + 1] == 0x292d292dU;
                exponent |= opcode == 0x832U && block[word + 1] == 0x40cc40ccU;
            }
        }
        known->second = threshold && exponent;
    }
    std::optional<NativeUpscaleRegions> regions;
    if (!fire_emblem_only && cbuf.size.Value() >= 12 * sizeof(u32) &&
        memory_manager.IsFullyMappedRange(cbuf_address, 12 * sizeof(u32))) {
        std::array<u32, 12> cbuf_words{};
        memory_manager.ReadBlock(cbuf_address, cbuf_words.data(), sizeof(cbuf_words));
        const std::array<u32, 3> dispatch{
            launch_description.grid_dim_x.Value(),
            launch_description.grid_dim_y.Value(),
            launch_description.grid_dim_z.Value(),
        };
        regions = DecodeNativeUpscaleRegions(cbuf_words, dispatch,
                                             {input->Width(), input->Height()},
                                             {output->Width(), output->Height()});
    }
    const Fermi2D::Config config{
        .operation = known->second ? Fermi2D::Operation::SrcCopySrgbToLinear
                                   : Fermi2D::Operation::SrcCopy,
        .filter = Fermi2D::Filter::Bilinear,
        .must_accelerate = true,
        .dst_x0 = static_cast<s32>(regions ? regions->destination[0] : 0U),
        .dst_y0 = static_cast<s32>(regions ? regions->destination[1] : 0U),
        .dst_x1 = static_cast<s32>(regions ? regions->destination[2] : output->Width()),
        .dst_y1 = static_cast<s32>(regions ? regions->destination[3] : output->Height()),
        .src_x0 = static_cast<s32>(regions ? regions->source[0] : 0U),
        .src_y0 = static_cast<s32>(regions ? regions->source[1] : 0U),
        .src_x1 = static_cast<s32>(regions ? regions->source[2] : input->Width()),
        .src_y1 = static_cast<s32>(regions ? regions->source[3] : input->Height()),
    };
    auto source = surface(*input);
    const auto upscale_temporally = [&] {
        static const bool enabled = [] {
            const char* value = std::getenv("EDEN_NX2_TEMPORAL_UPSCALE");
            const char* dlss_opt = std::getenv("EDEN_NX2_DLSS_REPLACEMENT");
            if (dlss_opt && std::string_view{dlss_opt} == "spatial") {
                return false;
            }
            return value == nullptr || std::string_view{value} != "0";
        }();
        if (!fortunes_weave || !enabled || !dlss_motion_vectors ||
            dlss_motion_color != input->Address()) {
            return false;
        }
        Fermi2D::Surface motion = surface(*dlss_motion_vectors);
        motion.format = RTFormat::R16G16_FLOAT;
        const auto jitter_vec = frame_jitter ? frame_jitter->offset : dlss_jitter;
        return rasterizer->AccelerateTemporalUpscale(source, surface(*output), motion, jitter_vec,
                                                     {1.0f, 1.0f});
    };
    const auto upscale_without_history = [&] {
        if (!fire_emblem_only || !frame_jitter || frame_jitter->color != input->Address() ||
            frame_jitter->width != input->Width() || frame_jitter->height != input->Height()) {
            return false;
        }
        // Reuse the upscale renderer without allocating, sampling, or updating temporal history.
        const bool corrected = rasterizer->AccelerateTemporalUpscale(
            source, surface(*output), source, frame_jitter->offset, {0.0f, 0.0f}, false);
        static u32 logged{};
        if (logged++ < 8) {
            LOG_INFO(HW_GPU, "Fire Emblem jitter compensation: {}, {} pixels: {}",
                     frame_jitter->offset[0], frame_jitter->offset[1],
                     corrected ? "applied without history" : "unavailable");
        }
        return corrected;
    };
    const bool temporal_used = upscale_temporally() || upscale_without_history();
    const bool done =
        temporal_used || rasterizer->AccelerateSurfaceCopy(source, surface(*output), config);
    if (done) {
        static std::unordered_set<GPUVAddr> logged_upscale;
        if (logged_upscale.insert(program).second) {
            LOG_INFO(HW_GPU, "Upscale stand-in for native compute {:#x}: {}x{} -> {}x{} (temporal={}, srgb={})",
                     program, input->Width(), input->Height(), output->Width(), output->Height(),
                     temporal_used, known->second);
        }
    }
    return done;
}

void KeplerCompute::ProcessLaunch() {
    const GPUVAddr launch_desc_loc = regs.launch_desc_loc.Address();
    if (launch_desc_loc == 0) {
        return;
    }
    memory_manager.ReadBlockUnsafe(launch_desc_loc, &launch_description,
                                   LaunchParams::NUM_LAUNCH_PARAMETERS * sizeof(u32));
    try {
        rasterizer->DispatchCompute();
    } catch (const VideoCommon::FireEmblemUpscale::DispatchReplaced&) {
    } catch (const Shader::Exception& error) {
        static u32 legacy_comp_errs{};
        if (legacy_comp_errs++ < 16) {
            LOG_ERROR(HW_GPU, "Legacy compute launch rejected at program {:#x} (QMD {:#x}): {}",
                      regs.code_loc.Address() + launch_description.program_start, launch_desc_loc,
                      error.what());
        }
    }
}

Texture::TICEntry KeplerCompute::GetTICEntry(u32 tic_index) const {
    const GPUVAddr tic_address_gpu{regs.tic.Address() + tic_index * sizeof(Texture::TICEntry)};

    Texture::TICEntry tic_entry;
    memory_manager.ReadBlockUnsafe(tic_address_gpu, &tic_entry, sizeof(Texture::TICEntry));
    return tic_entry;
}

Texture::TSCEntry KeplerCompute::GetTSCEntry(u32 tsc_index) const {
    const GPUVAddr tsc_address_gpu{regs.tsc.Address() + tsc_index * sizeof(Texture::TSCEntry)};

    Texture::TSCEntry tsc_entry;
    memory_manager.ReadBlockUnsafe(tsc_address_gpu, &tsc_entry, sizeof(Texture::TSCEntry));
    return tsc_entry;
}

} // namespace Tegra::Engines
