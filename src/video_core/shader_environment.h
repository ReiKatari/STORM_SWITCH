// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <type_traits>
#include <ankerl/unordered_dense.h>
#include <vector>

#include "common/common_types.h"
#include "common/polyfill_thread.h"
#include "common/unique_function.h"
#include "shader_recompiler/environment.h"
#include "shader_recompiler/runtime_info.h"
#include "video_core/engines/maxwell_3d.h"

namespace Tegra {
class Memorymanager;
}

namespace VideoCommon {

// Current Switch 2 (Ampere -> Maxwell) lowering ABI version stored in versioned cache records.
inline constexpr u32 NX2_SHADER_ABI_VERSION = 13;

// Sentinel prefix for length+CRC32 framed records in vulkan.bin / vulkan_mesh.bin / opengl.bin.
// Cannot collide with legacy record headers whose leading u32 is num_envs (1..MaxShaderProgram).
inline constexpr u32 PIPELINE_RECORD_MAGIC = 0x53524331U;

[[nodiscard]] u32 ComputePipelineRecordCrc32(const void* data, size_t size) noexcept;
void ClosePipelineCacheFile(const std::filesystem::path& filename);
void CloseAllPipelineCacheFiles();

/// Returns active per-title shader compatibility flags set by the loaded game profile
/// (GameFixDatabase) with optional debug-override precedence (e.g. EDEN_NX2_ENABLE_GS).
[[nodiscard]] Shader::ShaderCompatFlags GetActiveShaderCompatFlags() noexcept;

struct NativeEnvExtra {
    std::vector<std::pair<u64, u8>> storage_pointer_types;
    std::array<u32, 3> mesh_registers{};
    Shader::ProgramHeader mesh_primitive_header{};
    bool has_native_meta{false};
};

[[nodiscard]] inline bool MatchesEnvSnapshot(Shader::Environment& env, const Shader::EnvSnapshot& snap,
                                             const NativeEnvExtra* native_extra = nullptr) {
    if (!snap.cacheable || env.HasHLEMacroState()) return false;
    if (!env.IsNativeProgram()) return env.MatchesAndPopulate(snap);
    if (env.LocalMemorySize() != snap.local_memory_size || env.SharedMemorySize() != snap.shared_memory_size ||
        env.TextureBoundBuffer() != snap.texture_bound || env.WorkgroupSize() != snap.workgroup_size)
        return false;
    try {
        if (env.ReadViewportTransformState() != snap.viewport_transform_state) return false;
        for (const auto& [h, exp] : snap.texture_types) if (env.ReadTextureType(h) != exp) return false;
        for (const auto& [h, exp] : snap.texture_pixel_formats) if (env.ReadTexturePixelFormat(h) != exp) return false;
        for (const auto& [k, exp] : snap.cbuf_values) {
            if (env.ReadCbufValue(static_cast<u32>(k >> 32), static_cast<u32>(k & 0xffffffffULL)) != exp) return false;
        }
        if (native_extra && native_extra->has_native_meta) {
            if (env.MeshRegisters() != native_extra->mesh_registers ||
                std::memcmp(&env.MeshPrimitiveHeader(), &native_extra->mesh_primitive_header, sizeof(Shader::ProgramHeader)) != 0)
                return false;
            for (const auto& [k, val] : native_extra->storage_pointer_types) {
                const u32 idx = static_cast<u32>(k >> 32) & 0xffU, off = static_cast<u32>(k & 0xffffffffULL);
                const bool ok = (k & (u64{1} << 63)) != 0
                    ? env.IsCbufIndirectStorageBufferPointer(idx, off, static_cast<u32>((k >> 40) & 0x3fffffU))
                    : env.IsCbufStorageBufferPointer(idx, off);
                if (ok != (val != 0)) return false;
            }
        }
    } catch (const Shader::Exception&) {
        return false;
    }
    return true;
}

class GenericEnvironment : public Shader::Environment {
public:
    explicit GenericEnvironment() = default;
    explicit GenericEnvironment(Tegra::MemoryManager& gpu_memory_, GPUVAddr program_base_,
                                u32 start_address_);

    ~GenericEnvironment() override;

    [[nodiscard]] u32 TextureBoundBuffer() const final;

    [[nodiscard]] u32 LocalMemorySize() const final;

    [[nodiscard]] u32 SharedMemorySize() const final;

    [[nodiscard]] std::array<u32, 3> WorkgroupSize() const final;

    [[nodiscard]] u64 ReadInstruction(u32 address) final;

    [[nodiscard]] u32 TranslateProgramAddress(u32 address) const override;
    [[nodiscard]] bool IsNativeProgram() const override {
        return native_source_size != 0;
    }

    [[nodiscard]] bool IsCbufStorageBufferPointer(u32 index, u32 offset) override;

    [[nodiscard]] bool IsCbufIndirectStorageBufferPointer(u32 index, u32 offset,
                                                          u32 indirect) override;

    [[nodiscard]] virtual std::optional<u32> ReadTrapGuardConstant(u32 bank, u32 offset) const {
        return std::nullopt;
    }

    [[nodiscard]] std::optional<u64> Analyze();

    void SetCachedSize(size_t size_bytes);

    [[nodiscard]] size_t CachedSizeWords() const noexcept;

    [[nodiscard]] size_t CachedSizeBytes() const noexcept;

    [[nodiscard]] size_t ReadSizeBytes() const noexcept;

    [[nodiscard]] size_t SourceSizeBytes() const noexcept {
        return native_source_size;
    }

    [[nodiscard]] u64 NativeProgramKey() const noexcept {
        return native_program_key;
    }

    [[nodiscard]] bool CanBeSerialized() const noexcept;

    [[nodiscard]] u64 CalculateHash() const;

    void Dump(u64 pipeline_hash, u64 shader_hash) override;

    void Serialize(std::ostream& file) const;

    void SerializeMeshMetadata(std::ostream& file) const;

    [[nodiscard]] Shader::EnvSnapshot CaptureEnvSnapshot() const override;
    [[nodiscard]] NativeEnvExtra CaptureNativeEnvExtra() const;

    bool HasHLEMacroState() const override {
        return has_hle_engine_state;
    }

protected:
    std::optional<u64> TryFindSize();

    void InitializeNativeCode(u32 source_header_size = 128,
                              const std::function<bool(u64)>& on_native_key = {},
                              bool geometry_stage = false, u8 tessellation_stage = 0,
                              bool is_compute = false, bool allow_emulated_tensor = false);
    size_t native_source_size{};
    u64 native_program_key{};
    std::vector<std::array<u32, 4>> native_source_instructions;
    std::vector<u32> native_verified_traps;
    u64 native_code_address{};
    u8 native_lowering_flags{};

    Tegra::Texture::TICEntry ReadTextureInfo(GPUVAddr tic_addr, u32 tic_limit,
                                             bool via_header_index, u32 raw);

    Tegra::MemoryManager* gpu_memory{};
    GPUVAddr program_base{};

    std::vector<u64> code;
    ankerl::unordered_dense::map<u32, Shader::TextureType> texture_types;
    ankerl::unordered_dense::map<u32, Shader::TexturePixelFormat> texture_pixel_formats;
    ankerl::unordered_dense::map<u64, u32> cbuf_values;
    ankerl::unordered_dense::map<u64, u8> storage_pointer_types;
    ankerl::unordered_dense::map<u64, Shader::ReplaceConstant> cbuf_replacements;

    u32 local_memory_size{};
    u32 texture_bound{};
    u32 shared_memory_size{};
    std::array<u32, 3> workgroup_size{};

    u32 read_lowest = (std::numeric_limits<u32>::max)();
    u32 read_highest = 0;

    u32 cached_lowest = (std::numeric_limits<u32>::max)();
    u32 cached_highest = 0;
    u32 initial_offset = 0;

    u32 viewport_transform_state = 1;

    bool has_unbound_instructions = false;
    bool has_hle_engine_state = false;
};

class GraphicsEnvironment final : public GenericEnvironment {
public:
    explicit GraphicsEnvironment() = default;
    explicit GraphicsEnvironment(Tegra::Engines::Maxwell3D& maxwell3d_,
                                 Tegra::MemoryManager& gpu_memory_,
                                 Tegra::Engines::Maxwell3D::Regs::ShaderType program,
                                 GPUVAddr program_base_, u32 start_address_);

    ~GraphicsEnvironment() override = default;

    u32 ReadCbufValue(u32 cbuf_index, u32 cbuf_offset) override;

    Shader::TextureType ReadTextureType(u32 handle) override;

    Shader::TexturePixelFormat ReadTexturePixelFormat(u32 handle) override;

    bool IsTexturePixelFormatInteger(u32 handle) override;

    u32 ReadViewportTransformState() override;

    [[nodiscard]] std::optional<u32> ReadTrapGuardConstant(u32 bank, u32 offset) const final;

    std::optional<Shader::ReplaceConstant> GetReplaceConstBuffer(u32 bank, u32 offset) override;

private:
    Tegra::Engines::Maxwell3D* maxwell3d{};
    size_t stage_index{};
};

class ComputeEnvironment final : public GenericEnvironment {
public:
    explicit ComputeEnvironment() = default;
    explicit ComputeEnvironment(Tegra::Engines::KeplerCompute& kepler_compute_,
                                Tegra::MemoryManager& gpu_memory_, GPUVAddr program_base_,
                                u32 start_address_,
                                const std::function<bool(u64)>& on_native_key = {},
                                bool allow_emulated_tensor = false);

    ~ComputeEnvironment() override = default;

    u32 ReadCbufValue(u32 cbuf_index, u32 cbuf_offset) override;

    Shader::TextureType ReadTextureType(u32 handle) override;

    Shader::TexturePixelFormat ReadTexturePixelFormat(u32 handle) override;

    bool IsTexturePixelFormatInteger(u32 handle) override;

    u32 ReadViewportTransformState() override;

    [[nodiscard]] std::optional<u32> ReadTrapGuardConstant(u32 bank, u32 offset) const final;

    std::optional<Shader::ReplaceConstant> GetReplaceConstBuffer(
        [[maybe_unused]] u32 bank, [[maybe_unused]] u32 offset) override {
        return std::nullopt;
    }

private:
    Tegra::Engines::KeplerCompute* kepler_compute{};
};

class FileEnvironment final : public Shader::Environment {
public:
    FileEnvironment() = default;
    ~FileEnvironment() override = default;

    FileEnvironment& operator=(FileEnvironment&&) noexcept = default;
    FileEnvironment(FileEnvironment&&) noexcept = default;

    FileEnvironment& operator=(const FileEnvironment&) = delete;
    FileEnvironment(const FileEnvironment&) = delete;

    void Deserialize(std::istream& file);

    void DeserializeMeshMetadata(std::istream& file);

    void Serialize(std::ostream& file) const;

    void SerializeMeshMetadata(std::ostream& file) const;

    [[nodiscard]] u64 ReadInstruction(u32 address) override;

    [[nodiscard]] u32 TranslateProgramAddress(u32 address) const override;

    [[nodiscard]] u32 ReadCbufValue(u32 cbuf_index, u32 cbuf_offset) override;

    [[nodiscard]] Shader::TextureType ReadTextureType(u32 handle) override;

    [[nodiscard]] Shader::TexturePixelFormat ReadTexturePixelFormat(u32 handle) override;

    [[nodiscard]] bool IsTexturePixelFormatInteger(u32 handle) override;

    [[nodiscard]] u32 ReadViewportTransformState() override;

    [[nodiscard]] u32 LocalMemorySize() const override;

    [[nodiscard]] u32 SharedMemorySize() const override;

    [[nodiscard]] u32 TextureBoundBuffer() const override;

    [[nodiscard]] std::array<u32, 3> WorkgroupSize() const override;

    [[nodiscard]] std::optional<Shader::ReplaceConstant> GetReplaceConstBuffer(u32 bank,
                                                                               u32 offset) override;

    [[nodiscard]] bool IsNativeProgram() const override {
        return native_program;
    }

    [[nodiscard]] bool HasNativeGuestSource() const noexcept {
        return has_native_guest_source;
    }

    [[nodiscard]] u32 NativeAbiVersion() const noexcept {
        return native_abi_version;
    }

    [[nodiscard]] u8 NativeLoweringFlags() const noexcept {
        return native_lowering_flags;
    }

    /// Validates or re-lowers a cached Switch 2 native shader record against `expected_abi`.
    /// Returns true if the environment is ready for SPIR-V compilation (setting `updated_hash`
    /// when re-lowering produced a new lowered instruction stream), or false if this legacy
    /// record cannot be migrated and should be skipped without invalidating the cache file.
    [[nodiscard]] bool PrepareNativeForAbi(u32 expected_abi, bool abi_migrated,
                                           std::optional<u64>& updated_hash);

    [[nodiscard]] bool IsCbufStorageBufferPointer(u32 index, u32 offset) override;

    [[nodiscard]] bool IsCbufIndirectStorageBufferPointer(u32 index, u32 offset,
                                                          u32 indirect) override;

    [[nodiscard]] bool HasHLEMacroState() const override {
        return cbuf_replacements.size() != 0;
    }

    void Dump(u64 pipeline_hash, u64 shader_hash) override;

    [[nodiscard]] Shader::EnvSnapshot CaptureEnvSnapshot() const override;
    [[nodiscard]] NativeEnvExtra CaptureNativeEnvExtra() const;

private:
    std::vector<u64> code;
    ankerl::unordered_dense::map<u32, Shader::TextureType> texture_types;
    ankerl::unordered_dense::map<u32, Shader::TexturePixelFormat> texture_pixel_formats;
    ankerl::unordered_dense::map<u64, u32> cbuf_values;
    ankerl::unordered_dense::map<u64, u8> storage_pointer_types;
    ankerl::unordered_dense::map<u64, Shader::ReplaceConstant> cbuf_replacements;
    std::array<u32, 3> workgroup_size{};
    bool native_program{};
    bool has_native_guest_source{};
    u32 native_abi_version{};
    u64 native_code_address{};
    u8 native_lowering_flags{};
    std::vector<std::array<u32, 4>> native_source_instructions;
    std::vector<u32> native_verified_traps;
    u32 local_memory_size{};
    u32 shared_memory_size{};
    u32 texture_bound{};
    u32 read_lowest{};
    u32 read_highest{};
    u32 initial_offset{};
    u32 viewport_transform_state = 1;
};

void SerializePipeline(std::span<const char> key, std::span<const GenericEnvironment* const> envs,
                       const std::filesystem::path& filename, u32 cache_version);

void SerializeMeshPipeline(std::span<const char> key, std::span<const GenericEnvironment* const> envs,
                           const std::filesystem::path& filename, u32 cache_version);

template <typename Key, typename Envs>
    requires std::is_trivially_copyable_v<Key>
        && std::has_unique_object_representations_v<Key>
void SerializePipeline(const Key& key, const Envs& envs, const std::filesystem::path& filename, u32 cache_version) {
    SerializePipeline(std::span(reinterpret_cast<const char*>(&key), sizeof(key)), std::span(envs.data(), envs.size()), filename, cache_version);
}

template <typename Key, typename Envs>
    requires std::is_trivially_copyable_v<Key>
        && std::has_unique_object_representations_v<Key>
void SerializeMeshPipeline(const Key& key, const Envs& envs, const std::filesystem::path& filename, u32 cache_version) {
    SerializeMeshPipeline(std::span(reinterpret_cast<const char*>(&key), sizeof(key)), std::span(envs.data(), envs.size()), filename, cache_version);
}

void LoadPipelines(std::stop_token stop_loading, const std::filesystem::path& filename, u32 expected_cache_version,
    Common::UniqueFunction<void, std::istream&, FileEnvironment> load_compute,
    Common::UniqueFunction<void, std::istream&, std::vector<FileEnvironment>> load_graphics);

void LoadMeshPipelines(std::stop_token stop_loading, const std::filesystem::path& filename, u32 expected_cache_version,
    Common::UniqueFunction<void, std::istream&, std::vector<FileEnvironment>> load_graphics);

void MigrateSwitch2PipelinesFile(const std::filesystem::path& filename, u32 expected_cache_version,
                                 u32 expected_abi, bool include_mesh_metadata,
                                 size_t compute_key_size, size_t graphics_key_size);

[[nodiscard]] inline NativeEnvExtra CaptureNativeEnvExtra(const Shader::Environment& env,
                                                       bool is_file_env = false) {
    if (is_file_env) {
        return static_cast<const FileEnvironment&>(env).CaptureNativeEnvExtra();
    }
    return static_cast<const GenericEnvironment&>(env).CaptureNativeEnvExtra();
}

} // namespace VideoCommon
