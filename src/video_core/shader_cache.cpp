// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <string_view>
#include <vector>

#include "common/assert.h"
#include "common/cityhash.h"
#include "shader_recompiler/frontend/maxwell/control_flow.h"
#include "shader_recompiler/exception.h"
#include "shader_recompiler/object_pool.h"
#include "video_core/control/channel_state.h"
#include "video_core/dirty_flags.h"
#include "video_core/engines/kepler_compute.h"
#include "video_core/engines/maxwell_3d.h"
#include "video_core/host1x/gpu_device_memory_manager.h"
#include "video_core/memory_manager.h"
#include <atomic>
#include "common/settings.h"
#include "video_core/nx2.h"
#include "video_core/shader_cache.h"
#include "video_core/fire_emblem_upscale.h"
#include "video_core/shader_environment.h"
#include "video_core/texture_cache/util.h"

namespace VideoCommon {

void ShaderCache::InvalidateRegion(VAddr addr, size_t size) {
    std::scoped_lock lock{invalidation_mutex};
    InvalidatePagesInRegion(addr, size);
    RemovePendingShaders();
}

void ShaderCache::OnCacheInvalidation(VAddr addr, size_t size) {
    std::scoped_lock lock{invalidation_mutex};
    InvalidatePagesInRegion(addr, size);
}

void ShaderCache::SyncGuestHost() {
    std::scoped_lock lock{invalidation_mutex};
    RemovePendingShaders();
}

ShaderCache::ShaderCache(Tegra::MaxwellDeviceMemoryManager& device_memory_)
    : shader_compat{GetActiveShaderCompatFlags()}, device_memory{device_memory_} {}

// Task and mesh programs are translated with the mesh registers and the header of the pass-through
// geometry program (per-primitive outputs), so pipelines are keyed by them too.
u64 ShaderCache::MeshStateHash() const {
    using Regs = Tegra::Engines::Maxwell3D::Regs;
    const auto& regs{maxwell3d->regs};
    std::array<u32, 3 + 20> state{regs.reg_array[Regs::MeshShaderA], regs.reg_array[Regs::MeshShaderB],
                                  regs.reg_array[Regs::MeshInitShader]};
    if (regs.IsShaderConfigEnabled(Regs::ShaderType::Geometry)) {
        const auto& geometry{regs.pipelines[static_cast<size_t>(Regs::ShaderType::Geometry)]};
        const GPUVAddr address{(static_cast<u64>(geometry.reserved[0] & 0x1ffff) << 32) |
                               geometry.reserved[1]};
        if (gpu_memory->IsFullyMappedRange(address, 20 * sizeof(u32))) {
            gpu_memory->ReadBlockUnsafe(address, state.data() + 3, 20 * sizeof(u32));
        }
    }
    return Common::CityHash64(reinterpret_cast<const char*>(state.data()), sizeof(state)) | 1;
}

bool ShaderCache::RefreshStages(std::array<u64, 6>& unique_hashes) try {
    auto& dirty{maxwell3d->dirty.flags};
    if (!dirty[VideoCommon::Dirty::Shaders]) {
        return last_shaders_valid;
    }
    dirty[VideoCommon::Dirty::Shaders] = false;

    const GPUVAddr base_addr{maxwell3d->regs.program_region.Address()};
    const bool native = maxwell3d->GetNativeMacroEngine().native_turing;
    const bool mesh{native && maxwell3d->regs.IsMeshEnabled()};
    RefreshShaderCompatFlags();
    staged_gfx_hashes.fill(0);
    const bool enable_native_gs = !shader_compat.disable_native_geometry_stage;
    for (size_t index = 0; index < Tegra::Engines::Maxwell3D::Regs::MaxShaderProgram; ++index) {
        if (!maxwell3d->regs.IsShaderConfigEnabled(index)) {
            unique_hashes[index] = 0;
            continue;
        }
        const auto& shader_config{maxwell3d->regs.pipelines[index]};
        const auto program{static_cast<Tegra::Engines::Maxwell3D::Regs::ShaderType>(index)};
        if (program == Tegra::Engines::Maxwell3D::Regs::ShaderType::Pixel &&
            !maxwell3d->regs.rasterize_enable) {
            unique_hashes[index] = 0;
            continue;
        }
        if (mesh && program == Tegra::Engines::Maxwell3D::Regs::ShaderType::Geometry) {
            // A header without code: the mesh program's environment reads its output map.
            unique_hashes[index] = 0;
            continue;
        }
        const bool allowed_native_stage =
            program == Tegra::Engines::Maxwell3D::Regs::ShaderType::VertexA ||
            program == Tegra::Engines::Maxwell3D::Regs::ShaderType::VertexB ||
            program == Tegra::Engines::Maxwell3D::Regs::ShaderType::TessellationInit ||
            program == Tegra::Engines::Maxwell3D::Regs::ShaderType::Tessellation ||
            (enable_native_gs &&
             program == Tegra::Engines::Maxwell3D::Regs::ShaderType::Geometry) ||
            program == Tegra::Engines::Maxwell3D::Regs::ShaderType::Pixel;
        if (native && !allowed_native_stage) {
            last_shaders_valid = false;
            static std::atomic<u32> rejected_stage_shaders{0};
            if (rejected_stage_shaders.fetch_add(1, std::memory_order_relaxed) < 32) {
                LOG_WARNING(HW_GPU, "Native graphics shader skipped: Unsupported native graphics shader stage {}",
                            static_cast<u32>(program));
                Common::Log::WriteGameDiag(
                    "SHADER.SKIP",
                    fmt::format("stage={} reason=unsupported_stage", static_cast<u32>(program)));
            }
            static std::atomic<u32> gs_diag_hits{0};
            if (program == Tegra::Engines::Maxwell3D::Regs::ShaderType::Geometry &&
                gs_diag_hits.fetch_add(1, std::memory_order_relaxed) < 8) {
                const auto& regs = maxwell3d->regs;
                u64 ptr410 = 0, sz410 = 0, ptr420 = 0, sz420 = 0;
                const auto& cbuf0 = maxwell3d->state.shader_stages[3].const_buffers[0];
                if (cbuf0.enabled && cbuf0.size >= 0x430 &&
                    gpu_memory->IsFullyMappedRange(cbuf0.address + 0x410, 0x20)) {
                    ptr410 = gpu_memory->Read<u64>(cbuf0.address + 0x410);
                    sz410 = gpu_memory->Read<u64>(cbuf0.address + 0x418);
                    ptr420 = gpu_memory->Read<u64>(cbuf0.address + 0x420);
                    sz420 = gpu_memory->Read<u64>(cbuf0.address + 0x428);
                }
                Common::Log::WriteGameDiag(
                    "GS.SKIP_INFO",
                    fmt::format("rt0=({},{:#x}) rt1=({},{:#x}) z=({},{:#x}) mask=({:#x},{:#x}) rast={} cbuf0={}@({:#x},{:#x}) p410=({:#x},{:#x}) p420=({:#x},{:#x})",
                                static_cast<u32>(regs.rt[0].format), regs.rt[0].Address(),
                                static_cast<u32>(regs.rt[1].format), regs.rt[1].Address(),
                                static_cast<u32>(regs.zeta.format), regs.zeta.Address(),
                                regs.color_mask[0].raw, regs.color_mask[1].raw,
                                regs.rasterize_enable, cbuf0.enabled ? 1 : 0, cbuf0.address, cbuf0.size,
                                ptr410, sz410, ptr420, sz420));
            }
            return false;
        }
        const GPUVAddr shader_addr{native
            ? (static_cast<u64>(shader_config.reserved[0] & 0x1ffff) << 32) | shader_config.reserved[1]
            : base_addr + shader_config.offset};
        const std::optional<VAddr> cpu_shader_addr{gpu_memory->GpuToCpuAddress(shader_addr)};
        if (!cpu_shader_addr) {
            static std::atomic<u32> invalid_gfx_addr_errs{0};
            if (invalid_gfx_addr_errs.fetch_add(1, std::memory_order_relaxed) < 16) {
                LOG_ERROR(HW_GPU, "Invalid GPU address for shader {:#016x}", shader_addr);
            }
            unique_hashes[index] = 0;
            continue;
        }
        const ShaderInfo* shader_info{TryGet(*cpu_shader_addr)};
        if (!shader_info) {
            if (native && has_failed_native_shaders.load(std::memory_order_relaxed)) {
                std::scoped_lock lock{lookup_mutex};
                if (failed_native_shaders.contains(*cpu_shader_addr)) {
                    last_shaders_valid = false;
                    return false;
                }
            }
            const u32 start_address{native ? 0 : shader_config.offset};
            try {
                staged_gfx_envs[index] = GraphicsEnvironment{*maxwell3d, *gpu_memory, program,
                                                             native ? shader_addr : base_addr, start_address};
                shader_info = MakeShaderInfo(staged_gfx_envs[index], *cpu_shader_addr);
                staged_gfx_hashes[index] = shader_info->unique_hash;
            } catch (const Shader::Exception& error) {
                if (!native) throw;
                {
                    std::scoped_lock lock{lookup_mutex};
                    if (failed_native_shaders.insert(*cpu_shader_addr).second) {
                        const u64 page = (*cpu_shader_addr) >> YUZU_PAGEBITS;
                        if (++failed_native_page_refs[page] == 1) {
                            device_memory.UpdatePagesCachedCount(page << YUZU_PAGEBITS, YUZU_PAGESIZE, 1);
                        }
                    }
                    has_failed_native_shaders.store(true, std::memory_order_relaxed);
                }
                last_shaders_valid = false;
                static std::atomic<u32> rejected_gfx_shaders{0};
                if (rejected_gfx_shaders.fetch_add(1, std::memory_order_relaxed) < 32) {
                    LOG_WARNING(HW_GPU, "Native graphics shader skipped: {}", error.what());
                    Common::Log::WriteGameDiag(
                        "SHADER.SKIP",
                        fmt::format("stage={} addr={:#x} error={}", static_cast<u32>(program),
                                    shader_addr, error.what()));
                }
                return false;
            }
        }
        shader_infos[index] = shader_info;
        unique_hashes[index] = shader_info->unique_hash;
        if (mesh && (program == Tegra::Engines::Maxwell3D::Regs::ShaderType::VertexB ||
                     program == Tegra::Engines::Maxwell3D::Regs::ShaderType::Tessellation)) {
            unique_hashes[index] ^= MeshStateHash();
        }
    }
    last_shaders_valid = true;
    return true;
} catch (const Shader::Exception& error) {
    auto& native = maxwell3d->GetNativeMacroEngine();
    if (!native.native_turing) throw;
    last_shaders_valid = false;
    static std::atomic<u32> rejected_gfx_shaders{0};
    if (rejected_gfx_shaders.fetch_add(1, std::memory_order_relaxed) < 32) {
        LOG_WARNING(HW_GPU, "Native graphics shader skipped: {}", error.what());
    }
    return false;
}

const ShaderInfo* ShaderCache::ComputeShader() {
    const GPUVAddr program_base{kepler_compute->regs.code_loc.Address()};
    const auto& qmd{kepler_compute->launch_description};
    const GPUVAddr shader_addr{program_base + qmd.program_start};
    const std::optional<VAddr> cpu_shader_addr{gpu_memory->GpuToCpuAddress(shader_addr)};
    if (!cpu_shader_addr) {
        static std::atomic<u32> invalid_comp_addr_errs{0};
        if (invalid_comp_addr_errs.fetch_add(1, std::memory_order_relaxed) < 16) {
            LOG_ERROR(HW_GPU, "Invalid GPU address for shader {:#016x}", shader_addr);
        }
        return nullptr;
    }
    const bool native = kepler_compute->IsNativeMode();
    const char* fe_option = Settings::GetDebugOverride("EDEN_NX2_FE_SPATIAL_UPSCALE");
    if (fe_option == nullptr &&
        Settings::values.nx2_dlss_mode.GetValue() != Settings::Nx2DlssMode::Off) {
        fe_option = Settings::GetDebugOverride("EDEN_NX2_DLSS_REPLACEMENT");
    }
    const u64 current_program_id = Settings::GetCurrentProgramID();
    if (native) {
        u64 known_key{};
        {
            std::scoped_lock lock{lookup_mutex};
            if (const auto it = native_compute_keys.find(*cpu_shader_addr);
                it != native_compute_keys.end()) {
                known_key = it->second;
            }
        }
        if (known_key != 0) {
            if (kepler_compute->BypassOotNetwork(current_program_id, known_key)) {
                throw VideoCommon::FireEmblemUpscale::DispatchReplaced{};
            }
            if (VideoCommon::FireEmblemUpscale::IsPrepass(current_program_id, known_key)) {
                kepler_compute->CaptureFireEmblemJitter();
                kepler_compute->RememberDlssMotionVectors();
            } else if (VideoCommon::FireEmblemUpscale::UseSpatialStandIn(current_program_id, known_key,
                                                                        fe_option)) {
                if (kepler_compute->TryFireEmblemSpatialUpscale()) {
                    throw VideoCommon::FireEmblemUpscale::DispatchReplaced{};
                }
            }
        }
    }
    staged_compute_hash = 0;
    if (const ShaderInfo* const shader = TryGet(*cpu_shader_addr)) {
        return shader;
    }
    if (native && !kepler_compute->AllowEmulatedTensorOps() &&
        has_failed_native_shaders.load(std::memory_order_relaxed)) {
        std::scoped_lock lock{lookup_mutex};
        if (failed_native_shaders.contains(*cpu_shader_addr)) {
            return nullptr;
        }
    }
    bool replaced = false;
    u64 captured_key = 0;
    const auto on_native_key = [&](u64 key) -> bool {
        captured_key = key;
        if (kepler_compute->BypassOotNetwork(current_program_id, key)) {
            replaced = true;
            return true;
        }
        if (VideoCommon::FireEmblemUpscale::IsPrepass(current_program_id, key)) {
            kepler_compute->CaptureFireEmblemJitter();
            kepler_compute->RememberDlssMotionVectors();
            return false;
        }
        if (VideoCommon::FireEmblemUpscale::UseSpatialStandIn(current_program_id, key, fe_option)) {
            if (kepler_compute->TryFireEmblemSpatialUpscale()) {
                replaced = true;
                return true;
            }
        }
        return false;
    };
    try {
        const bool allow_emulated_tensor = native && kepler_compute->AllowEmulatedTensorOps();
        ComputeEnvironment env{*kepler_compute, *gpu_memory, program_base, qmd.program_start,
                               native ? on_native_key : std::function<bool(u64)>{},
                               allow_emulated_tensor};
        if (native && captured_key != 0) {
            std::scoped_lock lock{lookup_mutex};
            native_compute_keys[*cpu_shader_addr] = captured_key;
        }
        if (replaced) {
            throw VideoCommon::FireEmblemUpscale::DispatchReplaced{};
        }
        const ShaderInfo* const info = MakeShaderInfo(env, *cpu_shader_addr);
        if (info) {
            if (native && kepler_compute->AllowEmulatedTensorOps()) {
                std::scoped_lock lock{lookup_mutex};
                if (failed_native_shaders.erase(*cpu_shader_addr) > 0) {
                    const u64 page = (*cpu_shader_addr) >> YUZU_PAGEBITS;
                    if (const auto pit = failed_native_page_refs.find(page);
                        pit != failed_native_page_refs.end() && --pit->second == 0) {
                        device_memory.UpdatePagesCachedCount(page << YUZU_PAGEBITS, YUZU_PAGESIZE,
                                                             -1);
                        failed_native_page_refs.erase(pit);
                    }
                }
            }
            staged_compute_env = std::move(env);
            staged_compute_hash = info->unique_hash;
        }
        return info;
    } catch (const Shader::Exception& error) {
        if (!native && !VideoCore::Nx2IsActive() && !Settings::IsCurrentProgramSwitch2()) {
            throw;
        }
        if (native) {
            std::scoped_lock lock{lookup_mutex};
            if (captured_key != 0) {
                native_compute_keys[*cpu_shader_addr] = captured_key;
            }
            if (!VideoCommon::FireEmblemUpscale::UseSpatialStandIn(current_program_id, captured_key,
                                                                   fe_option)) {
                if (failed_native_shaders.insert(*cpu_shader_addr).second) {
                    const u64 page = (*cpu_shader_addr) >> YUZU_PAGEBITS;
                    if (++failed_native_page_refs[page] == 1) {
                        device_memory.UpdatePagesCachedCount(page << YUZU_PAGEBITS, YUZU_PAGESIZE, 1);
                    }
                }
                has_failed_native_shaders.store(true, std::memory_order_relaxed);
            }
        }
        if (native && !kepler_compute->AllowEmulatedTensorOps()) {
            const std::string_view err_msg{error.what()};
            if (err_msg.find("matrix multiply") != std::string_view::npos ||
                err_msg.find("tensor") != std::string_view::npos) {
                kepler_compute->MarkLastComputeTensorRejected();
            }
        }
        static std::atomic<u32> rejected_comp_shaders{0};
        if (rejected_comp_shaders.fetch_add(1, std::memory_order_relaxed) < 32) {
            LOG_WARNING(HW_GPU, "Native compute shader skipped: {}", error.what());
        }
        return nullptr;
    }
}

void ShaderCache::GetGraphicsEnvironments(GraphicsEnvironments& result,
                                          const std::array<u64, NUM_PROGRAMS>& unique_hashes) {
    size_t env_index{};
    const GPUVAddr base_addr{maxwell3d->regs.program_region.Address()};
    const bool native = maxwell3d->GetNativeMacroEngine().native_turing;
    try {
        for (size_t index = 0; index < NUM_PROGRAMS; ++index) {
            if (unique_hashes[index] == 0) {
                continue;
            }
            const auto program{static_cast<Tegra::Engines::Maxwell3D::Regs::ShaderType>(index)};
            auto& env{result.envs[index]};
            if (shader_infos[index] && staged_gfx_hashes[index] == shader_infos[index]->unique_hash) {
                env = std::move(staged_gfx_envs[index]);
                env.SetCachedSize(shader_infos[index]->size_bytes);
                staged_gfx_hashes[index] = 0;
            } else {
                const auto& config = maxwell3d->regs.pipelines[index];
                const u32 start_address{native ? 0 : config.offset};
                const GPUVAddr address = native
                    ? (static_cast<u64>(config.reserved[0] & 0x1ffff) << 32) | config.reserved[1]
                    : base_addr;
                env = GraphicsEnvironment{*maxwell3d, *gpu_memory, program, address, start_address};
                env.SetCachedSize(shader_infos[index]->size_bytes);
            }
            result.env_ptrs[env_index++] = &env;
        }
    } catch (const Shader::Exception& error) {
        if (!native) {
            throw;
        }
        result.env_ptrs.fill(nullptr);
        LOG_WARNING(HW_GPU, "Native graphics environment capture failed: {}", error.what());
    }
}

bool ShaderCache::TakeStagedComputeEnvironment(u64 unique_hash, ComputeEnvironment& out_env) {
    if (unique_hash != 0 && staged_compute_hash == unique_hash) {
        out_env = std::move(staged_compute_env);
        staged_compute_hash = 0;
        return true;
    }
    return false;
}

ShaderInfo* ShaderCache::TryGet(VAddr addr) const {
    std::scoped_lock lock{lookup_mutex};

    const auto it = lookup_cache.find(addr);
    if (it == lookup_cache.end()) {
        return nullptr;
    }
    return it->second->data;
}

void ShaderCache::Register(std::unique_ptr<ShaderInfo> data, VAddr addr, size_t size) {
    std::scoped_lock lock{invalidation_mutex, lookup_mutex};

    const VAddr addr_end = addr + size;
    Entry* const entry = NewEntry(addr, addr_end, data.get());

    const u64 page_end = (addr_end + YUZU_PAGESIZE - 1) >> YUZU_PAGEBITS;
    for (u64 page = addr >> YUZU_PAGEBITS; page < page_end; ++page) {
        invalidation_cache[page].push_back(entry);
    }

    storage.push_back(std::move(data));

    device_memory.UpdatePagesCachedCount(addr, size, 1);
}

void ShaderCache::InvalidatePagesInRegion(VAddr addr, size_t size) {
    const VAddr addr_end = addr + size;
    if (has_failed_native_shaders.load(std::memory_order_relaxed)) {
        std::scoped_lock lock{lookup_mutex};
        for (auto it = failed_native_shaders.begin(); it != failed_native_shaders.end();) {
            if (*it >= addr && *it < addr_end) {
                const u64 page = (*it) >> YUZU_PAGEBITS;
                if (auto pit = failed_native_page_refs.find(page); pit != failed_native_page_refs.end()) {
                    if (--pit->second == 0) {
                        failed_native_page_refs.erase(pit);
                        device_memory.UpdatePagesCachedCount(page << YUZU_PAGEBITS, YUZU_PAGESIZE, -1);
                    }
                }
                it = failed_native_shaders.erase(it);
            } else {
                ++it;
            }
        }
        if (failed_native_shaders.empty()) {
            has_failed_native_shaders.store(false, std::memory_order_relaxed);
        }
    }
    if (!native_compute_keys.empty()) {
        std::scoped_lock lock{lookup_mutex};
        for (auto it = native_compute_keys.begin(); it != native_compute_keys.end();) {
            if (it->first >= addr && it->first < addr_end) {
                it = native_compute_keys.erase(it);
            } else {
                ++it;
            }
        }
    }
    const u64 page_end = (addr_end + YUZU_PAGESIZE - 1) >> YUZU_PAGEBITS;
    for (u64 page = addr >> YUZU_PAGEBITS; page < page_end; ++page) {
        auto it = invalidation_cache.find(page);
        if (it == invalidation_cache.end()) {
            continue;
        }
        InvalidatePageEntries(it->second, addr, addr_end);
    }
}

void ShaderCache::RemovePendingShaders() {
    if (marked_for_removal.empty()) {
        return;
    }
    // Remove duplicates
    std::ranges::sort(marked_for_removal);
    marked_for_removal.erase(std::unique(marked_for_removal.begin(), marked_for_removal.end()),
                             marked_for_removal.end());
    ankerl::unordered_dense::set<ShaderInfo*> removed_shaders;
    removed_shaders.reserve(marked_for_removal.size());
    std::scoped_lock lock{lookup_mutex};
    for (Entry* const entry : marked_for_removal) {
        removed_shaders.insert(entry->data);
        auto const it = lookup_cache.find(entry->addr_start);
        ASSERT(it != lookup_cache.end());
        lookup_cache.erase(it);
    }
    marked_for_removal.clear();

    if (!removed_shaders.empty()) {
        // Remove the given shaders from the cache
        std::erase_if(storage, [&removed_shaders](const std::unique_ptr<ShaderInfo>& shader) {
            return removed_shaders.contains(shader.get());
        });
    }
}

void ShaderCache::InvalidatePageEntries(std::vector<Entry*>& entries, VAddr addr, VAddr addr_end) {
    size_t index = 0;
    while (index < entries.size()) {
        Entry* const entry = entries[index];
        if (!entry->Overlaps(addr, addr_end)) {
            ++index;
            continue;
        }

        UnmarkMemory(entry);
        RemoveEntryFromInvalidationCache(entry);
        marked_for_removal.push_back(entry);
    }
}

void ShaderCache::RemoveEntryFromInvalidationCache(const Entry* entry) {
    const u64 page_end = (entry->addr_end + YUZU_PAGESIZE - 1) >> YUZU_PAGEBITS;
    for (u64 page = entry->addr_start >> YUZU_PAGEBITS; page < page_end; ++page) {
        const auto entries_it = invalidation_cache.find(page);
        ASSERT(entries_it != invalidation_cache.end());
        std::vector<Entry*>& entries = entries_it->second;

        const auto entry_it = std::ranges::find(entries, entry);
        ASSERT(entry_it != entries.end());
        *entry_it = entries.back();
        entries.pop_back();
    }
}

void ShaderCache::UnmarkMemory(Entry* entry) {
    if (!entry->is_memory_marked) {
        return;
    }
    entry->is_memory_marked = false;

    const VAddr addr = entry->addr_start;
    const size_t size = entry->addr_end - addr;
    device_memory.UpdatePagesCachedCount(addr, size, -1);
}

ShaderCache::Entry* ShaderCache::NewEntry(VAddr addr, VAddr addr_end, ShaderInfo* data) {
    auto entry = std::make_unique<Entry>(Entry{addr, addr_end, data});
    Entry* const entry_pointer = entry.get();

    lookup_cache.emplace(addr, std::move(entry));
    return entry_pointer;
}

const ShaderInfo* ShaderCache::MakeShaderInfo(GenericEnvironment& env, VAddr cpu_addr) {
    auto info = std::make_unique<ShaderInfo>();
    if (const std::optional<u64> cached_hash{env.Analyze()}) {
        info->unique_hash = *cached_hash;
        info->size_bytes = env.CachedSizeBytes();
    } else {
        // Slow path, not really hit on commercial games
        // Build a control flow graph to get the real shader size
        Shader::ObjectPool<Shader::Maxwell::Flow::Block> flow_block;
        Shader::Maxwell::Flow::CFG cfg{env, flow_block, env.StartAddress()};
        info->unique_hash = env.CalculateHash();
        info->size_bytes = env.ReadSizeBytes();
    }
    info->native_program_key = env.NativeProgramKey();
    info->compat = shader_compat;
    const size_t size_bytes{env.SourceSizeBytes() ? env.SourceSizeBytes() : info->size_bytes};
    const ShaderInfo* const result{info.get()};
    Register(std::move(info), cpu_addr, size_bytes);
    return result;
}

} // namespace VideoCommon
