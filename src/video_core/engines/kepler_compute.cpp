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
#include "common/scope_exit.h"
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
#include "video_core/nx2_upscaler.h"
#include "video_core/shader_environment.h"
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
    static const bool native_draw_diag_ctor = Settings::GetDebugOverride("EDEN_NATIVE_DRAW_DIAGNOSTICS") != nullptr;
    if (native_draw_diag_ctor) {
        native_plain_methods[0x5a] = false;
        for (u32 method = 0xc6; method <= 0x108; ++method) {
            native_plain_methods[method] = false;
        }
    }
}

KeplerCompute::~KeplerCompute() {
    if (alive_token) {
        alive_token->store(false, std::memory_order_release);
    }
}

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
            const char* value = Settings::GetDebugOverride("EDEN_NX2_MME_JIT");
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
            static const bool native_draw_diag_mme = Settings::GetDebugOverride("EDEN_NATIVE_DRAW_DIAGNOSTICS") != nullptr;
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
        static const bool native_draw_diag_iqmd = Settings::GetDebugOverride("EDEN_NATIVE_DRAW_DIAGNOSTICS") != nullptr;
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
        static const bool native_draw_diag_inc = Settings::GetDebugOverride("EDEN_NATIVE_DRAW_DIAGNOSTICS") != nullptr;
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
                    // S2-GPU-10: Capture lifetime token + flush GPU cached writes before reduction RMW.
                    auto alive = alive_token;
                    rasterizer->SignalFence([this, alive = std::move(alive), address, payload] {
                        if (!alive || !alive->load(std::memory_order_acquire) || memory_manager.IsShuttingDown()) {
                            return;
                        }
                        memory_manager.FlushRegion(address, sizeof(u32), VideoCommon::CacheType::BufferCache);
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
        static const bool native_draw_diag_skip = Settings::GetDebugOverride("EDEN_NATIVE_DRAW_DIAGNOSTICS") != nullptr;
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
        const u32 low = qmd[32 + slot * 2];
        const u32 high = qmd[33 + slot * 2];
        auto& buffer = launch_description.const_buffer_config[slot];
        buffer.address_low = low;
        buffer.address_high.Assign(high & 0x7fff);
        buffer.size.Assign(((high >> 19) & 0x1fff) << 4);
        // S2-GPU-08: Preserve full 49-bit Ampere GPU VA (17 upper bits = 0x1ffff).
        native_const_buffer_addresses[slot] = (GPUVAddr{high & 0x1ffff} << 32) | GPUVAddr{low};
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
    const bool oot_bypass_ready = [&]() {
        if (!VideoCommon::OotNetwork::BypassEnabled() || rasterizer == nullptr) {
            return false;
        }
        auto* const bypass_state = rasterizer->OotNetworkBypass();
        if (!bypass_state) {
            return false;
        }
        std::scoped_lock lock{bypass_state->mutex};
        return bypass_state->tonemapped.Address() != 0;
    }();
    if (!native_upscale_disabled && oot_bypass_ready &&
        (launch_description.const_buffer_enable_mask & 1)) {
        const auto& cbuf = launch_description.const_buffer_config[0];
        const GPUVAddr cbuf_address = ConstBufferAddress(0);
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
            const auto source = VideoCore::Nx2Upscaler::ToFermiSurface(*replacement_input);
            const auto dest = VideoCore::Nx2Upscaler::ToFermiSurface(*replacement_output);
            if (source && dest) {
                const bool movie_decodes_srgb = VideoCore::Nx2Upscaler::DetectSrgbDecodePass(
                    memory_manager, regs.code_loc.Address());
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
    } else if (!oot_bypass_ready) {
        native_upscale_input.reset();
        network_skip_remaining = 0;
    }
    last_compute_tensor_rejected = false;
    allow_emulated_tensor_ops = false;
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
            Common::Log::WriteGameDiag(
                "COMP.SKIP",
                fmt::format("addr={:#x} upscaled={} err={}", program_addr, upscaled, error.what()));
        }
        return true;
    }
    return true;
}

std::pair<std::vector<u32>, std::vector<u32>> KeplerCompute::NativeImageHandles(GPUVAddr program) {
    if (const auto it = native_image_handles_cache.find(program);
        it != native_image_handles_cache.end()) {
        return it->second;
    }
    std::pair<std::vector<u32>, std::vector<u32>> handles;
    const auto add = [](std::vector<u32>& list, u32 offset) {
        if (std::find(list.begin(), list.end(), offset) == list.end()) {
            list.push_back(offset);
        }
    };
    std::array<u32, 0x400> block{};
    // Track uniform-register loads from cbuf0 (direct ULDC 0xab9) so uniform-handle
    // texture instructions (0xf60, 0xf63, 0xf66) resolve to real cbuf0 offsets.
    std::array<std::optional<u32>, 64> ur_cbuf0_offset{};
    bool hit_zero_terminator = false;
    // ComputeEnvironment lowers native compute shaders with header size 0, so `program`
    // starts directly at the first instruction. Do not stop on EXIT (0x94d), as helper
    // blocks can follow; cap conservatively at 0x8000 bytes or a 16-byte all-zero word.
    for (u64 offset = 0; offset < 0x8000 && !hit_zero_terminator; offset += sizeof(block)) {
        if (!memory_manager.IsFullyMappedRange(program + offset, sizeof(block))) {
            break;
        }
        memory_manager.ReadBlock(program + offset, block.data(), sizeof(block));
        for (size_t word = 0; word < block.size(); word += 4) {
            if (block[word] == 0U && block[word + 1] == 0U && block[word + 2] == 0U &&
                block[word + 3] == 0U) {
                hit_zero_terminator = true;
                break;
            }
            const u32 opcode = block[word] & 0xfffU;
            const u32 binding = (block[word + 1] >> 22) & 0x1fU;
            const u32 handle = ((block[word + 1] >> 8) & 0x3fffU) * 4U;
            switch (opcode) {
            case 0xab9: { // ULDC direct: track 32-bit cbuf0 offsets loaded into URn.
                const u32 ur_dst = (block[word] >> 16) & 0xffU;
                const u32 byte_off = (block[word + 1] >> 6) & 0xffffU;
                const u32 width = (block[word + 2] >> 9) & 0x7U;
                if (ur_dst < ur_cbuf0_offset.size()) {
                    if (width == 4U && binding == 0U && (byte_off & 3U) == 0U) {
                        ur_cbuf0_offset[ur_dst] = byte_off;
                    } else {
                        ur_cbuf0_offset[ur_dst].reset();
                        if (width == 5U && ur_dst + 1U < ur_cbuf0_offset.size()) {
                            ur_cbuf0_offset[ur_dst + 1U].reset();
                        }
                    }
                }
                break;
            }
            case 0xabb: // ULDC indexed
            case 0x3c2: // R2UR
            case 0x886: // VOTEU
            case 0x299:
            case 0x499:
            case 0x899: // USHF
            case 0x882:
            case 0xc82: { // uniform ALU/MOV overwrite
                const u32 ur_dst = (block[word] >> 16) & 0xffU;
                if (ur_dst < ur_cbuf0_offset.size()) {
                    ur_cbuf0_offset[ur_dst].reset();
                }
                break;
            }
            case 0xb60: // TEX (direct descriptor)
            case 0xb63: // TLD4 (direct descriptor)
            case 0xb66: // TLD.SCR (direct descriptor)
            case 0xb6d: // TXD (direct descriptor)
            case 0xb97: // SULD.P (direct descriptor)
                if (binding == 0U) {
                    add(handles.first, handle);
                }
                break;
            case 0xf60: // TEX (uniform register handle)
            case 0xf63: // TLD4 (uniform register handle)
            case 0xf66: { // TLD.SCR.LZ (uniform register handle)
                const u32 ur = (block[word + 1] >> 8) & 0x3fU;
                if (ur < ur_cbuf0_offset.size() && ur_cbuf0_offset[ur]) {
                    add(handles.first, *ur_cbuf0_offset[ur]);
                }
                break;
            }
            case 0xb9b: // SUST.P (direct descriptor)
                if (binding == 0U) {
                    add(handles.second, handle);
                }
                break;
            case 0x361: // TEX.B (register handle; not a direct cbuf0 offset)
            case 0x367: // TLD.B (register handle)
            case 0x998: // SULD.B (register handle)
            case 0x99c: // SUST.B (register handle)
                break;
            default:
                break;
            }
        }
    }
    return native_image_handles_cache.emplace(program, std::move(handles)).first->second;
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
    const GPUVAddr address = ConstBufferAddress(0);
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
    if ((launch_description.const_buffer_enable_mask.Value() & 1U) == 0U) {
        return std::nullopt;
    }
    return VideoCore::Nx2Upscaler::ReadTicFromCbuf(
        memory_manager, ConstBufferAddress(0), launch_description.const_buffer_config[0].size.Value(),
        regs.tic.Address(), regs.tic.limit, offset);
}

bool KeplerCompute::BypassOotNetwork(u64 program_id, u64 native_key) {
    using namespace VideoCommon::OotNetwork;
    auto* const bypass_state = rasterizer ? rasterizer->OotNetworkBypass() : nullptr;
    if (!BypassEnabled(program_id)) {
        if (bypass_state) {
            bypass_state->output_replaced.store(false, std::memory_order_relaxed);
        }
        return false;
    }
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
    const GPUVAddr cbuf_address = ConstBufferAddress(0);
    if (cbuf_address == 0 || !memory_manager.IsFullyMappedRange(cbuf_address, 0x294)) {
        return;
    }
    const auto color = ConstBuffer0Image(0x278), motion = ConstBuffer0Image(0x290);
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
    const GPUVAddr address = ConstBufferAddress(0);
    const auto color = ConstBuffer0Image(0x278);
    if (!color || color->format != Texture::TextureFormat::B10G11R11 || !color->IsBlockLinear() ||
        !memory_manager.IsFullyMappedRange(address + 0x1b0, sizeof(f32) * 2)) {
        return;
    }
    fe_upscale_jitter.Capture(
        color->Address(), color->Width(), color->Height(),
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
    const GPUVAddr program = regs.code_loc.Address();
    const u32 cbuf_enable_mask = launch_description.const_buffer_enable_mask.Value();
    const auto& cbuf = launch_description.const_buffer_config[0];
    const GPUVAddr cbuf_address = ConstBufferAddress(0);
    std::optional<Texture::TICEntry> input, output;

    const auto read_raw = [&](u32 off) -> u32 {
        if ((cbuf_enable_mask & 1U) == 0U || cbuf_address == 0 ||
            off + sizeof(u32) > cbuf.size.Value() ||
            !memory_manager.IsFullyMappedRange(cbuf_address + off, sizeof(u32))) {
            return 0U;
        }
        return memory_manager.Read<u32>(cbuf_address + off);
    };
    const auto describe_tic = [](const std::optional<Texture::TICEntry>& tic) -> std::string {
        if (!tic) {
            return "none";
        }
        return fmt::format(
            "fmt={:#x} types=({},{},{},{}) swz=({},{},{},{}) {}x{}x{} bl={} base_layer={} "
            "addr={:#x}",
            static_cast<u32>(tic->format.Value()), static_cast<u32>(tic->r_type.Value()),
            static_cast<u32>(tic->g_type.Value()), static_cast<u32>(tic->b_type.Value()),
            static_cast<u32>(tic->a_type.Value()), static_cast<u32>(tic->x_source.Value()),
            static_cast<u32>(tic->y_source.Value()), static_cast<u32>(tic->z_source.Value()),
            static_cast<u32>(tic->w_source.Value()), tic->Width(), tic->Height(), tic->Depth(),
            tic->IsBlockLinear() ? 1 : (tic->IsPitchLinear() ? 2 : 0), tic->BaseLayer(),
            tic->Address());
    };
    const auto collect_candidate_diag = [&](bool include_cbuf_scan) -> std::string {
        std::string extra_tics;
        if ((cbuf_enable_mask & 1U) == 0U || cbuf_address == 0) {
            return extra_tics;
        }
        const auto [r_offs, s_offs] = NativeImageHandles(program);
        u32 ur_tex_ops = 0;
        u32 gpr_read_ops = 0;
        u32 gpr_store_ops = 0;
        std::array<u32, 0x400> block{};
        bool hit_zero = false;
        for (u64 offset = 0; offset < 0x8000 && !hit_zero; offset += sizeof(block)) {
            if (!memory_manager.IsFullyMappedRange(program + offset, sizeof(block))) {
                break;
            }
            memory_manager.ReadBlock(program + offset, block.data(), sizeof(block));
            for (size_t word = 0; word < block.size(); word += 4) {
                if (block[word] == 0U && block[word + 1] == 0U && block[word + 2] == 0U &&
                    block[word + 3] == 0U) {
                    hit_zero = true;
                    break;
                }
                const u32 opcode = block[word] & 0xfffU;
                if (opcode == 0xf60U || opcode == 0xf63U || opcode == 0xf66U) {
                    ++ur_tex_ops;
                } else if (opcode == 0x361U || opcode == 0x367U || opcode == 0x998U) {
                    ++gpr_read_ops;
                } else if (opcode == 0x99cU) {
                    ++gpr_store_ops;
                }
            }
        }
        extra_tics = fmt::format(" reads={} stores={} ur_tex={} gpr_r={} gpr_s={}", r_offs.size(),
                                 s_offs.size(), ur_tex_ops, gpr_read_ops, gpr_store_ops);
        const auto append_list = [&](const char* tag, const std::vector<u32>& offs) {
            if (offs.empty()) {
                return;
            }
            extra_tics += fmt::format(" {}=[", tag);
            for (size_t i = 0; i < offs.size() && i < 32; ++i) {
                const u32 off = offs[i];
                const auto tic = VideoCore::Nx2Upscaler::ReadTicFromCbuf(
                    memory_manager, cbuf_address, cbuf.size.Value(), regs.tic.Address(),
                    regs.tic.limit, off);
                if (i > 0) {
                    extra_tics += ", ";
                }
                extra_tics +=
                    fmt::format("{:#x}({:#x}):{}", off, read_raw(off), describe_tic(tic));
            }
            extra_tics += "]";
        };
        append_list("r", r_offs);
        append_list("s", s_offs);
        if (include_cbuf_scan && (r_offs.empty() || s_offs.empty())) {
            const u32 scan_end = (std::min<u32>)(cbuf.size.Value(), 0x400U);
            u32 shown = 0;
            for (u32 off = 0; off + sizeof(u32) <= scan_end && shown < 32; off += sizeof(u32)) {
                const u32 raw = read_raw(off);
                if (raw == 0U || (raw & 0xfffffU) == 0U) {
                    continue;
                }
                const auto tic = VideoCore::Nx2Upscaler::ReadTicFromRaw(
                    memory_manager, regs.tic.Address(), regs.tic.limit, raw);
                if (tic && tic->Address() != 0 && tic->Width() >= 32U && tic->Height() >= 32U) {
                    extra_tics += fmt::format(" c[{:#x}]({:#x})={}", off, raw, describe_tic(tic));
                    ++shown;
                }
            }
        }
        return extra_tics;
    };
    const auto log_fallback_diag = [&](std::string_view mode_name, bool is_warning,
                                       bool include_cbuf_scan) {
        if (fire_emblem_only || logged_fallback_diag_programs.size() >= 16 ||
            !logged_fallback_diag_programs.insert(program).second) {
            return;
        }
        const auto cand_in = input ? input : ConstBuffer0Image(0x60U);
        const auto cand_out = output ? output : ConstBuffer0Image(0x70U);
        const std::string extra_tics = collect_candidate_diag(include_cbuf_scan);
        if (is_warning) {
            LOG_WARNING(HW_GPU,
                        "UpscaleInsteadOfNativeProgram diag at {:#x}: mode={} cbuf0_size={:#x} "
                        "raw60={:#x} raw70={:#x} raw90={:#x} rawa0={:#x} in=[{}] out=[{}]{}",
                        program, mode_name, cbuf.size.Value(), read_raw(0x60U), read_raw(0x70U),
                        read_raw(0x90U), read_raw(0xa0U), describe_tic(cand_in),
                        describe_tic(cand_out), extra_tics);
        } else {
            LOG_INFO(HW_GPU,
                     "UpscaleInsteadOfNativeProgram diag at {:#x}: mode={} cbuf0_size={:#x} "
                     "raw60={:#x} raw70={:#x} raw90={:#x} rawa0={:#x} in=[{}] out=[{}]{}",
                     program, mode_name, cbuf.size.Value(), read_raw(0x60U), read_raw(0x70U),
                     read_raw(0x90U), read_raw(0xa0U), describe_tic(cand_in),
                     describe_tic(cand_out), extra_tics);
        }
    };
    const auto log_fail = [&](std::string_view reason) {
        if (fire_emblem_only || failed_upscale_programs.size() >= 16 ||
            !failed_upscale_programs.insert(program).second) {
            return;
        }
        const auto cand_in = input ? input : ConstBuffer0Image(0x60U);
        const auto cand_out = output ? output : ConstBuffer0Image(0x70U);
        const std::string extra_tics =
            (reason == "discover_pair_failed" || reason == "unsupported_blit_format")
                ? collect_candidate_diag(true)
                : std::string{};
        LOG_WARNING(HW_GPU,
                    "UpscaleInsteadOfNativeProgram failed at {:#x}: reason={} cbuf0_size={:#x} "
                    "raw60={:#x} raw70={:#x} raw90={:#x} rawa0={:#x} in=[{}] out=[{}]{}",
                    program, reason, cbuf.size.Value(), read_raw(0x60U), read_raw(0x70U),
                    read_raw(0x90U), read_raw(0xa0U), describe_tic(cand_in),
                    describe_tic(cand_out), extra_tics);
    };

    if ((cbuf_enable_mask & 1U) == 0U) {
        log_fail("no_cbuf0");
        return false;
    }
    const u32 min_cbuf_size = fire_emblem_only ? 0x34cU : 0x8U;
    if (cbuf_address == 0 || cbuf.size.Value() < min_cbuf_size ||
        !memory_manager.IsFullyMappedRange(cbuf_address, min_cbuf_size)) {
        log_fail("cbuf0_unmapped_or_small");
        return false;
    }
    const auto mode = VideoCore::Nx2Upscaler::ResolveMode(VideoCommon::GetActiveShaderCompatFlags());
    if (mode == VideoCore::Nx2Upscaler::Mode::Disabled) {
        log_fail("mode_disabled");
        return false;
    }
    bool temporal_slot = false;
    bool used_known_slot = false;
    std::string_view pair_source = "known_slot";
    if (fire_emblem_only) {
        input = ConstBuffer0Image(0x328);
        output = ConstBuffer0Image(0x348);
        if (!input || !output || !VideoCommon::FireEmblemUpscale::ValidPair(*input, *output) ||
            !memory_manager.IsFullyMappedRange(input->Address(), 1) ||
            !memory_manager.IsFullyMappedRange(output->Address(), 1)) {
            return false;
        }
        temporal_slot = true;
        used_known_slot = true;
    } else {
        std::optional<Texture::TICEntry> scan_in;
        std::optional<Texture::TICEntry> scan_out;
        static_cast<void>(VideoCore::Nx2Upscaler::DiscoverPair(
            memory_manager, cbuf_address, cbuf.size.Value(), regs.tic.Address(), regs.tic.limit,
            false, scan_in, scan_out, temporal_slot, &used_known_slot, false));
        if (used_known_slot) {
            input = scan_in;
            output = scan_out;
        } else {
            // Prefer exact shader read/store TIC pairs from NativeImageHandles over a blind
            // cbuf0 heuristic scan so portrait/narrow pairs (e.g. 230x653 -> 460x1305) are not
            // shadowed by unrelated >= 320x180 buffers; allow 1:1 pass-through dimensions.
            const auto [reads, stores] = NativeImageHandles(program);
            bool best_valid = false;
            bool best_strict_upscale = false;
            bool best_same_fmt_type = false;
            u64 best_out_area = 0;
            u64 best_in_area = 0;
            for (const u32 r_off : reads) {
                const auto cand_in = VideoCore::Nx2Upscaler::ReadTicFromCbuf(
                    memory_manager, cbuf_address, cbuf.size.Value(), regs.tic.Address(),
                    regs.tic.limit, r_off);
                if (!cand_in || !VideoCore::Nx2Upscaler::IsPlain2DBlockLinear(*cand_in) ||
                    !VideoCore::Nx2Upscaler::BlitFormatForTic(*cand_in) ||
                    !VideoCore::Nx2Upscaler::HasColorRgbSwizzle(*cand_in)) {
                    continue;
                }
                for (const u32 s_off : stores) {
                    const auto cand_out = VideoCore::Nx2Upscaler::ReadTicFromCbuf(
                        memory_manager, cbuf_address, cbuf.size.Value(), regs.tic.Address(),
                        regs.tic.limit, s_off);
                    if (!cand_out || cand_out->Address() == cand_in->Address() ||
                        !VideoCore::Nx2Upscaler::IsPlain2DBlockLinear(*cand_out) ||
                        !VideoCore::Nx2Upscaler::BlitFormatForTic(*cand_out)) {
                        continue;
                    }
                    if (!VideoCore::Nx2Upscaler::HasCompatibleAspectAndScale(*cand_in, *cand_out,
                                                                             64U, 64U)) {
                        continue;
                    }
                    const u64 out_area = u64{cand_out->Width()} * cand_out->Height();
                    const u64 in_area = u64{cand_in->Width()} * cand_in->Height();
                    const bool strict_upscale = out_area > in_area;
                    const bool same_fmt_type =
                        cand_in->format == cand_out->format && cand_in->r_type == cand_out->r_type;
                    const bool better =
                        !best_valid ||
                        (strict_upscale != best_strict_upscale
                             ? strict_upscale
                             : (same_fmt_type != best_same_fmt_type
                                    ? same_fmt_type
                                    : (out_area != best_out_area ? out_area > best_out_area
                                                                 : in_area > best_in_area)));
                    if (better) {
                        best_valid = true;
                        best_strict_upscale = strict_upscale;
                        best_same_fmt_type = same_fmt_type;
                        best_out_area = out_area;
                        best_in_area = in_area;
                        input = cand_in;
                        output = cand_out;
                    }
                }
            }
            if (input && output) {
                pair_source = "handle_fallback";
                log_fallback_diag(pair_source, false, false);
            } else {
                // Only permit blind cbuf0 scan when the program actually issues texture/image ops,
                // preventing hidden-layer DLSS tensor passes (reads=0, stores=0, tex=0) from
                // aliasing and overwriting the scene render target.
                bool has_tex_ops = !reads.empty() || !stores.empty();
                if (!has_tex_ops) {
                    std::array<u32, 0x400> block{};
                    bool hit_zero = false;
                    for (u64 offset = 0; offset < 0x8000 && !hit_zero && !has_tex_ops;
                         offset += sizeof(block)) {
                        if (!memory_manager.IsFullyMappedRange(program + offset, sizeof(block))) {
                            break;
                        }
                        memory_manager.ReadBlock(program + offset, block.data(), sizeof(block));
                        for (size_t word = 0; word < block.size(); word += 4) {
                            if (block[word] == 0U && block[word + 1] == 0U &&
                                block[word + 2] == 0U && block[word + 3] == 0U) {
                                hit_zero = true;
                                break;
                            }
                            const u32 op = block[word] & 0xfffU;
                            if (op == 0xf60U || op == 0xf63U || op == 0xf66U || op == 0x361U ||
                                op == 0x367U || op == 0x998U || op == 0x99cU) {
                                has_tex_ops = true;
                                break;
                            }
                        }
                    }
                }
                if (has_tex_ops &&
                    VideoCore::Nx2Upscaler::DiscoverPair(
                        memory_manager, cbuf_address, cbuf.size.Value(), regs.tic.Address(),
                        regs.tic.limit, false, scan_in, scan_out, temporal_slot, &used_known_slot,
                        true)) {
                    input = scan_in;
                    output = scan_out;
                    pair_source = "scan_fallback";
                    log_fallback_diag(pair_source, false, true);
                } else {
                    log_fail("discover_pair_failed");
                    return false;
                }
            }
        }
    }
    if (!VideoCore::Nx2Upscaler::BlitFormatForTic(*input) ||
        !VideoCore::Nx2Upscaler::BlitFormatForTic(*output)) {
        log_fail("unsupported_blit_format");
        return false;
    }
    const auto [known, inserted] = decodes_srgb.try_emplace(program, false);
    if (inserted) {
        known->second = VideoCore::Nx2Upscaler::DetectSrgbDecodePass(memory_manager, program);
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
    VideoCore::Nx2Upscaler::UpscaleDescriptor desc{};
    desc.color_in = *input;
    desc.color_out = *output;
    desc.decodes_srgb = known->second;
    desc.regions = regions;
    if (temporal_slot && dlss_motion_vectors && dlss_motion_color == input->Address()) {
        desc.motion_vectors = dlss_motion_vectors;
    }
    if (frame_jitter && frame_jitter->color == input->Address() &&
        frame_jitter->width == input->Width() && frame_jitter->height == input->Height()) {
        desc.jitter = frame_jitter->offset;
        desc.has_jitter = true;
    } else if (desc.motion_vectors) {
        desc.jitter = dlss_jitter;
        desc.has_jitter = true;
    }
    const bool use_history = desc.motion_vectors.has_value();
    const auto res = VideoCore::Nx2Upscaler::DispatchUpscale(*rasterizer, desc, mode, use_history);
    if (res.succeeded && logged_upscale_programs.insert(program).second) {
        const auto src_surf = VideoCore::Nx2Upscaler::ToFermiSurface(*input);
        const auto dst_surf = VideoCore::Nx2Upscaler::ToFermiSurface(*output);
        const u32 src_x = regions ? regions->source[0] : 0U;
        const u32 src_y = regions ? regions->source[1] : 0U;
        const u32 src_w = regions ? (regions->source[2] - regions->source[0]) : input->Width();
        const u32 src_h = regions ? (regions->source[3] - regions->source[1]) : input->Height();
        const u32 dst_x = regions ? regions->destination[0] : 0U;
        const u32 dst_y = regions ? regions->destination[1] : 0U;
        const u32 dst_w =
            regions ? (regions->destination[2] - regions->destination[0]) : output->Width();
        const u32 dst_h =
            regions ? (regions->destination[3] - regions->destination[1]) : output->Height();
        LOG_INFO(HW_GPU,
                 "Upscale stand-in for native compute {:#x}: {}x{} -> {}x{} (source={}, "
                 "temporal={}, srgb={}, has_regions={}, blit=({},{} {}x{} -> {},{} {}x{}), "
                 "src.layer={}, dst.layer={})",
                 program, input->Width(), input->Height(), output->Width(), output->Height(),
                 pair_source, res.used_temporal, known->second, regions.has_value(), src_x, src_y,
                 src_w, src_h, dst_x, dst_y, dst_w, dst_h, src_surf ? src_surf->layer : 0U,
                 dst_surf ? dst_surf->layer : 0U);
    } else if (!res.succeeded) {
        log_fail("dispatch_upscale_failed");
    }
    return res.succeeded;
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
