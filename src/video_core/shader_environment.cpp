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
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <stdexcept>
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
#include "shader_recompiler/frontend/ampere/lower_to_maxwell.h"
#include "shader_recompiler/frontend/ampere/program_override.h"
#include "shader_recompiler/frontend/ampere/program_capture.h"
#include "shader_recompiler/frontend/ampere/program_address_map.h"
#include "shader_recompiler/frontend/ampere/trap_guards.h"
#include "video_core/fire_emblem_upscale.h"
#include "video_core/engines/kepler_compute.h"
#include "video_core/memory_manager.h"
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
    if (IsNativeProgram() || HasHLEMacroState() || has_unbound_instructions ||
        !cbuf_replacements.empty() || !storage_pointer_types.empty()) {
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

void GenericEnvironment::Serialize(std::ofstream& file) const {
    const u64 code_size{static_cast<u64>(CachedSizeBytes())};
    const u64 num_texture_types{static_cast<u64>(texture_types.size())};
    const u64 num_texture_pixel_formats{static_cast<u64>(texture_pixel_formats.size())};
    const u64 num_cbuf_values{static_cast<u64>(cbuf_values.size())};
    const u64 num_cbuf_replacement_values{static_cast<u64>(cbuf_replacements.size())};

    file.write(reinterpret_cast<const char*>(&code_size), sizeof(code_size))
        .write(reinterpret_cast<const char*>(&num_texture_types), sizeof(num_texture_types))
        .write(reinterpret_cast<const char*>(&num_texture_pixel_formats),
               sizeof(num_texture_pixel_formats))
        .write(reinterpret_cast<const char*>(&num_cbuf_values), sizeof(num_cbuf_values))
        .write(reinterpret_cast<const char*>(&num_cbuf_replacement_values),
               sizeof(num_cbuf_replacement_values))
        .write(reinterpret_cast<const char*>(&local_memory_size), sizeof(local_memory_size))
        .write(reinterpret_cast<const char*>(&texture_bound), sizeof(texture_bound))
        .write(reinterpret_cast<const char*>(&start_address), sizeof(start_address))
        .write(reinterpret_cast<const char*>(&cached_lowest), sizeof(cached_lowest))
        .write(reinterpret_cast<const char*>(&cached_highest), sizeof(cached_highest))
        .write(reinterpret_cast<const char*>(&viewport_transform_state),
               sizeof(viewport_transform_state))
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
    const u8 is_native{static_cast<u8>(native_source_size != 0 ? 1 : 0)};
    const u64 num_storage_pointers{static_cast<u64>(storage_pointer_types.size())};
    file.write(reinterpret_cast<const char*>(&is_native), sizeof(is_native))
        .write(reinterpret_cast<const char*>(&num_storage_pointers), sizeof(num_storage_pointers));
    for (const auto& [key, val] : storage_pointer_types) {
        file.write(reinterpret_cast<const char*>(&key), sizeof(key))
            .write(reinterpret_cast<const char*>(&val), sizeof(val));
    }
}

void GenericEnvironment::SerializeMeshMetadata(std::ofstream& file) const {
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
    const auto handle{Tegra::Texture::TexturePair(raw, via_header_index)};
    const u32 index{Tegra::Texture::TextureHeaderIndex(handle.first, tic_limit,
                                                       gpu_memory->UsesNativeTiling())};
    if (index > tic_limit) {
        return {};
    }
    const GPUVAddr descriptor_addr{tic_addr + index * sizeof(Tegra::Texture::TICEntry)};
    Tegra::Texture::TICEntry entry{};
    gpu_memory->ReadBlock(descriptor_addr, &entry, sizeof(entry));
    if (gpu_memory->UsesNativeTiling() && entry.Address() == 0 && index > 0 && (index % 32) == 0) {
        const u32 alt_index = index / 32;
        if (alt_index <= tic_limit) {
            Tegra::Texture::TICEntry alt_entry{};
            gpu_memory->ReadBlock(tic_addr + alt_index * sizeof(Tegra::Texture::TICEntry),
                                  &alt_entry, sizeof(alt_entry));
            if (alt_entry.Address() != 0) {
                return alt_entry;
            }
        }
    }
    return entry;
}

void GenericEnvironment::InitializeNativeCode(
    u32 source_header_size, const std::function<bool(u64)>& on_native_key,
    bool geometry_stage, u8 tessellation_stage, bool is_compute) {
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
            throw Shader::RuntimeError("Native shader branch outside capture bounds at {:#x} +{:#x} [{:08x} {:08x} {:08x} {:08x}] (farthest branch {:#x}, call {:#x}{})",
                                       program_base + native_header_size, index * 16,
                                       instruction.words[0], instruction.words[1], instruction.words[2], instruction.words[3],
                                       capture.LastForwardTarget() * 16, capture.LastCallTarget() * 16,
                                       capture.ComputedBranch() ? ", computed branch" : "");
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
        VideoCommon::FireEmblemUpscale::IsFireEmblemProgram(Settings::GetCurrentProgramID());
    auto lowered = Shader::Ampere::LowerToMaxwell(
        native, Shader::Ampere::LowerToMaxwellOptions{
                    .geometry = geometry_stage,
                    .tensor = false,
                    .reject_tensor = reject_tensor,
                    .native_code_address = program_base + native_header_size,
                    .verified_traps = verified_traps,
                    .tessellation = static_cast<Shader::Ampere::TessellationStage>(tessellation_stage),
                });
    if (!lowered) {
        static const char* const override_dir = std::getenv("EDEN_NATIVE_SHADER_OVERRIDE_DIR");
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
                LOG_WARNING(Shader,
                            "Native shader lowering failed at {:#x}, instruction {:#x} ({:08x} {:08x} {:08x} {:08x}): {}",
                            program_base, lowered.error_offset, w[0], w[1], w[2], w[3],
                            lowered.error);
                Common::Log::WriteGameDiag(
                    "SHADER.FAIL",
                    fmt::format("stage={} addr={:#x} err_off={:#x} words=[{:08x} {:08x} {:08x} {:08x}] reason={}",
                                static_cast<u32>(stage), program_base, lowered.error_offset,
                                w[0], w[1], w[2], w[3], lowered.error));
            } else {
                LOG_WARNING(Shader, "Native shader lowering failed at {:#x}, instruction {:#x}: {}",
                            program_base, lowered.error_offset, lowered.error);
                Common::Log::WriteGameDiag(
                    "SHADER.FAIL",
                    fmt::format("stage={} addr={:#x} err_off={:#x} reason={}",
                                static_cast<u32>(stage), program_base, lowered.error_offset,
                                lowered.error));
            }
        }
        throw Shader::RuntimeError("Native shader at {:#x}, instruction {:#x}: {}",
                                   program_base, lowered.error_offset, lowered.error);
    }
    if (lowered.required_texture_buffer != ~0U) {
        // Native TEX carries its cbuf index explicitly; TEXS obtains it from the environment.
        texture_bound = lowered.required_texture_buffer;
    }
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
    gpu_memory->ReadBlock(program_base + start_address, &sph, sizeof(sph));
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
        static const char* const env_native_gs = std::getenv("EDEN_NX2_ENABLE_GS");
        const u64 base_tid = Settings::GetCurrentProgramID() & ~0xFFFULL;
        const bool is_dkb =
            (base_tid == 0x040074A01BF12000ULL || base_tid == 0x040074A018F32000ULL);
        const bool enable_native_gs =
            env_native_gs != nullptr ? (env_native_gs[0] != '0') : !is_dkb;
        const bool allowed_native_stage =
            program == Maxwell::ShaderType::VertexB ||
            program == Maxwell::ShaderType::TessellationInit ||
            program == Maxwell::ShaderType::Tessellation ||
            (enable_native_gs && program == Maxwell::ShaderType::Geometry) ||
            program == Maxwell::ShaderType::Pixel || mesh_slot;
        if (!allowed_native_stage) {
            throw Shader::RuntimeError("Unsupported native graphics shader stage {}", static_cast<u32>(program));
        }
        static const bool native_draw_diag = std::getenv("EDEN_NATIVE_DRAW_DIAGNOSTICS") != nullptr;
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
    const u64 local_size{sph.LocalMemorySize()};
    const u64 crs_size{sph.common3.shader_local_memory_crs_size};
    const u64 max_allowed_local = static_cast<u64>((std::numeric_limits<u32>::max)()) - crs_size;
    const u64 clamped_local_size = std::min<u64>(local_size, max_allowed_local);
    local_memory_size = static_cast<u32>(clamped_local_size) + static_cast<u32>(crs_size);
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
                                       const std::function<bool(u64)>& on_native_key)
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
        InitializeNativeCode(0, on_native_key, false, 0, true);
        start_address = sizeof(sph);
    }
}

u32 ComputeEnvironment::ReadCbufValue(u32 cbuf_index, u32 cbuf_offset) {
    const auto& qmd{kepler_compute->launch_description};
    ASSERT(((qmd.const_buffer_enable_mask.Value() >> cbuf_index) & 1) != 0);
    const auto& cbuf{qmd.const_buffer_config[cbuf_index]};
    u32 value{};
    if (cbuf_offset < cbuf.size) {
        value = gpu_memory->Read<u32>(cbuf.Address() + cbuf_offset);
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
    if (bank >= qmd.const_buffer_config.size() ||
        ((qmd.const_buffer_enable_mask.Value() >> bank) & 1) == 0) {
        return std::nullopt;
    }
    const auto& cbuf{qmd.const_buffer_config[bank]};
    if (offset + sizeof(u32) > cbuf.size ||
        !gpu_memory->IsFullyMappedRange(cbuf.Address() + offset, sizeof(u32))) {
        return std::nullopt;
    }
    return gpu_memory->Read<u32>(cbuf.Address() + offset);
}

void FileEnvironment::Deserialize(std::ifstream& file) {
    u64 code_size{};
    u64 num_texture_types{};
    u64 num_texture_pixel_formats{};
    u64 num_cbuf_values{};
    u64 num_cbuf_replacement_values{};
    file.read(reinterpret_cast<char*>(&code_size), sizeof(code_size))
        .read(reinterpret_cast<char*>(&num_texture_types), sizeof(num_texture_types))
        .read(reinterpret_cast<char*>(&num_texture_pixel_formats),
              sizeof(num_texture_pixel_formats))
        .read(reinterpret_cast<char*>(&num_cbuf_values), sizeof(num_cbuf_values))
        .read(reinterpret_cast<char*>(&num_cbuf_replacement_values),
              sizeof(num_cbuf_replacement_values))
        .read(reinterpret_cast<char*>(&local_memory_size), sizeof(local_memory_size))
        .read(reinterpret_cast<char*>(&texture_bound), sizeof(texture_bound))
        .read(reinterpret_cast<char*>(&start_address), sizeof(start_address))
        .read(reinterpret_cast<char*>(&read_lowest), sizeof(read_lowest))
        .read(reinterpret_cast<char*>(&read_highest), sizeof(read_highest))
        .read(reinterpret_cast<char*>(&viewport_transform_state), sizeof(viewport_transform_state))
        .read(reinterpret_cast<char*>(&stage), sizeof(stage));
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
    native_program = is_native != 0;
    for (size_t i = 0; i < num_storage_pointers; ++i) {
        u64 key{};
        u8 val{};
        file.read(reinterpret_cast<char*>(&key), sizeof(key))
            .read(reinterpret_cast<char*>(&val), sizeof(val));
        storage_pointer_types.emplace(key, val);
    }
    is_proprietary_driver = native_program || texture_bound == 2;
}

void FileEnvironment::DeserializeMeshMetadata(std::ifstream& file) {
    file.read(reinterpret_cast<char*>(mesh_registers.data()),
              mesh_registers.size() * sizeof(u32))
        .read(reinterpret_cast<char*>(&mesh_primitive_header),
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
    if (native_program || !cbuf_replacements.empty() || !storage_pointer_types.empty()) {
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

std::optional<Shader::ReplaceConstant> FileEnvironment::GetReplaceConstBuffer(u32 bank,
                                                                              u32 offset) {
    const u64 key = (static_cast<u64>(bank) << 32) | static_cast<u64>(offset);
    auto it = cbuf_replacements.find(key);
    if (it == cbuf_replacements.end()) {
        return std::nullopt;
    }
    return it->second;
}

static void SerializePipelineImpl(std::span<const char> key,
                                  std::span<const GenericEnvironment* const> envs,
                                  const std::filesystem::path& filename, u32 cache_version,
                                  const std::array<char, 8>& magic_number,
                                  bool include_mesh_metadata) try {
    std::array<char, 65536> io_buf{};
    std::ofstream file;
    file.rdbuf()->pubsetbuf(io_buf.data(), static_cast<std::streamsize>(io_buf.size()));
    file.open(filename, std::ios::binary | std::ios::ate | std::ios::app);
    file.exceptions(std::ifstream::failbit);
    if (!file.is_open()) {
        LOG_ERROR(Common_Filesystem, "Failed to open pipeline cache file {}",
                  Common::FS::PathToUTF8String(filename));
        return;
    }
    if (file.tellp() == 0) {
        // Write header
        file.write(magic_number.data(), magic_number.size())
            .write(reinterpret_cast<const char*>(&cache_version), sizeof(cache_version));
    }
    if (!std::ranges::all_of(envs, &GenericEnvironment::CanBeSerialized)) {
        return;
    }
    const u32 num_envs{static_cast<u32>(envs.size())};
    file.write(reinterpret_cast<const char*>(&num_envs), sizeof(num_envs));
    for (const GenericEnvironment* const env : envs) {
        env->Serialize(file);
        if (include_mesh_metadata) {
            env->SerializeMeshMetadata(file);
        }
    }
    file.write(key.data(), key.size_bytes());

} catch (const std::ios_base::failure& e) {
    LOG_ERROR(Common_Filesystem, "{}", e.what());
    if (!Common::FS::RemoveFile(filename)) {
        LOG_ERROR(Common_Filesystem, "Failed to delete pipeline cache file {}",
                  Common::FS::PathToUTF8String(filename));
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
    Common::UniqueFunction<void, std::ifstream&, FileEnvironment> load_compute,
    Common::UniqueFunction<void, std::ifstream&, std::vector<FileEnvironment>> load_graphics) try {
    std::array<char, 65536> io_buf{};
    std::ifstream file;
    file.rdbuf()->pubsetbuf(io_buf.data(), static_cast<std::streamsize>(io_buf.size()));
    file.open(filename, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        return;
    }
    file.exceptions(std::ifstream::failbit);
    const auto end{file.tellg()};
    file.seekg(0, std::ios::beg);

    std::array<char, 8> magic_number;
    u32 cache_version;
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
    while (file.tellg() != end) {
        if (stop_loading.stop_requested()) {
            return;
        }
        u32 num_envs{};
        file.read(reinterpret_cast<char*>(&num_envs), sizeof(num_envs));
        if (num_envs == 0 || num_envs > Maxwell::MaxShaderProgram) {
            file.close();
            LOG_ERROR(Common_Filesystem, "Corrupt pipeline cache entry ({} shaders)", num_envs);
            if (!Common::FS::RemoveFile(filename)) {
                LOG_ERROR(Common_Filesystem,
                          "Corrupt pipeline cache file and failed to delete it in \"{}\"",
                          Common::FS::PathToUTF8String(filename));
            }
            return;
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
    }

} catch (const std::ios_base::failure& e) {
    LOG_ERROR(Common_Filesystem, "{}", e.what());
    if (!Common::FS::RemoveFile(filename)) {
        LOG_ERROR(Common_Filesystem, "Failed to delete pipeline cache file {}",
                  Common::FS::PathToUTF8String(filename));
    }
} catch (const std::length_error& e) {
    LOG_ERROR(Common_Filesystem, "Corrupt pipeline cache entry: {}", e.what());
    if (!Common::FS::RemoveFile(filename)) {
        LOG_ERROR(Common_Filesystem, "Failed to delete pipeline cache file {}",
                  Common::FS::PathToUTF8String(filename));
    }
} catch (const std::bad_alloc& e) {
    LOG_ERROR(Common_Filesystem, "Corrupt pipeline cache entry: {}", e.what());
    if (!Common::FS::RemoveFile(filename)) {
        LOG_ERROR(Common_Filesystem, "Failed to delete pipeline cache file {}",
                  Common::FS::PathToUTF8String(filename));
    }
}

void LoadPipelines(
    std::stop_token stop_loading, const std::filesystem::path& filename, u32 expected_cache_version,
    Common::UniqueFunction<void, std::ifstream&, FileEnvironment> load_compute,
    Common::UniqueFunction<void, std::ifstream&, std::vector<FileEnvironment>> load_graphics) {
    LoadPipelinesImpl(stop_loading, filename, expected_cache_version, MAGIC_NUMBER, false,
                      std::move(load_compute), std::move(load_graphics));
}

void LoadMeshPipelines(
    std::stop_token stop_loading, const std::filesystem::path& filename, u32 expected_cache_version,
    Common::UniqueFunction<void, std::ifstream&, std::vector<FileEnvironment>> load_graphics) {
    LoadPipelinesImpl(stop_loading, filename, expected_cache_version, MESH_MAGIC_NUMBER, true,
                      {}, std::move(load_graphics));
}

} // namespace VideoCommon
