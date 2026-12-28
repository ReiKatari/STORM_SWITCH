// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <thread>
#include <filesystem>
#include <cstring>
#include <fstream>
#include <istream>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <streambuf>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "common/assert.h"
#include "common/cityhash.h"
#include "common/common_types.h"
#include "common/div_ceil.h"
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "common/settings.h"
#include <ranges>
#include "shader_recompiler/environment.h"
#include "shader_recompiler/exception.h"
#include "shader_recompiler/frontend/ampere/ampere_sm87_ext.h"
#include "shader_recompiler/frontend/ampere/lower_to_maxwell.h"
#include "shader_recompiler/frontend/ampere/program_override.h"
#include "shader_recompiler/frontend/ampere/program_capture.h"
#include "shader_recompiler/frontend/ampere/program_address_map.h"
#include "shader_recompiler/frontend/ampere/trap_guards.h"
#include "video_core/fire_emblem_upscale.h"
#include "video_core/engines/kepler_compute.h"
#include "video_core/memory_manager.h"
#include "video_core/mkw_wave_workaround.h"
#include "video_core/shader_environment.h"
#include "video_core/texture_cache/format_lookup_table.h"
#include "video_core/textures/texture.h"

namespace VideoCommon {

constexpr std::array<char, 8> MAGIC_NUMBER{'y', 'u', 'z', 'u', 'c', 'a', 'c', 'h'};
constexpr std::array<char, 8> MESH_MAGIC_NUMBER{'s', 't', 'r', 'm', 'm', 's', 'h', '1'};

constexpr size_t INST_SIZE = sizeof(u64);

using Maxwell = Tegra::Engines::Maxwell3D::Regs;

static u64 MakeCbufKey(u32 index, u32 offset) {
    return (static_cast<u64>(index) << 32) | offset;
}

static u64 MakeIndirectCbufKey(u32 index, u32 offset, u32 indirect) {
    return (u64{1} << 63) | (static_cast<u64>(indirect & 0x3fffff) << 40) |
           MakeCbufKey(index, offset);
}

static Shader::TextureType ConvertTextureType(const Tegra::Texture::TICEntry& entry) {
    // Lichii PR #2220: zero-format + zero-address TIC entries represent null textures, not 1D.
    if (static_cast<u32>(entry.format.Value()) == 0U && entry.Address() == 0ULL) {
        return Shader::TextureType::Color2D;
    }
    switch (entry.texture_type) {
    case Tegra::Texture::TextureType::Texture1D:
        return Shader::TextureType::Color1D;
    case Tegra::Texture::TextureType::Texture2D:
    case Tegra::Texture::TextureType::Texture2DNoMipmap:
        return entry.normalized_coords ? Shader::TextureType::Color2D
                                       : Shader::TextureType::Color2DRect;
    case Tegra::Texture::TextureType::Texture3D:
        return Shader::TextureType::Color3D;
    case Tegra::Texture::TextureType::TextureCubemap:
        return Shader::TextureType::ColorCube;
    case Tegra::Texture::TextureType::Texture1DArray:
        return Shader::TextureType::ColorArray1D;
    case Tegra::Texture::TextureType::Texture2DArray:
        return Shader::TextureType::ColorArray2D;
    case Tegra::Texture::TextureType::Texture1DBuffer:
        return Shader::TextureType::Buffer;
    case Tegra::Texture::TextureType::TextureCubeArray:
        return Shader::TextureType::ColorArrayCube;
    default: {
        static std::atomic<u32> invalid_tex_type_errs{0};
        if (invalid_tex_type_errs.fetch_add(1, std::memory_order_relaxed) < 16) {
            LOG_ERROR(Shader, "Invalid texture_type={}. Falling back to texture_type={}",
                      static_cast<int>(entry.texture_type.Value()), Shader::TextureType::Color2D);
        }
        return Shader::TextureType::Color2D;
    }
    }
}

static Shader::TexturePixelFormat ConvertTexturePixelFormat(const Tegra::Texture::TICEntry& entry) {
    return static_cast<Shader::TexturePixelFormat>(
        PixelFormatFromTextureInfo(entry.format, entry.r_type, entry.g_type, entry.b_type,
                                   entry.a_type, entry.srgb_conversion));
}

static std::string_view StageToPrefix(Shader::Stage stage) {
    switch (stage) {
    case Shader::Stage::VertexB:
        return "vs";
    case Shader::Stage::TessellationControl:
        return "tc";
    case Shader::Stage::TessellationEval:
        return "te";
    case Shader::Stage::Geometry:
        return "gs";
    case Shader::Stage::Fragment:
        return "fs";
    case Shader::Stage::Compute:
        return "cs";
    case Shader::Stage::VertexA:
        return "va";
    default:
        return "uk";
    }
}

static void DumpImpl(u64 /*pipeline_hash*/, u64 shader_hash, std::span<const u64> code,
                     [[maybe_unused]] u32 read_highest, [[maybe_unused]] u32 read_lowest,
                     u32 initial_offset, Shader::Stage stage) {
    const auto dump_dir{Common::FS::GetEdenPath(Common::FS::EdenPath::DumpDir)};
    if (!Common::FS::CreateDir(dump_dir)) {
        LOG_ERROR(Common_Filesystem, "Failed to create dump directory");
        return;
    }
    const auto prefix = StageToPrefix(stage);
    const auto name{dump_dir /
                    fmt::format("{:016x}_{:016x}_{}.ash",
                                Settings::GetCurrentProgramID(), shader_hash, prefix)};
    std::fstream shader_file(name, std::ios::out | std::ios::binary);
    ASSERT(initial_offset % sizeof(u64) == 0);
    const size_t jump_index = initial_offset / sizeof(u64);
    const size_t code_size = code.size_bytes() - initial_offset;
    shader_file.write(reinterpret_cast<const char*>(&code[jump_index]), code_size);

    // + 1 instruction, due to the fact that we skip the final self branch instruction in the code,
    // but we need to consider it for padding, otherwise nvdisasm rages.
    const size_t padding_needed = (32 - ((code_size + INST_SIZE) % 32)) % 32;
    for (size_t i = 0; i < INST_SIZE + padding_needed; i++) {
        shader_file.put(0);
    }
}

GenericEnvironment::GenericEnvironment(Tegra::MemoryManager& gpu_memory_, GPUVAddr program_base_,
                                       u32 start_address_)
    : gpu_memory{&gpu_memory_}, program_base{program_base_} {
    start_address = start_address_;
}

GenericEnvironment::~GenericEnvironment() = default;

u32 GenericEnvironment::TextureBoundBuffer() const {
    return texture_bound;
}

bool GenericEnvironment::IsCbufStorageBufferPointer(u32 index, u32 offset) {
    const u64 key = MakeCbufKey(index, offset);
    if (const auto it = storage_pointer_types.find(key); it != storage_pointer_types.end()) {
        return it->second != 0;
    }
    bool mapped = false;
    if (const auto lo = ReadTrapGuardConstant(index, offset),
        hi = ReadTrapGuardConstant(index, offset + 4);
        lo && hi) {
        const u64 address = u64{*lo} | (u64{*hi} << 32);
        mapped = address != 0 && gpu_memory->IsWithinGPUAddressRange(address) &&
                 gpu_memory->IsFullyMappedRange(address, 1);
    }
    storage_pointer_types.emplace(key, static_cast<u8>(mapped));
    return mapped;
}

bool GenericEnvironment::IsCbufIndirectStorageBufferPointer(u32 index, u32 offset, u32 indirect) {
    const u64 key = MakeIndirectCbufKey(index, offset, indirect);
    if (const auto it = storage_pointer_types.find(key); it != storage_pointer_types.end()) {
        return it->second != 0;
    }
    bool mapped = false;
    if (IsCbufStorageBufferPointer(index, offset)) {
        const auto lo = ReadTrapGuardConstant(index, offset);
        const auto hi = ReadTrapGuardConstant(index, offset + 4);
        if (lo && hi) {
            const u64 holder = u64{*lo} | (u64{*hi} << 32);
            if (gpu_memory->IsFullyMappedRange(holder + indirect, sizeof(u64))) {
                const u64 address = gpu_memory->Read<u64>(holder + indirect);
                mapped = address != 0 && gpu_memory->IsWithinGPUAddressRange(address) &&
                         gpu_memory->IsFullyMappedRange(address, 1);
            }
        }
    }
    storage_pointer_types.emplace(key, static_cast<u8>(mapped));
    return mapped;
}

u32 GenericEnvironment::LocalMemorySize() const {
    return local_memory_size;
}

u32 GenericEnvironment::SharedMemorySize() const {
    return shared_memory_size;
}

std::array<u32, 3> GenericEnvironment::WorkgroupSize() const {
    return workgroup_size;
}

Shader::EnvSnapshot GenericEnvironment::CaptureEnvSnapshot() const {
    if (HasHLEMacroState() || has_unbound_instructions || !cbuf_replacements.empty() ||
        (!IsNativeProgram() && !storage_pointer_types.empty())) {
        return {};
    }
    Shader::EnvSnapshot snap;
    snap.texture_types.reserve(texture_types.size());
    for (const auto& [k, v] : texture_types) {
        snap.texture_types.emplace_back(k, v);
    }
    snap.texture_pixel_formats.reserve(texture_pixel_formats.size());
    for (const auto& [k, v] : texture_pixel_formats) {
        snap.texture_pixel_formats.emplace_back(k, v);
    }
    snap.cbuf_values.reserve(cbuf_values.size());
    for (const auto& [k, v] : cbuf_values) {
        if ((k & (u64{1} << 63)) != 0) {
            return {};
        }
        snap.cbuf_values.emplace_back(k, v);
    }
    snap.workgroup_size = workgroup_size;
    snap.local_memory_size = local_memory_size;
    snap.shared_memory_size = shared_memory_size;
    snap.texture_bound = texture_bound;
    snap.viewport_transform_state = viewport_transform_state;
    snap.cacheable = true;
    return snap;
}
NativeEnvExtra GenericEnvironment::CaptureNativeEnvExtra() const {
    if (!IsNativeProgram()) return {};
    return {.storage_pointer_types = {storage_pointer_types.begin(), storage_pointer_types.end()},
            .mesh_registers = mesh_registers, .mesh_primitive_header = mesh_primitive_header, .has_native_meta = true};
}

u64 GenericEnvironment::ReadInstruction(u32 address) {
    read_lowest = (std::min)(read_lowest, address);
    read_highest = (std::max)(read_highest, address);

    if (address >= cached_lowest && address < cached_highest) {
        return code[(address - cached_lowest) / INST_SIZE];
    }
    if (native_source_size) {
        throw Shader::RuntimeError("Lowered native instruction address out of range: {:#x}", address);
    }
    has_unbound_instructions = true;
    return gpu_memory->Read<u64>(program_base + address);
}

u32 GenericEnvironment::TranslateProgramAddress(u32 address) const {
    if (const auto translated = Shader::Ampere::NativeProgramAddress(code, address)) return *translated;
    if (native_source_size || Shader::Ampere::HasNativeAddressMap(code))
        throw Shader::RuntimeError("Invalid native indirect branch address {:#x}", address);
    return address;
}

std::optional<u64> GenericEnvironment::Analyze() {
    if (native_source_size) {
        // Include the converted header and a version tag to isolate this experimental ABI.
        return Common::CityHash64(reinterpret_cast<const char*>(code.data()),
                                  code.size() * sizeof(u64)) ^ 0x4f554e4345000002ULL;
    }
    const std::optional<u64> size{TryFindSize()};
    if (!size) {
        return std::nullopt;
    }
    cached_lowest = start_address;
    cached_highest = start_address + static_cast<u32>(*size);
    return Common::CityHash64(reinterpret_cast<const char*>(code.data()), *size);
}

void GenericEnvironment::SetCachedSize(size_t size_bytes) {
    if (native_source_size) {
        if (size_bytes != CachedSizeBytes()) {
            throw Shader::RuntimeError("Native shader changed while constructing pipeline");
        }
        return;
    }
    cached_lowest = start_address;
    cached_highest = start_address + static_cast<u32>(size_bytes);
    code.resize(CachedSizeWords());
    gpu_memory->ReadBlock(program_base + cached_lowest, code.data(), code.size() * sizeof(u64));
}

size_t GenericEnvironment::CachedSizeWords() const noexcept {
    return CachedSizeBytes() / INST_SIZE;
}

size_t GenericEnvironment::CachedSizeBytes() const noexcept {
    return static_cast<size_t>(cached_highest) - cached_lowest + INST_SIZE;
}

size_t GenericEnvironment::ReadSizeBytes() const noexcept {
    return read_highest - read_lowest + INST_SIZE;
}

bool GenericEnvironment::CanBeSerialized() const noexcept {
    return !has_unbound_instructions;
}

u64 GenericEnvironment::CalculateHash() const {
    const size_t size{ReadSizeBytes()};
    const auto data{std::make_unique<char[]>(size)};
    gpu_memory->ReadBlock(program_base + read_lowest, data.get(), size);
    return Common::CityHash64(data.get(), size);
}

void GenericEnvironment::Dump(u64 pipeline_hash, u64 shader_hash) {
    DumpImpl(pipeline_hash, shader_hash, code, read_highest, read_lowest, initial_offset, stage);
}

void GenericEnvironment::Serialize(std::ostream& file) const {
    const u64 code_size{static_cast<u64>(CachedSizeBytes())};
    const u64 num_texture_types{static_cast<u64>(texture_types.size())};
    const u64 num_texture_pixel_formats{static_cast<u64>(texture_pixel_formats.size())};
    const u64 num_cbuf_values{static_cast<u64>(cbuf_values.size())};
    const u64 num_cbuf_replacement_values{static_cast<u64>(cbuf_replacements.size())};

    file.write(reinterpret_cast<const char*>(&code_size), sizeof(code_size))
        .write(reinterpret_cast<const char*>(&num_texture_types), sizeof(num_texture_types))
        .write(reinterpret_cast<const char*>(&num_texture_pixel_formats), sizeof(num_texture_pixel_formats))
        .write(reinterpret_cast<const char*>(&num_cbuf_values), sizeof(num_cbuf_values))
        .write(reinterpret_cast<const char*>(&num_cbuf_replacement_values), sizeof(num_cbuf_replacement_values))
        .write(reinterpret_cast<const char*>(&local_memory_size), sizeof(local_memory_size))
        .write(reinterpret_cast<const char*>(&texture_bound), sizeof(texture_bound))
        .write(reinterpret_cast<const char*>(&start_address), sizeof(start_address))
        .write(reinterpret_cast<const char*>(&cached_lowest), sizeof(cached_lowest))
        .write(reinterpret_cast<const char*>(&cached_highest), sizeof(cached_highest))
        .write(reinterpret_cast<const char*>(&viewport_transform_state), sizeof(viewport_transform_state))
        .write(reinterpret_cast<const char*>(&stage), sizeof(stage))
        .write(reinterpret_cast<const char*>(code.data()), code_size);
    for (const auto& [key, type] : texture_types) {
        file.write(reinterpret_cast<const char*>(&key), sizeof(key))
            .write(reinterpret_cast<const char*>(&type), sizeof(type));
    }
    for (const auto& [key, format] : texture_pixel_formats) {
        file.write(reinterpret_cast<const char*>(&key), sizeof(key))
            .write(reinterpret_cast<const char*>(&format), sizeof(format));
    }
    for (const auto& [key, type] : cbuf_values) {
        file.write(reinterpret_cast<const char*>(&key), sizeof(key))
            .write(reinterpret_cast<const char*>(&type), sizeof(type));
    }
    for (const auto& [key, type] : cbuf_replacements) {
        file.write(reinterpret_cast<const char*>(&key), sizeof(key))
            .write(reinterpret_cast<const char*>(&type), sizeof(type));
    }
    if (stage == Shader::Stage::Compute) {
        file.write(reinterpret_cast<const char*>(&workgroup_size), sizeof(workgroup_size))
            .write(reinterpret_cast<const char*>(&shared_memory_size), sizeof(shared_memory_size));
    } else {
        file.write(reinterpret_cast<const char*>(&sph), sizeof(sph));
        if (stage == Shader::Stage::Geometry) {
            file.write(reinterpret_cast<const char*>(&gp_passthrough_mask),
                       sizeof(gp_passthrough_mask));
        }
    }
    const bool has_versioned_native_source =
        native_source_size != 0 && !native_source_instructions.empty();
    const u8 is_native{static_cast<u8>(
        has_versioned_native_source ? 2 : (native_source_size != 0 ? 1 : 0))};
    const u64 num_storage_pointers{static_cast<u64>(storage_pointer_types.size())};
    file.write(reinterpret_cast<const char*>(&is_native), sizeof(is_native))
        .write(reinterpret_cast<const char*>(&num_storage_pointers), sizeof(num_storage_pointers));
    for (const auto& [key, val] : storage_pointer_types) {
        file.write(reinterpret_cast<const char*>(&key), sizeof(key))
            .write(reinterpret_cast<const char*>(&val), sizeof(val));
    }
    if (has_versioned_native_source) {
        constexpr u32 NATIVE_RECORD_FORMAT_VER = 1;
        const u32 abi_ver = NX2_SHADER_ABI_VERSION;
        const u32 num_insts = static_cast<u32>(native_source_instructions.size());
        const u32 num_traps = static_cast<u32>(native_verified_traps.size());
        const u32 payload_bytes = static_cast<u32>(
            sizeof(abi_ver) + sizeof(native_code_address) + sizeof(native_lowering_flags) +
            sizeof(num_insts) + static_cast<size_t>(num_insts) * sizeof(std::array<u32, 4>) +
            sizeof(num_traps) + static_cast<size_t>(num_traps) * sizeof(u32));
        file.write(reinterpret_cast<const char*>(&NATIVE_RECORD_FORMAT_VER),
                   sizeof(NATIVE_RECORD_FORMAT_VER))
            .write(reinterpret_cast<const char*>(&payload_bytes), sizeof(payload_bytes))
            .write(reinterpret_cast<const char*>(&abi_ver), sizeof(abi_ver))
            .write(reinterpret_cast<const char*>(&native_code_address),
                   sizeof(native_code_address))
            .write(reinterpret_cast<const char*>(&native_lowering_flags),
                   sizeof(native_lowering_flags))
            .write(reinterpret_cast<const char*>(&num_insts), sizeof(num_insts));
        if (num_insts > 0) {
            file.write(reinterpret_cast<const char*>(native_source_instructions.data()),
                       static_cast<std::streamsize>(num_insts * sizeof(std::array<u32, 4>)));
        }
        file.write(reinterpret_cast<const char*>(&num_traps), sizeof(num_traps));
        if (num_traps > 0) {
            file.write(reinterpret_cast<const char*>(native_verified_traps.data()),
                       static_cast<std::streamsize>(num_traps * sizeof(u32)));
        }
    }
}

void GenericEnvironment::SerializeMeshMetadata(std::ostream& file) const {
    file.write(reinterpret_cast<const char*>(mesh_registers.data()),
               mesh_registers.size() * sizeof(u32))
        .write(reinterpret_cast<const char*>(&mesh_primitive_header),
               sizeof(mesh_primitive_header));
}

std::optional<u64> GenericEnvironment::TryFindSize() {
    static constexpr size_t BLOCK_SIZE = 0x1000;
    static constexpr size_t MAXIMUM_SIZE = 0x100000;

    static constexpr u64 SELF_BRANCH_A = 0xE2400FFFFF87000FULL;
    static constexpr u64 SELF_BRANCH_B = 0xE2400FFFFF07000FULL;

    static constexpr u64 EXIT_VALUE = 0xE30000000007000FULL;

    code.resize(MAXIMUM_SIZE / INST_SIZE);

    GPUVAddr guest_addr{program_base + start_address};
    size_t offset{0};
    size_t size{BLOCK_SIZE};
    while (size <= MAXIMUM_SIZE) {
        u64* const data = code.data() + offset / INST_SIZE;
        gpu_memory->ReadBlock(guest_addr, data, BLOCK_SIZE);
        for (size_t index = 0; index < BLOCK_SIZE; index += INST_SIZE) {
            const u64 inst = data[index / INST_SIZE];
            if (inst == SELF_BRANCH_A || inst == SELF_BRANCH_B) {
                return offset + index;
            }
            if (!is_proprietary_driver && inst == EXIT_VALUE) {
                return offset + index + INST_SIZE;
            }
        }
        guest_addr += BLOCK_SIZE;
        size += BLOCK_SIZE;
        offset += BLOCK_SIZE;
    }
    return std::nullopt;
}

Tegra::Texture::TICEntry GenericEnvironment::ReadTextureInfo(GPUVAddr tic_addr, u32 tic_limit,
                                                             bool via_header_index, u32 raw) {
    const bool switch2 = gpu_memory->UsesNativeTiling();
    const u32 index{Tegra::Texture::DecodeTextureHeaderIndex(raw, via_header_index, tic_limit, switch2)};
    if (index > tic_limit) return {};
    const GPUVAddr descriptor_addr{tic_addr + index * sizeof(Tegra::Texture::TICEntry)};
    if (!gpu_memory->IsFullyMappedRange(descriptor_addr, sizeof(Tegra::Texture::TICEntry))) return {};
    Tegra::Texture::TICEntry entry{};
    gpu_memory->ReadBlock(descriptor_addr, &entry, sizeof(entry));
    if (switch2 && entry.Address() == 0 && index >= Tegra::Texture::TIC_BYTE_STRIDE &&
        (index % Tegra::Texture::TIC_BYTE_STRIDE) == 0) {
        const u32 alt_index = index / Tegra::Texture::TIC_BYTE_STRIDE;
        const GPUVAddr alt_addr{tic_addr + alt_index * sizeof(Tegra::Texture::TICEntry)};
        if (alt_index <= tic_limit && gpu_memory->IsFullyMappedRange(alt_addr, sizeof(entry))) {
            Tegra::Texture::TICEntry alt_entry{};
            gpu_memory->ReadBlock(alt_addr, &alt_entry, sizeof(alt_entry));
            if (alt_entry.Address() != 0 && gpu_memory->IsWithinGPUAddressRange(alt_entry.Address()))
                return alt_entry;
        }
    }
    return entry;
}

void GenericEnvironment::InitializeNativeCode(
    u32 source_header_size, const std::function<bool(u64)>& on_native_key,
    bool geometry_stage, u8 tessellation_stage, bool is_compute, bool allow_emulated_tensor) {
    using Shader::Ampere::Instruction;
    const u32 native_header_size = source_header_size;
    constexpr u32 maximum_instructions = Shader::Ampere::ProgramCaptureState::MaximumInstructions;
    std::vector<Instruction> native;
    Shader::Ampere::ProgramCaptureState capture;
    constexpr GPUVAddr PageSize = 0x1000;
    std::array<u8, PageSize> page_buffer{};
    GPUVAddr cached_page_addr = ~GPUVAddr{0};
    bool cached_page_valid = false;
    for (u32 index = 0; index < maximum_instructions; ++index) {
        const GPUVAddr address = program_base + native_header_size + index * sizeof(Instruction);
        const GPUVAddr page_addr = address & ~(PageSize - 1);
        const size_t page_offset = static_cast<size_t>(address & (PageSize - 1));
        auto& instruction = native.emplace_back();
        if (page_offset + sizeof(Instruction) <= PageSize) {
            if (page_addr != cached_page_addr) {
                cached_page_addr = page_addr;
                cached_page_valid = gpu_memory->IsFullyMappedRange(page_addr, PageSize);
                if (cached_page_valid) {
                    gpu_memory->ReadBlock(page_addr, page_buffer.data(), PageSize);
                }
            }
            if (cached_page_valid) {
                std::memcpy(&instruction, page_buffer.data() + page_offset, sizeof(Instruction));
            } else {
                if (!gpu_memory->IsFullyMappedRange(address, sizeof(Instruction))) {
                    throw Shader::RuntimeError("Unmapped native shader instruction at {:#x}", address);
                }
                gpu_memory->ReadBlock(address, &instruction, sizeof(instruction));
            }
        } else {
            if (!gpu_memory->IsFullyMappedRange(address, sizeof(Instruction))) {
                throw Shader::RuntimeError("Unmapped native shader instruction at {:#x}", address);
            }
            gpu_memory->ReadBlock(address, &instruction, sizeof(instruction));
        }
        const auto status = capture.Observe(instruction, index);
        if (status == Shader::Ampere::ProgramCaptureState::Result::InvalidTarget)
            throw Shader::RuntimeError("Native shader branch outside capture bounds at {:#x} +{:#x} [{:08x} {:08x} {:08x} {:08x}] (branch {:#x}, call {:#x}{})",
                                       program_base + native_header_size, index * 16, instruction.words[0], instruction.words[1],
                                       instruction.words[2], instruction.words[3], capture.LastForwardTarget() * 16,
                                       capture.LastCallTarget() * 16, capture.ComputedBranch() ? ", computed" : "");
        if (status == Shader::Ampere::ProgramCaptureState::Result::Complete) break;
    }
    native_program_key = Shader::Ampere::NativeProgramKey(native);
    if (on_native_key && on_native_key(native_program_key)) {
        native_source_size = native_header_size + native.size() * sizeof(Instruction);
        return;
    }
    const std::vector<u32> verified_traps = Shader::Ampere::NativeTrapOffsets(native);
    const size_t trap_count =
        verified_traps.empty() ? 0 : verified_traps.back() / sizeof(Instruction) + 1;
    if (trap_count &&
        (!is_compute ||
         !Shader::Ampere::VerifyTrapGuards(std::span{native}.first(trap_count),
                                           [this](u32 bank, u32 offset) {
                                               return ReadTrapGuardConstant(bank, offset);
                                           }))) {
        throw Shader::Ampere::TrapGuardError{};
    }
    const bool reject_tensor =
        GetActiveShaderCompatFlags().reject_native_tensor_ops && !allow_emulated_tensor;
    auto lowered = Shader::Ampere::LowerToMaxwell(
        native, Shader::Ampere::LowerToMaxwellOptions{
                    .geometry = geometry_stage,
                    .tensor = false,
                    .reject_tensor = reject_tensor,
                    .force_emulate = allow_emulated_tensor,
                    .native_code_address = program_base + native_header_size,
                    .verified_traps = verified_traps,
                    .tessellation = static_cast<Shader::Ampere::TessellationStage>(tessellation_stage),
                });
    if (!lowered) {
        static const char* const override_dir = Settings::GetDebugOverride("EDEN_NATIVE_SHADER_OVERRIDE_DIR");
        if (override_dir != nullptr) [[unlikely]] {
            const char* directory = override_dir;
            const auto key = fmt::format("{:016x}", Shader::Ampere::NativeProgramKey(native));
            const auto folder = std::filesystem::path{directory};
            std::filesystem::create_directories(folder);
            const auto source_path = folder / (key + ".source.bin");
            const auto override_path = folder / (key + ".override.bin");
            {
                std::ofstream dump(source_path, std::ios::binary);
                dump.write(reinterpret_cast<const char*>(native.data()), native.size() * sizeof(Shader::Ampere::Instruction));
            }
            {
                // Retain mapped bytes beyond the first EXIT for investigating
                // native CALL targets in compiler library subroutines.
                std::ofstream mapped(folder / (key + ".mapped.bin"), std::ios::binary);
                std::array<u8, 0x1000> block{};
                for (u32 offset = 0; offset < 0x10000; offset += 0x1000) {
                    if (!gpu_memory->IsFullyMappedRange(program_base + offset, block.size())) break;
                    gpu_memory->ReadBlock(program_base + offset, block.data(), block.size());
                    mapped.write(reinterpret_cast<const char*>(block.data()), block.size());
                }
            }
            LOG_WARNING(Shader, "Native shader paused: key={}, offset={:#x}, reason={}, source={}",
                        key, lowered.error_offset, lowered.error, source_path.string());
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes{30};
            while (!gpu_memory->IsShuttingDown() && std::chrono::steady_clock::now() < deadline) {
                if (std::filesystem::exists(override_path)) {
                    std::ifstream file(override_path, std::ios::binary | std::ios::ate);
                    const auto length = file.tellg();
                    if (length <= 0 || length > 16 * 1024 * 1024) {
                        throw Shader::RuntimeError("Invalid native shader override size");
                    }
                    std::vector<u8> bytes(static_cast<size_t>(length));
                    file.seekg(0);
                    file.read(reinterpret_cast<char*>(bytes.data()), bytes.size());
                    if (!file) throw Shader::RuntimeError("Native shader override read failed");
                    const u32 source_bytes = Shader::Ampere::ProgramOverrideSourceSize(bytes);
                    if (source_bytes > native.size() * sizeof(Shader::Ampere::Instruction)) {
                        if (!gpu_memory->IsFullyMappedRange(program_base + native_header_size, source_bytes))
                            throw Shader::RuntimeError("Unmapped extended native shader source");
                        native.resize(source_bytes / sizeof(Shader::Ampere::Instruction));
                        gpu_memory->ReadBlock(program_base + native_header_size, native.data(), source_bytes);
                    }
                    lowered = Shader::Ampere::DecodeProgramOverride(bytes, native);
                    if (!lowered) throw Shader::RuntimeError("Native shader override rejected: {}", lowered.error);
                    LOG_WARNING(Shader, "Native shader resumed: key={}, instructions={}", key, lowered.instructions.size());
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds{100});
            }
        }
    }
    if (!lowered) {
        static std::mutex warn_mutex;
        static std::unordered_set<u64> warned_programs;
        bool should_log = false;
        {
            std::scoped_lock lock{warn_mutex};
            should_log = warned_programs.insert(program_base).second;
        }
        if (should_log) {
            const size_t fail_idx = lowered.error_offset / sizeof(Shader::Ampere::Instruction);
            if (fail_idx < native.size()) {
                const auto& w = native[fail_idx].words;
                LOG_WARNING(Shader, "Native shader lowering failed at {:#x}+{:#x} ({:08x} {:08x} {:08x} {:08x}): {}",
                            program_base, lowered.error_offset, w[0], w[1], w[2], w[3], lowered.error);
                Common::Log::WriteGameDiag("SHADER.FAIL", fmt::format("stage={} addr={:#x} err_off={:#x} words=[{:08x} {:08x} {:08x} {:08x}] reason={}",
                    static_cast<u32>(stage), program_base, lowered.error_offset, w[0], w[1], w[2], w[3], lowered.error));
            } else {
                LOG_WARNING(Shader, "Native shader lowering failed at {:#x}+{:#x}: {}", program_base, lowered.error_offset, lowered.error);
                Common::Log::WriteGameDiag("SHADER.FAIL", fmt::format("stage={} addr={:#x} err_off={:#x} reason={}",
                    static_cast<u32>(stage), program_base, lowered.error_offset, lowered.error));
            }
        }
        throw Shader::RuntimeError("Native shader at {:#x}, instruction {:#x}: {}",
                                   program_base, lowered.error_offset, lowered.error);
    }
    VideoCommon::ApplyMkwZeroDepthFallback(native, lowered);
    if (lowered.required_texture_buffer != ~0U) {
        // Native TEX carries its cbuf index explicitly; TEXS obtains it from the environment.
        texture_bound = lowered.required_texture_buffer;
    }
    static_assert(sizeof(Shader::Ampere::Instruction) == sizeof(std::array<u32, 4>));
    native_source_instructions.resize(native.size());
    if (!native.empty()) {
        std::memcpy(native_source_instructions.data(), native.data(),
                    native.size() * sizeof(Shader::Ampere::Instruction));
    }
    native_verified_traps = verified_traps;
    native_code_address = program_base + native_header_size;
    native_lowering_flags = static_cast<u8>(
        (geometry_stage ? 1U : 0U) |
        (reject_tensor ? 2U : 0U) |
        ((static_cast<u32>(tessellation_stage) & 0x0FU) << 2) |
        (allow_emulated_tensor ? 64U : 0U));
    native_source_size = native_header_size + lowered.source_size;
    code.resize(sizeof(sph) / sizeof(u64));
    std::memcpy(code.data(), &sph, sizeof(sph));
    for (const u64 instruction : lowered.instructions) {
        if ((code.size() * sizeof(u64)) % 32 == 0) {
            code.push_back(0); // Maxwell scheduling word, absent from native instructions.
        }
        code.push_back(instruction);
    }
    // Keep the original padding ABI, then retain the native address map as
    // unreachable data. Existing disk-cache serialization carries it with code.
    code.push_back(0);
    Shader::Ampere::AppendNativeAddressMap(code, lowered.source_instruction_offsets);
    cached_lowest = 0;
    cached_highest = static_cast<u32>((code.size() - 1) * sizeof(u64));
    LOG_DEBUG(Shader, "Lowered native shader at {:#x}: {} source bytes, {} instructions",
              program_base, native_source_size, lowered.instructions.size());
}

GraphicsEnvironment::GraphicsEnvironment(Tegra::Engines::Maxwell3D& maxwell3d_,
                                         Tegra::MemoryManager& gpu_memory_,
                                         Maxwell::ShaderType program, GPUVAddr program_base_,
                                         u32 start_address_)
    : GenericEnvironment{gpu_memory_, program_base_, start_address_}, maxwell3d{&maxwell3d_} {
    const bool native_init{maxwell3d->GetNativeMacroEngine().native_turing};
    Shader::Ampere::AmpereProgramHeader amp_sph{};
    if (native_init) {
        gpu_memory->ReadBlock(program_base + start_address, &amp_sph, sizeof(amp_sph));
        std::memcpy(&sph, amp_sph.words.data(), sizeof(sph));
    } else {
        gpu_memory->ReadBlock(program_base + start_address, &sph, sizeof(sph));
    }
    initial_offset = sizeof(sph);
    texture_bound = maxwell3d->regs.bindless_texture_const_buffer_slot;
    switch (program) {
    case Maxwell::ShaderType::VertexA:
        stage = Shader::Stage::VertexA;
        stage_index = 0;
        break;
    case Maxwell::ShaderType::VertexB:
        stage = Shader::Stage::VertexB;
        stage_index = 0;
        break;
    case Maxwell::ShaderType::TessellationInit:
        stage = Shader::Stage::TessellationControl;
        stage_index = 1;
        break;
    case Maxwell::ShaderType::Tessellation:
        stage = Shader::Stage::TessellationEval;
        stage_index = 2;
        break;
    case Maxwell::ShaderType::Geometry:
        stage = Shader::Stage::Geometry;
        stage_index = 3;
        break;
    case Maxwell::ShaderType::Pixel:
        stage = Shader::Stage::Fragment;
        stage_index = 4;
        break;
    default:
        ASSERT_MSG(false, "Invalid program={}", program);
        break;
    }
    const auto& regs{maxwell3d->regs};
    const bool native{maxwell3d->GetNativeMacroEngine().native_turing};
    // Task and mesh programs: the task in the vertex slot, its mesh program in the tessellation
    // slot (without a task, the mesh program is in the vertex slot).
    const bool mesh_slot{native && regs.IsMeshEnabled() &&
                         (program == Maxwell::ShaderType::VertexB ||
                          program == Maxwell::ShaderType::Tessellation)};
    if (native) {
        const bool enable_native_gs =
            !GetActiveShaderCompatFlags().disable_native_geometry_stage;
        const bool allowed_native_stage =
            program == Maxwell::ShaderType::VertexA ||
            program == Maxwell::ShaderType::VertexB ||
            program == Maxwell::ShaderType::TessellationInit ||
            program == Maxwell::ShaderType::Tessellation ||
            (enable_native_gs && program == Maxwell::ShaderType::Geometry) ||
            program == Maxwell::ShaderType::Pixel || mesh_slot;
        if (!allowed_native_stage) {
            throw Shader::RuntimeError("Unsupported native graphics shader stage {}", static_cast<u32>(program));
        }
        static const bool native_draw_diag = Settings::GetDebugOverride("EDEN_NATIVE_DRAW_DIAGNOSTICS") != nullptr;
        if (native_draw_diag) [[unlikely]] {
            const u32 native_stage = program == Maxwell::ShaderType::Pixel            ? 4
                                   : program == Maxwell::ShaderType::Geometry         ? 3
                                   : program == Maxwell::ShaderType::Tessellation     ? 2
                                   : program == Maxwell::ShaderType::TessellationInit ? 1
                                                                                      : 0;
            const auto& table = maxwell3d->state.shader_stages[native_stage].const_buffers[1];
            if (table.enabled && table.size && table.size <= Tegra::Engines::Maxwell3D::Regs::MaxConstBufferSize) {
                std::vector<u8> bytes(table.size);
                gpu_memory->ReadBlock(table.address, bytes.data(), bytes.size());
                std::ofstream dump(fmt::format("native-graphics-cbuf-{}-1.bin", static_cast<u32>(program)), std::ios::binary);
                dump.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            }
        }
        const bool geometry_stage = !mesh_slot && program == Maxwell::ShaderType::Geometry;
        const u8 tess_stage =
            mesh_slot ? 0
            : program == Maxwell::ShaderType::TessellationInit
                ? static_cast<u8>(Shader::Ampere::TessellationStage::Control)
            : program == Maxwell::ShaderType::Tessellation
                ? static_cast<u8>(Shader::Ampere::TessellationStage::Evaluation)
                : 0;
        InitializeNativeCode(128, {}, geometry_stage, tess_stage);
    }
    gp_passthrough_mask = maxwell3d->regs.post_vtg_shader_attrib_skip_mask;
    if (mesh_slot) {
        const bool has_task{regs.IsShaderConfigEnabled(Maxwell::ShaderType::Tessellation)};
        stage = program == Maxwell::ShaderType::VertexB && has_task ? Shader::Stage::Task
                                                                    : Shader::Stage::Mesh;
        mesh_registers = {regs.reg_array[Maxwell::MeshShaderA], regs.reg_array[Maxwell::MeshShaderB],
                          regs.reg_array[Maxwell::MeshInitShader]};
        if (stage == Shader::Stage::Mesh && regs.IsShaderConfigEnabled(Maxwell::ShaderType::Geometry)) {
            const auto& geometry{regs.pipelines[static_cast<size_t>(Maxwell::ShaderType::Geometry)]};
            const GPUVAddr address{(static_cast<u64>(geometry.reserved[0] & 0x1ffff) << 32) |
                                   geometry.reserved[1]};
            gpu_memory->ReadBlock(address, &mesh_primitive_header, sizeof(mesh_primitive_header));
        }
    }
    if (native) {
        Shader::Ampere::ParseAmpereProgramHeader(amp_sph, sph, local_memory_size);
    } else {
        const u64 local_size{sph.LocalMemorySize()};
        const u64 crs_size{sph.common3.shader_local_memory_crs_size};
        const u64 max_allowed_local = static_cast<u64>((std::numeric_limits<u32>::max)()) - crs_size;
        local_memory_size = static_cast<u32>(std::min<u64>(local_size, max_allowed_local)) + static_cast<u32>(crs_size);
    }
    // Do NOT overwrite texture_bound here: line 445 already initialized it from
    // bindless_texture_const_buffer_slot BEFORE InitializeNativeCode(), which sets
    // texture_bound = lowered.required_texture_buffer (e.g. cbuf 2) for Switch 2 Ampere shaders.
    is_proprietary_driver = maxwell3d->GetNativeMacroEngine().native_turing || texture_bound == 2;
    has_hle_engine_state =
        maxwell3d->engine_state == Tegra::Engines::Maxwell3D::EngineHint::OnHLEMacro;
}

u32 GraphicsEnvironment::ReadCbufValue(u32 cbuf_index, u32 cbuf_offset) {
    const auto& cbuf{maxwell3d->state.shader_stages[stage_index].const_buffers[cbuf_index]};
    // Root tables 1-7 (banks 25-31) are read from an unbound bank 17 at byte 256 and up, which only
    // the buffer cache streams: a pointer or handle there can't be resolved, so reject the program.
    if (cbuf_index == 17 && !cbuf.enabled && cbuf_offset >= 256) {
        throw Shader::RuntimeError("Root table {} offset {:#x} resolves a resource (unsupported)",
                                   cbuf_offset / 256, cbuf_offset % 256);
    }
    ASSERT(cbuf.enabled);
    u32 value{};
    if (cbuf_offset < cbuf.size) {
        value = gpu_memory->Read<u32>(cbuf.address + cbuf_offset);
    }
    cbuf_values.emplace(MakeCbufKey(cbuf_index, cbuf_offset), value);
    return value;
}

std::optional<Shader::ReplaceConstant> GraphicsEnvironment::GetReplaceConstBuffer(u32 bank,
                                                                                  u32 offset) {
    if (!has_hle_engine_state) {
        return std::nullopt;
    }
    const u64 key = (static_cast<u64>(bank) << 32) | static_cast<u64>(offset);
    auto it = maxwell3d->replace_table.find(key);
    if (it == maxwell3d->replace_table.end()) {
        return std::nullopt;
    }
    const auto converted_value = [](Tegra::Engines::Maxwell3D::HLEReplacementAttributeType name) {
        switch (name) {
        case Tegra::Engines::Maxwell3D::HLEReplacementAttributeType::BaseVertex:
            return Shader::ReplaceConstant::BaseVertex;
        case Tegra::Engines::Maxwell3D::HLEReplacementAttributeType::BaseInstance:
            return Shader::ReplaceConstant::BaseInstance;
        case Tegra::Engines::Maxwell3D::HLEReplacementAttributeType::DrawID:
            return Shader::ReplaceConstant::DrawID;
        default:
            return Shader::ReplaceConstant::BaseVertex;
        }
    }(it->second);
    cbuf_replacements.emplace(key, converted_value);
    return converted_value;
}

Shader::TextureType GraphicsEnvironment::ReadTextureType(u32 handle) {
    const auto& regs{maxwell3d->regs};
    const bool via_header_index{regs.sampler_binding == Maxwell::SamplerBinding::ViaHeaderBinding};
    auto entry =
        ReadTextureInfo(regs.tex_header.Address(), regs.tex_header.limit, via_header_index, handle);
    const Shader::TextureType result{ConvertTextureType(entry)};
    texture_types.emplace(handle, result);
    return result;
}

Shader::TexturePixelFormat GraphicsEnvironment::ReadTexturePixelFormat(u32 handle) {
    const auto& regs{maxwell3d->regs};
    const bool via_header_index{regs.sampler_binding == Maxwell::SamplerBinding::ViaHeaderBinding};
    auto entry =
        ReadTextureInfo(regs.tex_header.Address(), regs.tex_header.limit, via_header_index, handle);
    const Shader::TexturePixelFormat result(ConvertTexturePixelFormat(entry));
    texture_pixel_formats.emplace(handle, result);
    return result;
}

bool GraphicsEnvironment::IsTexturePixelFormatInteger(u32 handle) {
    return VideoCore::Surface::IsPixelFormatInteger(
        static_cast<VideoCore::Surface::PixelFormat>(ReadTexturePixelFormat(handle)));
}

u32 GraphicsEnvironment::ReadViewportTransformState() {
    const auto& regs{maxwell3d->regs};
    viewport_transform_state = regs.viewport_scale_offset_enabled;
    return viewport_transform_state;
}

std::optional<u32> GraphicsEnvironment::ReadTrapGuardConstant(u32 bank, u32 offset) const {
    if (stage_index >= maxwell3d->state.shader_stages.size()) {
        return std::nullopt;
    }
    const auto& cbufs{maxwell3d->state.shader_stages[stage_index].const_buffers};
    if (bank >= cbufs.size()) {
        return std::nullopt;
    }
    const auto& cbuf{cbufs[bank]};
    if (!cbuf.enabled || offset + sizeof(u32) > cbuf.size ||
        !gpu_memory->IsFullyMappedRange(cbuf.address + offset, sizeof(u32))) {
        return std::nullopt;
    }
    return gpu_memory->Read<u32>(cbuf.address + offset);
}

ComputeEnvironment::ComputeEnvironment(Tegra::Engines::KeplerCompute& kepler_compute_,
                                       Tegra::MemoryManager& gpu_memory_, GPUVAddr program_base_,
                                       u32 start_address_,
                                       const std::function<bool(u64)>& on_native_key,
                                       bool allow_emulated_tensor)
    : GenericEnvironment{gpu_memory_, program_base_, start_address_}, kepler_compute{
                                                                          &kepler_compute_} {
    const auto& qmd{kepler_compute->launch_description};
    stage = Shader::Stage::Compute;
    local_memory_size = qmd.local_pos_alloc + qmd.local_crs_alloc;
    texture_bound = kepler_compute->regs.tex_cb_index;
    is_proprietary_driver = texture_bound == 2;
    shared_memory_size = qmd.shared_alloc;
    workgroup_size = {qmd.block_dim_x, qmd.block_dim_y, qmd.block_dim_z};
    if (kepler_compute->IsNativeMode()) {
        initial_offset = sizeof(sph);
        is_proprietary_driver = true;
        InitializeNativeCode(0, on_native_key, false, 0, true, allow_emulated_tensor);
        start_address = sizeof(sph);
    }
}

u32 ComputeEnvironment::ReadCbufValue(u32 cbuf_index, u32 cbuf_offset) {
    const auto& qmd{kepler_compute->launch_description};
    const GPUVAddr cbuf_addr{kepler_compute->ConstBufferAddress(cbuf_index)};
    ASSERT(cbuf_addr != 0 || ((qmd.const_buffer_enable_mask.Value() >> cbuf_index) & 1) != 0);
    const auto& cbuf{qmd.const_buffer_config[cbuf_index]};
    u32 value{};
    if (cbuf_addr != 0 && cbuf_offset < cbuf.size &&
        gpu_memory->IsFullyMappedRange(cbuf_addr + cbuf_offset, sizeof(u32))) {
        value = gpu_memory->Read<u32>(cbuf_addr + cbuf_offset);
    }
    cbuf_values.emplace(MakeCbufKey(cbuf_index, cbuf_offset), value);
    return value;
}

Shader::TextureType ComputeEnvironment::ReadTextureType(u32 handle) {
    const auto& regs{kepler_compute->regs};
    const auto& qmd{kepler_compute->launch_description};
    auto entry = ReadTextureInfo(regs.tic.Address(), regs.tic.limit, qmd.linked_tsc != 0, handle);
    const Shader::TextureType result{ConvertTextureType(entry)};
    texture_types.emplace(handle, result);
    return result;
}

Shader::TexturePixelFormat ComputeEnvironment::ReadTexturePixelFormat(u32 handle) {
    const auto& regs{kepler_compute->regs};
    const auto& qmd{kepler_compute->launch_description};
    auto entry = ReadTextureInfo(regs.tic.Address(), regs.tic.limit, qmd.linked_tsc != 0, handle);
    const Shader::TexturePixelFormat result(ConvertTexturePixelFormat(entry));
    texture_pixel_formats.emplace(handle, result);
    return result;
}

bool ComputeEnvironment::IsTexturePixelFormatInteger(u32 handle) {
    return VideoCore::Surface::IsPixelFormatInteger(
        static_cast<VideoCore::Surface::PixelFormat>(ReadTexturePixelFormat(handle)));
}

u32 ComputeEnvironment::ReadViewportTransformState() {
    return viewport_transform_state;
}

std::optional<u32> ComputeEnvironment::ReadTrapGuardConstant(u32 bank, u32 offset) const {
    const auto& qmd{kepler_compute->launch_description};
    if (bank >= qmd.const_buffer_config.size()) return std::nullopt;
    const GPUVAddr cbuf_addr{kepler_compute->ConstBufferAddress(bank)};
    const auto& cbuf{qmd.const_buffer_config[bank]};
    if (cbuf_addr == 0 || offset + sizeof(u32) > cbuf.size ||
        !gpu_memory->IsFullyMappedRange(cbuf_addr + offset, sizeof(u32))) {
        return std::nullopt;
    }
    return gpu_memory->Read<u32>(cbuf_addr + offset);
}

void FileEnvironment::Deserialize(std::istream& file) {
    u64 code_size{};
    u64 num_texture_types{};
    u64 num_texture_pixel_formats{};
    u64 num_cbuf_values{};
    u64 num_cbuf_replacement_values{};
    file.read(reinterpret_cast<char*>(&code_size), sizeof(code_size))
        .read(reinterpret_cast<char*>(&num_texture_types), sizeof(num_texture_types))
        .read(reinterpret_cast<char*>(&num_texture_pixel_formats), sizeof(num_texture_pixel_formats))
        .read(reinterpret_cast<char*>(&num_cbuf_values), sizeof(num_cbuf_values))
        .read(reinterpret_cast<char*>(&num_cbuf_replacement_values), sizeof(num_cbuf_replacement_values))
        .read(reinterpret_cast<char*>(&local_memory_size), sizeof(local_memory_size))
        .read(reinterpret_cast<char*>(&texture_bound), sizeof(texture_bound))
        .read(reinterpret_cast<char*>(&start_address), sizeof(start_address))
        .read(reinterpret_cast<char*>(&read_lowest), sizeof(read_lowest))
        .read(reinterpret_cast<char*>(&read_highest), sizeof(read_highest))
        .read(reinterpret_cast<char*>(&viewport_transform_state), sizeof(viewport_transform_state))
        .read(reinterpret_cast<char*>(&stage), sizeof(stage));
    constexpr u64 MAX_CODE_BYTES = 16ULL * 1024ULL * 1024ULL;
    constexpr u64 MAX_MAP_ENTRIES = 1ULL * 1024ULL * 1024ULL;
    if (code_size > MAX_CODE_BYTES || num_texture_types > MAX_MAP_ENTRIES ||
        num_texture_pixel_formats > MAX_MAP_ENTRIES || num_cbuf_values > MAX_MAP_ENTRIES ||
        num_cbuf_replacement_values > MAX_MAP_ENTRIES ||
        static_cast<u32>(stage) > static_cast<u32>(Shader::Stage::Mesh)) {
        throw std::length_error("Corrupt shader environment header");
    }
    code.resize(Common::DivCeil(code_size, sizeof(u64)));
    file.read(reinterpret_cast<char*>(code.data()), code_size);
    for (size_t i = 0; i < num_texture_types; ++i) {
        u32 key;
        Shader::TextureType type;
        file.read(reinterpret_cast<char*>(&key), sizeof(key))
            .read(reinterpret_cast<char*>(&type), sizeof(type));
        texture_types.emplace(key, type);
    }
    for (size_t i = 0; i < num_texture_pixel_formats; ++i) {
        u32 key;
        Shader::TexturePixelFormat format;
        file.read(reinterpret_cast<char*>(&key), sizeof(key))
            .read(reinterpret_cast<char*>(&format), sizeof(format));
        texture_pixel_formats.emplace(key, format);
    }
    for (size_t i = 0; i < num_cbuf_values; ++i) {
        u64 key;
        u32 value;
        file.read(reinterpret_cast<char*>(&key), sizeof(key))
            .read(reinterpret_cast<char*>(&value), sizeof(value));
        cbuf_values.emplace(key, value);
    }
    for (size_t i = 0; i < num_cbuf_replacement_values; ++i) {
        u64 key;
        Shader::ReplaceConstant value;
        file.read(reinterpret_cast<char*>(&key), sizeof(key))
            .read(reinterpret_cast<char*>(&value), sizeof(value));
        cbuf_replacements.emplace(key, value);
    }
    if (stage == Shader::Stage::Compute) {
        file.read(reinterpret_cast<char*>(&workgroup_size), sizeof(workgroup_size))
            .read(reinterpret_cast<char*>(&shared_memory_size), sizeof(shared_memory_size));
        initial_offset = Shader::Ampere::HasNativeAddressMap(code) ? sizeof(sph) : 0;
    } else {
        file.read(reinterpret_cast<char*>(&sph), sizeof(sph));
        initial_offset = sizeof(sph);
        if (stage == Shader::Stage::Geometry) {
            file.read(reinterpret_cast<char*>(&gp_passthrough_mask), sizeof(gp_passthrough_mask));
        }
    }
    u8 is_native{};
    u64 num_storage_pointers{};
    file.read(reinterpret_cast<char*>(&is_native), sizeof(is_native))
        .read(reinterpret_cast<char*>(&num_storage_pointers), sizeof(num_storage_pointers));
    if (num_storage_pointers > MAX_MAP_ENTRIES) {
        throw std::length_error("Corrupt shader storage pointer count");
    }
    native_program = is_native != 0;
    has_native_guest_source = false;
    native_abi_version = 0;
    for (size_t i = 0; i < num_storage_pointers; ++i) {
        u64 key{};
        u8 val{};
        file.read(reinterpret_cast<char*>(&key), sizeof(key))
            .read(reinterpret_cast<char*>(&val), sizeof(val));
        storage_pointer_types.emplace(key, val);
    }
    if (is_native >= 2) {
        u32 record_format_ver{};
        u32 payload_bytes{};
        file.read(reinterpret_cast<char*>(&record_format_ver), sizeof(record_format_ver))
            .read(reinterpret_cast<char*>(&payload_bytes), sizeof(payload_bytes));
        constexpr u32 MAX_NATIVE_PAYLOAD_BYTES = 16 * 1024 * 1024;
        if (payload_bytes > MAX_NATIVE_PAYLOAD_BYTES) {
            throw std::ios_base::failure("Corrupt versioned NX2 shader record payload size");
        }
        std::vector<u8> payload(payload_bytes);
        if (payload_bytes > 0) {
            file.read(reinterpret_cast<char*>(payload.data()),
                      static_cast<std::streamsize>(payload_bytes));
        }
        if (record_format_ver >= 1) {
            size_t cursor = 0;
            auto read_pod = [&](auto& dst) -> bool {
                if (cursor + sizeof(dst) > payload.size()) {
                    return false;
                }
                std::memcpy(&dst, payload.data() + cursor, sizeof(dst));
                cursor += sizeof(dst);
                return true;
            };
            u32 num_insts{};
            u32 num_traps{};
            bool ok = read_pod(native_abi_version) && read_pod(native_code_address) &&
                      read_pod(native_lowering_flags) && read_pod(num_insts);
            const size_t inst_bytes = static_cast<size_t>(num_insts) * sizeof(std::array<u32, 4>);
            if (ok && num_insts > 0 && cursor + inst_bytes <= payload.size()) {
                native_source_instructions.resize(num_insts);
                std::memcpy(native_source_instructions.data(), payload.data() + cursor, inst_bytes);
                cursor += inst_bytes;
                ok = read_pod(num_traps);
                const size_t trap_bytes = static_cast<size_t>(num_traps) * sizeof(u32);
                if (ok && cursor + trap_bytes <= payload.size()) {
                    native_verified_traps.resize(num_traps);
                    if (trap_bytes > 0) {
                        std::memcpy(native_verified_traps.data(), payload.data() + cursor,
                                    trap_bytes);
                    }
                    has_native_guest_source = true;
                }
            }
        }
    }
    is_proprietary_driver = native_program || texture_bound == 2;
}

bool FileEnvironment::PrepareNativeForAbi(u32 expected_abi, bool abi_migrated,
                                          std::optional<u64>& updated_hash) {
    updated_hash.reset();
    if (!native_program) {
        return true;
    }
    if (!has_native_guest_source) {
        // Legacy pre-versioned NX2 record (is_native == 1): valid only while ABI unchanged.
        return !abi_migrated;
    }
    if (native_abi_version == expected_abi) {
        return true;
    }

    static_assert(sizeof(Shader::Ampere::Instruction) == sizeof(std::array<u32, 4>));
    std::vector<Shader::Ampere::Instruction> native(native_source_instructions.size());
    if (!native.empty()) {
        std::memcpy(native.data(), native_source_instructions.data(),
                    native.size() * sizeof(Shader::Ampere::Instruction));
    }
    const bool geometry_stage = (native_lowering_flags & 1U) != 0;
    const bool reject_tensor = (native_lowering_flags & 2U) != 0;
    const bool force_emulate = (native_lowering_flags & 64U) != 0;
    const u8 tess_stage = static_cast<u8>((native_lowering_flags >> 2) & 0x0FU);
    auto lowered = Shader::Ampere::LowerToMaxwell(
        native, Shader::Ampere::LowerToMaxwellOptions{
                    .geometry = geometry_stage,
                    .tensor = false,
                    .reject_tensor = reject_tensor,
                    .force_emulate = force_emulate,
                    .native_code_address = native_code_address,
                    .verified_traps = native_verified_traps,
                    .tessellation = static_cast<Shader::Ampere::TessellationStage>(tess_stage),
                });
    if (!lowered) {
        LOG_WARNING(Shader,
                    "Failed to re-lower cached Switch 2 shader (v{} -> v{}) at {:#x}: {}",
                    native_abi_version, expected_abi, native_code_address, lowered.error);
        return false;
    }
    if (lowered.required_texture_buffer != ~0U) {
        texture_bound = lowered.required_texture_buffer;
    }
    code.clear();
    code.resize(sizeof(sph) / sizeof(u64));
    std::memcpy(code.data(), &sph, sizeof(sph));
    for (const u64 instruction : lowered.instructions) {
        if ((code.size() * sizeof(u64)) % 32 == 0) {
            code.push_back(0);
        }
        code.push_back(instruction);
    }
    code.push_back(0);
    Shader::Ampere::AppendNativeAddressMap(code, lowered.source_instruction_offsets);
    read_lowest = 0;
    read_highest = static_cast<u32>((code.size() - 1) * sizeof(u64));
    initial_offset = sizeof(sph);
    native_abi_version = expected_abi;
    updated_hash = Common::CityHash64(reinterpret_cast<const char*>(code.data()),
                                      code.size() * sizeof(u64)) ^
                   0x4f554e4345000002ULL;
    return true;
}

void FileEnvironment::DeserializeMeshMetadata(std::istream& file) {
    file.read(reinterpret_cast<char*>(mesh_registers.data()),
              mesh_registers.size() * sizeof(u32))
        .read(reinterpret_cast<char*>(&mesh_primitive_header),
              sizeof(mesh_primitive_header));
}

void FileEnvironment::Serialize(std::ostream& file) const {
    const u64 code_size{static_cast<u64>(code.size() * sizeof(u64))};
    const u64 num_texture_types{static_cast<u64>(texture_types.size())};
    const u64 num_texture_pixel_formats{static_cast<u64>(texture_pixel_formats.size())};
    const u64 num_cbuf_values{static_cast<u64>(cbuf_values.size())};
    const u64 num_cbuf_replacement_values{static_cast<u64>(cbuf_replacements.size())};

    file.write(reinterpret_cast<const char*>(&code_size), sizeof(code_size))
        .write(reinterpret_cast<const char*>(&num_texture_types), sizeof(num_texture_types))
        .write(reinterpret_cast<const char*>(&num_texture_pixel_formats), sizeof(num_texture_pixel_formats))
        .write(reinterpret_cast<const char*>(&num_cbuf_values), sizeof(num_cbuf_values))
        .write(reinterpret_cast<const char*>(&num_cbuf_replacement_values), sizeof(num_cbuf_replacement_values))
        .write(reinterpret_cast<const char*>(&local_memory_size), sizeof(local_memory_size))
        .write(reinterpret_cast<const char*>(&texture_bound), sizeof(texture_bound))
        .write(reinterpret_cast<const char*>(&start_address), sizeof(start_address))
        .write(reinterpret_cast<const char*>(&read_lowest), sizeof(read_lowest))
        .write(reinterpret_cast<const char*>(&read_highest), sizeof(read_highest))
        .write(reinterpret_cast<const char*>(&viewport_transform_state), sizeof(viewport_transform_state))
        .write(reinterpret_cast<const char*>(&stage), sizeof(stage))
        .write(reinterpret_cast<const char*>(code.data()), static_cast<std::streamsize>(code_size));
    for (const auto& [key, type] : texture_types) {
        file.write(reinterpret_cast<const char*>(&key), sizeof(key))
            .write(reinterpret_cast<const char*>(&type), sizeof(type));
    }
    for (const auto& [key, format] : texture_pixel_formats) {
        file.write(reinterpret_cast<const char*>(&key), sizeof(key))
            .write(reinterpret_cast<const char*>(&format), sizeof(format));
    }
    for (const auto& [key, type] : cbuf_values) {
        file.write(reinterpret_cast<const char*>(&key), sizeof(key))
            .write(reinterpret_cast<const char*>(&type), sizeof(type));
    }
    for (const auto& [key, type] : cbuf_replacements) {
        file.write(reinterpret_cast<const char*>(&key), sizeof(key))
            .write(reinterpret_cast<const char*>(&type), sizeof(type));
    }
    if (stage == Shader::Stage::Compute) {
        file.write(reinterpret_cast<const char*>(&workgroup_size), sizeof(workgroup_size))
            .write(reinterpret_cast<const char*>(&shared_memory_size), sizeof(shared_memory_size));
    } else {
        file.write(reinterpret_cast<const char*>(&sph), sizeof(sph));
        if (stage == Shader::Stage::Geometry) {
            file.write(reinterpret_cast<const char*>(&gp_passthrough_mask),
                       sizeof(gp_passthrough_mask));
        }
    }
    const bool has_versioned_native = native_program && has_native_guest_source;
    const u8 is_native{static_cast<u8>(
        has_versioned_native ? 2 : (native_program ? 1 : 0))};
    const u64 num_storage_pointers{static_cast<u64>(storage_pointer_types.size())};
    file.write(reinterpret_cast<const char*>(&is_native), sizeof(is_native))
        .write(reinterpret_cast<const char*>(&num_storage_pointers), sizeof(num_storage_pointers));
    for (const auto& [key, val] : storage_pointer_types) {
        file.write(reinterpret_cast<const char*>(&key), sizeof(key))
            .write(reinterpret_cast<const char*>(&val), sizeof(val));
    }
    if (has_versioned_native) {
        constexpr u32 NATIVE_RECORD_FORMAT_VER = 1;
        const u32 abi_ver = native_abi_version;
        const u32 num_insts = static_cast<u32>(native_source_instructions.size());
        const u32 num_traps = static_cast<u32>(native_verified_traps.size());
        const u32 payload_bytes = static_cast<u32>(
            sizeof(abi_ver) + sizeof(native_code_address) + sizeof(native_lowering_flags) +
            sizeof(num_insts) + static_cast<size_t>(num_insts) * sizeof(std::array<u32, 4>) +
            sizeof(num_traps) + static_cast<size_t>(num_traps) * sizeof(u32));
        file.write(reinterpret_cast<const char*>(&NATIVE_RECORD_FORMAT_VER),
                   sizeof(NATIVE_RECORD_FORMAT_VER))
            .write(reinterpret_cast<const char*>(&payload_bytes), sizeof(payload_bytes))
            .write(reinterpret_cast<const char*>(&abi_ver), sizeof(abi_ver))
            .write(reinterpret_cast<const char*>(&native_code_address),
                   sizeof(native_code_address))
            .write(reinterpret_cast<const char*>(&native_lowering_flags),
                   sizeof(native_lowering_flags))
            .write(reinterpret_cast<const char*>(&num_insts), sizeof(num_insts));
        if (num_insts > 0) {
            file.write(reinterpret_cast<const char*>(native_source_instructions.data()),
                       static_cast<std::streamsize>(num_insts * sizeof(std::array<u32, 4>)));
        }
        file.write(reinterpret_cast<const char*>(&num_traps), sizeof(num_traps));
        if (num_traps > 0) {
            file.write(reinterpret_cast<const char*>(native_verified_traps.data()),
                       static_cast<std::streamsize>(num_traps * sizeof(u32)));
        }
    }
}

void FileEnvironment::SerializeMeshMetadata(std::ostream& file) const {
    file.write(reinterpret_cast<const char*>(mesh_registers.data()),
               mesh_registers.size() * sizeof(u32))
        .write(reinterpret_cast<const char*>(&mesh_primitive_header),
               sizeof(mesh_primitive_header));
}

bool FileEnvironment::IsCbufStorageBufferPointer(u32 index, u32 offset) {
    const auto it = storage_pointer_types.find(MakeCbufKey(index, offset));
    if (it == storage_pointer_types.end()) {
        return false;
    }
    return it->second != 0;
}

bool FileEnvironment::IsCbufIndirectStorageBufferPointer(u32 index, u32 offset, u32 indirect) {
    const auto it = storage_pointer_types.find(MakeIndirectCbufKey(index, offset, indirect));
    if (it == storage_pointer_types.end()) {
        return false;
    }
    return it->second != 0;
}

void FileEnvironment::Dump(u64 pipeline_hash, u64 shader_hash) {
    DumpImpl(pipeline_hash, shader_hash, code, read_highest, read_lowest, initial_offset, stage);
}

u32 FileEnvironment::TranslateProgramAddress(u32 address) const {
    if (const auto translated = Shader::Ampere::NativeProgramAddress(code, address)) return *translated;
    if (Shader::Ampere::HasNativeAddressMap(code))
        throw Shader::RuntimeError("Invalid cached native indirect branch address {:#x}", address);
    return address;
}

u64 FileEnvironment::ReadInstruction(u32 address) {
    if (address < read_lowest || address > read_highest) {
        throw Shader::LogicError("Out of bounds address {}", address);
    }
    return code[(address - read_lowest) / sizeof(u64)];
}

u32 FileEnvironment::ReadCbufValue(u32 cbuf_index, u32 cbuf_offset) {
    const auto it{cbuf_values.find(MakeCbufKey(cbuf_index, cbuf_offset))};
    if (it == cbuf_values.end()) {
        throw Shader::LogicError("Uncached read texture type");
    }
    return it->second;
}

Shader::TextureType FileEnvironment::ReadTextureType(u32 handle) {
    const auto it{texture_types.find(handle)};
    if (it == texture_types.end()) {
        throw Shader::LogicError("Uncached read texture type");
    }
    return it->second;
}

Shader::TexturePixelFormat FileEnvironment::ReadTexturePixelFormat(u32 handle) {
    const auto it{texture_pixel_formats.find(handle)};
    if (it == texture_pixel_formats.end()) {
        throw Shader::LogicError("Uncached read texture pixel format");
    }
    return it->second;
}

bool FileEnvironment::IsTexturePixelFormatInteger(u32 handle) {
    return VideoCore::Surface::IsPixelFormatInteger(
        static_cast<VideoCore::Surface::PixelFormat>(ReadTexturePixelFormat(handle)));
}

u32 FileEnvironment::ReadViewportTransformState() {
    return viewport_transform_state;
}

u32 FileEnvironment::LocalMemorySize() const {
    return local_memory_size;
}

u32 FileEnvironment::SharedMemorySize() const {
    return shared_memory_size;
}

u32 FileEnvironment::TextureBoundBuffer() const {
    return texture_bound;
}

std::array<u32, 3> FileEnvironment::WorkgroupSize() const {
    return workgroup_size;
}

Shader::EnvSnapshot FileEnvironment::CaptureEnvSnapshot() const {
    if (!cbuf_replacements.empty() || (!native_program && !storage_pointer_types.empty())) {
        return {};
    }
    Shader::EnvSnapshot snap;
    snap.texture_types.reserve(texture_types.size());
    for (const auto& [k, v] : texture_types) {
        snap.texture_types.emplace_back(k, v);
    }
    snap.texture_pixel_formats.reserve(texture_pixel_formats.size());
    for (const auto& [k, v] : texture_pixel_formats) {
        snap.texture_pixel_formats.emplace_back(k, v);
    }
    snap.cbuf_values.reserve(cbuf_values.size());
    for (const auto& [k, v] : cbuf_values) {
        if ((k & (u64{1} << 63)) != 0) {
            return {};
        }
        snap.cbuf_values.emplace_back(k, v);
    }
    snap.workgroup_size = workgroup_size;
    snap.local_memory_size = local_memory_size;
    snap.shared_memory_size = shared_memory_size;
    snap.texture_bound = texture_bound;
    snap.viewport_transform_state = viewport_transform_state;
    snap.cacheable = true;
    return snap;
}
NativeEnvExtra FileEnvironment::CaptureNativeEnvExtra() const {
    if (!native_program) return {};
    return {.storage_pointer_types = {storage_pointer_types.begin(), storage_pointer_types.end()},
            .mesh_registers = mesh_registers, .mesh_primitive_header = mesh_primitive_header, .has_native_meta = true};
}

std::optional<Shader::ReplaceConstant> FileEnvironment::GetReplaceConstBuffer(u32 bank,
                                                                              u32 offset) {
    const u64 key = (static_cast<u64>(bank) << 32) | static_cast<u64>(offset);
    auto it = cbuf_replacements.find(key);
    if (it == cbuf_replacements.end()) {
        return std::nullopt;
    }
    return it->second;
}

namespace {

struct SpanInputStreamBuf final : public std::streambuf {
    SpanInputStreamBuf(char* begin, size_t size) {
        setg(begin, begin, begin + size);
    }

protected:
    pos_type seekoff(off_type off, std::ios_base::seekdir dir,
                     std::ios_base::openmode which) override {
        if ((which & std::ios_base::in) == 0) {
            return pos_type(off_type(-1));
        }
        char* next = nullptr;
        if (dir == std::ios_base::beg) {
            next = eback() + off;
        } else if (dir == std::ios_base::cur) {
            next = gptr() + off;
        } else if (dir == std::ios_base::end) {
            next = egptr() + off;
        } else {
            return pos_type(off_type(-1));
        }
        if (next < eback() || next > egptr()) {
            return pos_type(off_type(-1));
        }
        setg(eback(), next, egptr());
        return pos_type(next - eback());
    }

    pos_type seekpos(pos_type pos, std::ios_base::openmode which) override {
        return seekoff(off_type(pos), std::ios_base::beg, which);
    }
};

struct FramedRecordHeader {
    u32 magic;
    u32 payload_size;
    u32 payload_crc32;
};
static_assert(sizeof(FramedRecordHeader) == 12);

struct PersistentCacheWriter {
    std::unique_ptr<std::array<char, 65536>> io_buf;
    std::ofstream file;
    u64 last_good_size{0};
};

std::mutex s_writer_mutex;
std::unordered_map<std::string, PersistentCacheWriter> s_open_writers;

std::string WriterMapKey(const std::filesystem::path& filename) {
    return Common::FS::PathToUTF8String(filename);
}

void TruncateCacheTail(const std::filesystem::path& filename, u64 valid_size,
                       const char* reason, size_t preserved_entries) {
    constexpr u64 HEADER_SIZE = 12;
    if (valid_size > HEADER_SIZE) {
        std::error_code ec;
        std::filesystem::resize_file(filename, static_cast<std::uintmax_t>(valid_size), ec);
        if (ec) {
            LOG_ERROR(Common_Filesystem, "Pipeline cache {} for '{}' at {}B, resize failed: {}",
                      reason, Common::FS::PathToUTF8String(filename), valid_size, ec.message());
        } else {
            LOG_WARNING(Common_Filesystem, "Pipeline cache {} for '{}'; truncated tail to {}B ({} entries)",
                        reason, Common::FS::PathToUTF8String(filename), valid_size, preserved_entries);
        }
    } else if (valid_size == HEADER_SIZE) {
        std::error_code ec;
        std::filesystem::resize_file(filename, static_cast<std::uintmax_t>(valid_size), ec);
        if (ec) {
            LOG_WARNING(Common_Filesystem, "Pipeline cache {} for '{}'; rollback failed: {}",
                        reason, Common::FS::PathToUTF8String(filename), ec.message());
        } else {
            LOG_WARNING(Common_Filesystem, "Pipeline cache {} for '{}'; rolled back to header",
                        reason, Common::FS::PathToUTF8String(filename));
        }
    } else {
        LOG_WARNING(Common_Filesystem, "Pipeline cache {} for '{}'; removing unusable file",
                    reason, Common::FS::PathToUTF8String(filename));
        if (!Common::FS::RemoveFile(filename)) {
            LOG_ERROR(Common_Filesystem, "Failed to delete unusable pipeline cache file {}",
                      Common::FS::PathToUTF8String(filename));
        }
    }
}

} // namespace

Shader::ShaderCompatFlags GetActiveShaderCompatFlags() noexcept {
    const char* const env_native_gs = Settings::GetDebugOverride("EDEN_NX2_ENABLE_GS");
    const bool disable_native_gs =
        env_native_gs != nullptr ? (env_native_gs[0] == '0')
                                 : Settings::values.shader_disable_native_geometry_stage;
    return Shader::ShaderCompatFlags{
        .disable_native_geometry_stage = disable_native_gs,
        .forbid_async_compute_skip = Settings::values.shader_forbid_async_compute_skip,
        .allow_async_screen_overlay_skip = Settings::values.shader_allow_async_screen_overlay_skip,
        .reject_native_tensor_ops = Settings::values.shader_reject_native_tensor_ops,
    };
}

u32 ComputePipelineRecordCrc32(const void* data, size_t size) noexcept {
    static constexpr auto table = []() constexpr {
        std::array<u32, 256> t{};
        for (u32 i = 0; i < 256; ++i) {
            u32 c = i;
            for (int bit = 0; bit < 8; ++bit) {
                c = (c & 1U) != 0 ? (0xEDB88320U ^ (c >> 1)) : (c >> 1);
            }
            t[i] = c;
        }
        return t;
    }();
    u32 crc = 0xFFFFFFFFU;
    const auto* bytes = static_cast<const u8*>(data);
    for (size_t i = 0; i < size; ++i) {
        crc = table[(crc ^ bytes[i]) & 0xFFU] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFU;
}

void ClosePipelineCacheFile(const std::filesystem::path& filename) {
    if (filename.empty()) {
        return;
    }
    std::scoped_lock lock{s_writer_mutex};
    const auto it = s_open_writers.find(WriterMapKey(filename));
    if (it != s_open_writers.end()) {
        if (it->second.file.is_open()) {
            try {
                it->second.file.flush();
            } catch (const std::ios_base::failure&) {
            }
            it->second.file.close();
        }
        s_open_writers.erase(it);
    }
}

void CloseAllPipelineCacheFiles() {
    std::scoped_lock lock{s_writer_mutex};
    for (auto& [_, writer] : s_open_writers) {
        if (writer.file.is_open()) {
            try {
                writer.file.flush();
            } catch (const std::ios_base::failure&) {
            }
            writer.file.close();
        }
    }
    s_open_writers.clear();
}

static void SerializePipelineImpl(std::span<const char> key,
                                  std::span<const GenericEnvironment* const> envs,
                                  const std::filesystem::path& filename, u32 cache_version,
                                  const std::array<char, 8>& magic_number,
                                  bool include_mesh_metadata) {
    if (!std::ranges::all_of(envs, &GenericEnvironment::CanBeSerialized)) {
        return;
    }

    // Serialize the entire framed record (12-byte header + payload) into a single contiguous
    // buffer so we can stamp exact length + CRC32 and emit it in one write without leaving
    // half-serialized records on disk.
    std::ostringstream record_stream(std::ios::binary);
    const FramedRecordHeader placeholder_frame{};
    record_stream.write(reinterpret_cast<const char*>(&placeholder_frame), sizeof(placeholder_frame));
    const u32 num_envs{static_cast<u32>(envs.size())};
    record_stream.write(reinterpret_cast<const char*>(&num_envs), sizeof(num_envs));
    for (const GenericEnvironment* const env : envs) {
        env->Serialize(record_stream);
        if (include_mesh_metadata) {
            env->SerializeMeshMetadata(record_stream);
        }
    }
    record_stream.write(key.data(), static_cast<std::streamsize>(key.size_bytes()));
    std::string framed_record = record_stream.str();
    if (framed_record.size() <= sizeof(FramedRecordHeader) ||
        framed_record.size() - sizeof(FramedRecordHeader) > 32ULL * 1024ULL * 1024ULL) {
        LOG_ERROR(Common_Filesystem, "Refusing to serialize oversized pipeline cache record ({} bytes)",
                  framed_record.size());
        return;
    }
    const size_t payload_size = framed_record.size() - sizeof(FramedRecordHeader);
    const FramedRecordHeader frame{
        .magic = PIPELINE_RECORD_MAGIC,
        .payload_size = static_cast<u32>(payload_size),
        .payload_crc32 = ComputePipelineRecordCrc32(
            framed_record.data() + sizeof(FramedRecordHeader), payload_size),
    };
    std::memcpy(framed_record.data(), &frame, sizeof(frame));

    std::scoped_lock lock{s_writer_mutex};
    const std::string map_key = WriterMapKey(filename);
    u64 rollback_size = 0;
    try {
        auto& writer = s_open_writers[map_key];
        if (!writer.file.is_open()) {
            if (!writer.io_buf) {
                writer.io_buf = std::make_unique<std::array<char, 65536>>();
            }
            writer.file.clear();
            writer.file.rdbuf()->pubsetbuf(writer.io_buf->data(),
                                           static_cast<std::streamsize>(writer.io_buf->size()));
            writer.file.open(filename, std::ios::binary | std::ios::ate | std::ios::app);
            if (!writer.file.is_open()) {
                LOG_WARNING(Common_Filesystem,
                            "Failed to open pipeline cache file '{}' for append (transient lock?); preserving existing cache",
                            Common::FS::PathToUTF8String(filename));
                s_open_writers.erase(map_key);
                return;
            }
            writer.file.exceptions(std::ofstream::failbit | std::ofstream::badbit);
            const auto pos = writer.file.tellp();
            writer.last_good_size = pos > 0 ? static_cast<u64>(pos) : 0;
            constexpr u64 HEADER_SIZE = 12;
            if (writer.last_good_size > 0 && writer.last_good_size < HEADER_SIZE) {
                LOG_WARNING(Common_Filesystem,
                            "Recovering truncated pipeline cache header ({} bytes) in '{}'",
                            writer.last_good_size, Common::FS::PathToUTF8String(filename));
                writer.file.exceptions(std::ios_base::goodbit);
                writer.file.close();
                Common::FS::RemoveFile(filename);
                writer.file.clear();
                writer.file.open(filename, std::ios::binary | std::ios::ate | std::ios::app);
                if (!writer.file.is_open()) {
                    s_open_writers.erase(map_key);
                    return;
                }
                writer.file.exceptions(std::ofstream::failbit | std::ofstream::badbit);
                writer.last_good_size = 0;
            }
            if (writer.last_good_size == 0) {
                writer.file.write(magic_number.data(), magic_number.size())
                    .write(reinterpret_cast<const char*>(&cache_version), sizeof(cache_version));
                writer.file.flush();
                writer.last_good_size = HEADER_SIZE;
            }
        }
        rollback_size = writer.last_good_size;
        writer.file.write(framed_record.data(), static_cast<std::streamsize>(framed_record.size()));
        writer.file.flush();
        const auto new_pos = writer.file.tellp();
        if (new_pos > 0) {
            writer.last_good_size = static_cast<u64>(new_pos);
        } else {
            writer.last_good_size = rollback_size + framed_record.size();
        }
    } catch (const std::ios_base::failure& e) {
        LOG_ERROR(Common_Filesystem, "Pipeline cache write failed for '{}': {}",
                  Common::FS::PathToUTF8String(filename), e.what());
        if (const auto it = s_open_writers.find(map_key); it != s_open_writers.end()) {
            it->second.file.exceptions(std::ios_base::goodbit);
            if (it->second.file.is_open()) {
                it->second.file.close();
            }
            s_open_writers.erase(it);
        }
        if (rollback_size >= 12) {
            TruncateCacheTail(filename, rollback_size, "write error", 0);
        }
    }
}

void SerializePipeline(std::span<const char> key, std::span<const GenericEnvironment* const> envs,
                       const std::filesystem::path& filename, u32 cache_version) {
    SerializePipelineImpl(key, envs, filename, cache_version, MAGIC_NUMBER, false);
}

void SerializeMeshPipeline(std::span<const char> key, std::span<const GenericEnvironment* const> envs,
                           const std::filesystem::path& filename, u32 cache_version) {
    SerializePipelineImpl(key, envs, filename, cache_version, MESH_MAGIC_NUMBER, true);
}

static void LoadPipelinesImpl(
    std::stop_token stop_loading, const std::filesystem::path& filename, u32 expected_cache_version,
    const std::array<char, 8>& expected_magic, bool include_mesh_metadata,
    Common::UniqueFunction<void, std::istream&, FileEnvironment> load_compute,
    Common::UniqueFunction<void, std::istream&, std::vector<FileEnvironment>> load_graphics) {
    ClosePipelineCacheFile(filename);

    std::array<char, 65536> io_buf{};
    std::ifstream file;
    file.rdbuf()->pubsetbuf(io_buf.data(), static_cast<std::streamsize>(io_buf.size()));
    file.open(filename, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        return;
    }

    u64 last_good_offset = 0;
    size_t loaded_entries = 0;
    bool needs_tail_truncate = false;
    const char* truncate_reason = "corrupt tail";

    try {
        file.exceptions(std::ifstream::failbit | std::ifstream::badbit);
        const auto end{file.tellg()};
        if (end < static_cast<std::streampos>(12)) {
            file.close();
            TruncateCacheTail(filename, 0, "truncated header", 0);
            return;
        }
        file.seekg(0, std::ios::beg);

        std::array<char, 8> magic_number{};
        u32 cache_version{};
        file.read(magic_number.data(), magic_number.size())
            .read(reinterpret_cast<char*>(&cache_version), sizeof(cache_version));
        if (magic_number != expected_magic || cache_version != expected_cache_version) {
            file.close();
            if (Common::FS::RemoveFile(filename)) {
                if (magic_number != expected_magic) {
                    LOG_ERROR(Common_Filesystem, "Invalid pipeline cache file");
                }
                if (cache_version != expected_cache_version) {
                    LOG_INFO(Common_Filesystem, "Deleting old pipeline cache");
                }
            } else {
                LOG_ERROR(Common_Filesystem,
                          "Invalid pipeline cache file and failed to delete it in \"{}\"",
                          Common::FS::PathToUTF8String(filename));
            }
            return;
        }
        last_good_offset = 12;

        std::vector<char> record_buf;
        while (file.tellg() < end) {
            if (stop_loading.stop_requested()) {
                return;
            }
            const auto entry_start = file.tellg();
            last_good_offset = static_cast<u64>(entry_start);
            const auto remaining = static_cast<u64>(end - entry_start);
            if (remaining < sizeof(u32)) {
                needs_tail_truncate = true;
                truncate_reason = "truncated record prefix";
                break;
            }

            u32 first_word{};
            file.read(reinterpret_cast<char*>(&first_word), sizeof(first_word));

            if (first_word == PIPELINE_RECORD_MAGIC) {
                if (remaining < sizeof(FramedRecordHeader)) {
                    needs_tail_truncate = true;
                    truncate_reason = "truncated framed record header";
                    break;
                }
                u32 payload_size{};
                u32 payload_crc32{};
                file.read(reinterpret_cast<char*>(&payload_size), sizeof(payload_size))
                    .read(reinterpret_cast<char*>(&payload_crc32), sizeof(payload_crc32));
                constexpr u32 MAX_RECORD_BYTES = 32U * 1024U * 1024U;
                if (payload_size < sizeof(u32) || payload_size > MAX_RECORD_BYTES ||
                    sizeof(FramedRecordHeader) + static_cast<u64>(payload_size) > remaining) {
                    needs_tail_truncate = true;
                    truncate_reason = "truncated framed record payload";
                    break;
                }
                record_buf.resize(payload_size);
                file.read(record_buf.data(), static_cast<std::streamsize>(payload_size));
                const u32 actual_crc = ComputePipelineRecordCrc32(record_buf.data(), payload_size);
                if (actual_crc != payload_crc32) {
                    needs_tail_truncate = true;
                    truncate_reason = "CRC32 mismatch";
                    break;
                }

                SpanInputStreamBuf mem_buf(record_buf.data(), payload_size);
                std::istream mem_stream(&mem_buf);
                mem_stream.exceptions(std::istream::failbit | std::istream::badbit);
                u32 num_envs{};
                mem_stream.read(reinterpret_cast<char*>(&num_envs), sizeof(num_envs));
                if (num_envs == 0 || num_envs > Maxwell::MaxShaderProgram) {
                    needs_tail_truncate = true;
                    truncate_reason = "invalid framed shader count";
                    break;
                }
                std::vector<FileEnvironment> envs(num_envs);
                for (FileEnvironment& env : envs) {
                    env.Deserialize(mem_stream);
                    if (include_mesh_metadata) {
                        env.DeserializeMeshMetadata(mem_stream);
                    }
                }
                if (!include_mesh_metadata && envs.front().ShaderStage() == Shader::Stage::Compute) {
                    load_compute(mem_stream, std::move(envs.front()));
                } else {
                    load_graphics(mem_stream, std::move(envs));
                }
                if (mem_stream.tellg() != static_cast<std::streampos>(payload_size)) {
                    needs_tail_truncate = true;
                    truncate_reason = "framed payload size mismatch";
                    break;
                }
                last_good_offset = static_cast<u64>(file.tellg());
                ++loaded_entries;
            } else {
                // Backward-compatible unframed legacy record (first_word == num_envs)
                const u32 num_envs = first_word;
                if (num_envs == 0 || num_envs > Maxwell::MaxShaderProgram) {
                    needs_tail_truncate = true;
                    truncate_reason = "invalid legacy shader count";
                    break;
                }
                std::vector<FileEnvironment> envs(num_envs);
                for (FileEnvironment& env : envs) {
                    env.Deserialize(file);
                    if (include_mesh_metadata) {
                        env.DeserializeMeshMetadata(file);
                    }
                }
                if (!include_mesh_metadata && envs.front().ShaderStage() == Shader::Stage::Compute) {
                    load_compute(file, std::move(envs.front()));
                } else {
                    load_graphics(file, std::move(envs));
                }
                last_good_offset = static_cast<u64>(file.tellg());
                ++loaded_entries;
            }
        }
    } catch (const std::ios_base::failure& e) {
        LOG_WARNING(Common_Filesystem, "Pipeline cache read interrupted in '{}': {}",
                    Common::FS::PathToUTF8String(filename), e.what());
        needs_tail_truncate = true;
        truncate_reason = "I/O read error";
    } catch (const std::length_error& e) {
        LOG_WARNING(Common_Filesystem, "Corrupt pipeline cache entry in '{}': {}",
                    Common::FS::PathToUTF8String(filename), e.what());
        needs_tail_truncate = true;
        truncate_reason = "corrupt entry length";
    } catch (const std::bad_alloc& e) {
        LOG_WARNING(Common_Filesystem, "Corrupt pipeline cache entry in '{}': {}",
                    Common::FS::PathToUTF8String(filename), e.what());
        needs_tail_truncate = true;
        truncate_reason = "corrupt entry allocation";
    } catch (const std::exception& e) {
        LOG_WARNING(Common_Filesystem, "Pipeline cache deserialization error in '{}': {}",
                    Common::FS::PathToUTF8String(filename), e.what());
        needs_tail_truncate = true;
        truncate_reason = "deserialization error";
    }

    if (needs_tail_truncate) {
        file.exceptions(std::ios_base::goodbit);
        if (file.is_open()) {
            file.close();
        }
        TruncateCacheTail(filename, last_good_offset, truncate_reason, loaded_entries);
    }
}

void LoadPipelines(
    std::stop_token stop_loading, const std::filesystem::path& filename, u32 expected_cache_version,
    Common::UniqueFunction<void, std::istream&, FileEnvironment> load_compute,
    Common::UniqueFunction<void, std::istream&, std::vector<FileEnvironment>> load_graphics) {
    LoadPipelinesImpl(stop_loading, filename, expected_cache_version, MAGIC_NUMBER, false,
                      std::move(load_compute), std::move(load_graphics));
}

void LoadMeshPipelines(
    std::stop_token stop_loading, const std::filesystem::path& filename, u32 expected_cache_version,
    Common::UniqueFunction<void, std::istream&, std::vector<FileEnvironment>> load_graphics) {
    LoadPipelinesImpl(stop_loading, filename, expected_cache_version, MESH_MAGIC_NUMBER, true,
                      {}, std::move(load_graphics));
}

void MigrateSwitch2PipelinesFile(const std::filesystem::path& filename, u32 expected_cache_version,
                                 u32 expected_abi, bool include_mesh_metadata,
                                 size_t compute_key_size, size_t graphics_key_size) {
    if (filename.empty() || !std::filesystem::exists(filename)) {
        return;
    }
    ClosePipelineCacheFile(filename);
    std::filesystem::path tmp_path = filename;
    tmp_path += ".migrated";
    std::error_code ec;
    std::filesystem::remove(tmp_path, ec);

    std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return;
    }
    const auto& magic_number = include_mesh_metadata ? MESH_MAGIC_NUMBER : MAGIC_NUMBER;
    out.write(magic_number.data(), magic_number.size())
        .write(reinterpret_cast<const char*>(&expected_cache_version),
               sizeof(expected_cache_version));

    auto write_framed = [&](std::span<const FileEnvironment> envs, std::span<const char> key_bytes) {
        std::ostringstream record_stream(std::ios::binary);
        const FramedRecordHeader placeholder_frame{};
        record_stream.write(reinterpret_cast<const char*>(&placeholder_frame),
                            sizeof(placeholder_frame));
        const u32 num_envs = static_cast<u32>(envs.size());
        record_stream.write(reinterpret_cast<const char*>(&num_envs), sizeof(num_envs));
        for (const FileEnvironment& env : envs) {
            env.Serialize(record_stream);
            if (include_mesh_metadata) {
                env.SerializeMeshMetadata(record_stream);
            }
        }
        record_stream.write(key_bytes.data(), static_cast<std::streamsize>(key_bytes.size()));
        std::string framed_record = record_stream.str();
        if (framed_record.size() <= sizeof(FramedRecordHeader) ||
            framed_record.size() - sizeof(FramedRecordHeader) > 32ULL * 1024ULL * 1024ULL) {
            return;
        }
        const size_t payload_size = framed_record.size() - sizeof(FramedRecordHeader);
        const FramedRecordHeader frame{
            .magic = PIPELINE_RECORD_MAGIC,
            .payload_size = static_cast<u32>(payload_size),
            .payload_crc32 = ComputePipelineRecordCrc32(
                framed_record.data() + sizeof(FramedRecordHeader), payload_size),
        };
        std::memcpy(framed_record.data(), &frame, sizeof(frame));
        out.write(framed_record.data(), static_cast<std::streamsize>(framed_record.size()));
    };

    size_t written_records = 0;
    std::stop_source dummy_stop;
    LoadPipelinesImpl(
        dummy_stop.get_token(), filename, expected_cache_version, magic_number,
        include_mesh_metadata,
        [&](std::istream& file, FileEnvironment env) {
            std::vector<char> key_buf(compute_key_size);
            file.read(key_buf.data(), static_cast<std::streamsize>(key_buf.size()));
            std::optional<u64> updated_hash;
            if (!env.PrepareNativeForAbi(expected_abi, true, updated_hash)) {
                return;
            }
            if (updated_hash.has_value() && key_buf.size() >= sizeof(u64)) {
                std::memcpy(key_buf.data(), &*updated_hash, sizeof(u64));
            }
            std::array<FileEnvironment, 1> single_env{std::move(env)};
            write_framed(single_env, key_buf);
            ++written_records;
        },
        [&](std::istream& file, std::vector<FileEnvironment> envs) {
            std::vector<char> key_buf(graphics_key_size);
            file.read(key_buf.data(), static_cast<std::streamsize>(key_buf.size()));
            std::array<u64, Maxwell::MaxShaderProgram> hashes{};
            if (key_buf.size() < sizeof(hashes)) {
                return;
            }
            std::memcpy(hashes.data(), key_buf.data(), sizeof(hashes));
            size_t env_idx = 0;
            for (size_t slot = 0; slot < Maxwell::MaxShaderProgram; ++slot) {
                if (hashes[slot] == 0) {
                    continue;
                }
                if (env_idx >= envs.size()) {
                    return;
                }
                std::optional<u64> updated_hash;
                if (!envs[env_idx].PrepareNativeForAbi(expected_abi, true, updated_hash)) {
                    return;
                }
                if (updated_hash.has_value()) {
                    hashes[slot] = *updated_hash;
                }
                ++env_idx;
            }
            std::memcpy(key_buf.data(), hashes.data(), sizeof(hashes));
            write_framed(envs, key_buf);
            ++written_records;
        });

    out.flush();
    const bool ok = out.good();
    out.close();
    if (!ok) {
        std::filesystem::remove(tmp_path, ec);
        return;
    }
    std::filesystem::rename(tmp_path, filename, ec);
    if (ec) {
        LOG_WARNING(Common_Filesystem,
                    "Failed to finalize migrated Switch 2 cache '{}' ({}); keeping original",
                    Common::FS::PathToUTF8String(filename), ec.message());
        std::filesystem::remove(tmp_path, ec);
    } else {
        LOG_INFO(Common_Filesystem,
                 "Persisted {} migrated Switch 2 shader cache records to '{}'",
                 written_records, Common::FS::PathToUTF8String(filename));
    }
}

} // namespace VideoCommon
