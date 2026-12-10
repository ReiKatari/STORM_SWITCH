// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <utility>
#include <vector>
#include "common/container/unordered_map.h"

#include "common/common_types.h"
#include "shader_recompiler/exception.h"
#include "shader_recompiler/program_header.h"
#include "shader_recompiler/shader_info.h"
#include "shader_recompiler/stage.h"
#include "shader_recompiler/frontend/ir/value.h"

namespace Shader::IR {
class Inst;
}

namespace Shader {

struct CbufWordKey {
    u32 index;
    u32 offset;
    constexpr bool operator==(const CbufWordKey& o) const noexcept {
        return index == o.index && offset == o.offset;
    }
};

struct CbufWordKeyHash {
    constexpr size_t operator()(const CbufWordKey& k) const noexcept {
        return (size_t(k.index) << 32) ^ k.offset;
    }
};

struct HandleKey {
    u32 index, offset, shift_left;
    u32 sec_index, sec_offset, sec_shift_left;
    u32 count;
    bool has_secondary;
    u32 mask, sec_mask;
    constexpr bool operator==(const HandleKey& o) const noexcept {
        return std::tie(index, offset, shift_left, sec_index, sec_offset, sec_shift_left, count, has_secondary, mask, sec_mask)
            == std::tie(o.index, o.offset, o.shift_left, o.sec_index, o.sec_offset, o.sec_shift_left, o.count, o.has_secondary, o.mask, o.sec_mask);
    }
};
struct HandleKeyHash {
    constexpr size_t operator()(const HandleKey& k) const noexcept {
        size_t h = (size_t(k.index) << 32) ^ k.offset;
        h ^= (size_t(k.shift_left) << 1);
        h ^= (size_t(k.sec_index) << 33) ^ (size_t(k.sec_offset) << 2);
        h ^= (size_t(k.sec_shift_left) << 3);
        h ^= (size_t(k.count) << 7);
        h ^= (size_t(k.mask) << 11) ^ (size_t(k.sec_mask) << 13);
        return h ^ (k.has_secondary ? 0x9e3779b97f4a7c15ULL : 0ULL);
    }
};

struct ConstBufferAddr {
    u32 index;
    u32 offset;
    u32 shift_left;
    u32 secondary_index;
    u32 secondary_offset;
    u32 secondary_shift_left;
    IR::U32 dynamic_offset;
    u32 count;
    bool has_secondary;
    /// The dynamic offset is a constant buffer value shifted left, the same for the whole draw
    bool has_index_cbuf{};
    u32 index_cbuf_index{};
    u32 index_cbuf_offset{};
    u32 index_shift{};
    /// Applied after the shifts
    u32 mask = 0xffffffff;
    u32 secondary_mask = 0xffffffff;
};

struct EnvSnapshot {
    std::vector<std::pair<u32, TextureType>> texture_types;
    std::vector<std::pair<u32, TexturePixelFormat>> texture_pixel_formats;
    std::vector<std::pair<u64, u32>> cbuf_values;
    std::array<u32, 3> workgroup_size{};
    u32 local_memory_size{};
    u32 shared_memory_size{};
    u32 texture_bound{};
    u32 viewport_transform_state{1};
    bool cacheable{false};
};

class Environment {
public:
    virtual ~Environment() = default;

    [[nodiscard]] virtual u64 ReadInstruction(u32 address) = 0;

    [[nodiscard]] virtual u32 TranslateProgramAddress(u32 address) const { return address; }

    [[nodiscard]] virtual bool IsNativeProgram() const {
        return false;
    }

    [[nodiscard]] virtual bool IsCbufStorageBufferPointer(u32, u32) {
        return true;
    }

    [[nodiscard]] virtual bool IsCbufIndirectStorageBufferPointer(u32, u32, u32) {
        return true;
    }

    [[nodiscard]] virtual u32 ReadCbufValue(u32 cbuf_index, u32 cbuf_offset) = 0;

    [[nodiscard]] virtual TextureType ReadTextureType(u32 raw_handle) = 0;

    [[nodiscard]] virtual TexturePixelFormat ReadTexturePixelFormat(u32 raw_handle) = 0;

    [[nodiscard]] virtual bool IsTexturePixelFormatInteger(u32 raw_handle) = 0;

    [[nodiscard]] virtual u32 ReadViewportTransformState() = 0;

    [[nodiscard]] virtual u32 TextureBoundBuffer() const = 0;

    [[nodiscard]] virtual u32 LocalMemorySize() const = 0;

    [[nodiscard]] virtual u32 SharedMemorySize() const = 0;

    [[nodiscard]] virtual std::array<u32, 3> WorkgroupSize() const = 0;

    [[nodiscard]] virtual bool HasHLEMacroState() const = 0;

    [[nodiscard]] virtual std::optional<ReplaceConstant> GetReplaceConstBuffer(u32 bank,
                                                                               u32 offset) = 0;

    virtual void Dump(u64 pipeline_hash, u64 shader_hash) = 0;

    [[nodiscard]] virtual EnvSnapshot CaptureEnvSnapshot() const {
        return {};
    }

    [[nodiscard]] bool MatchesAndPopulate(const EnvSnapshot& snap) {
        if (!snap.cacheable || IsNativeProgram() || HasHLEMacroState()) {
            return false;
        }
        if (LocalMemorySize() != snap.local_memory_size ||
            SharedMemorySize() != snap.shared_memory_size ||
            TextureBoundBuffer() != snap.texture_bound ||
            WorkgroupSize() != snap.workgroup_size) {
            return false;
        }
        try {
            if (ReadViewportTransformState() != snap.viewport_transform_state) {
                return false;
            }
            for (const auto& [handle, expected] : snap.texture_types) {
                if (ReadTextureType(handle) != expected) {
                    return false;
                }
            }
            for (const auto& [handle, expected] : snap.texture_pixel_formats) {
                if (ReadTexturePixelFormat(handle) != expected) {
                    return false;
                }
            }
            for (const auto& [key, expected] : snap.cbuf_values) {
                const u32 bank = static_cast<u32>(key >> 32);
                const u32 offset = static_cast<u32>(key & 0xFFFFFFFFULL);
                if (ReadCbufValue(bank, offset) != expected) {
                    return false;
                }
            }
        } catch (const Exception&) {
            return false;
        }
        return true;
    }

    [[nodiscard]] const ProgramHeader& SPH() const noexcept {
        return sph;
    }

    [[nodiscard]] const std::array<u32, 8>& GpPassthroughMask() const noexcept {
        return gp_passthrough_mask;
    }

    [[nodiscard]] Stage ShaderStage() const noexcept {
        return stage;
    }

    [[nodiscard]] u32 StartAddress() const noexcept {
        return start_address;
    }

    [[nodiscard]] bool IsProprietaryDriver() const noexcept {
        return is_proprietary_driver;
    }

    [[nodiscard]] const std::array<u32, 3>& MeshRegisters() const noexcept {
        return mesh_registers;
    }

    [[nodiscard]] const ProgramHeader& MeshPrimitiveHeader() const noexcept {
        return mesh_primitive_header;
    }

protected:
    ProgramHeader sph{};
    std::array<u32, 8> gp_passthrough_mask{};
    std::array<u32, 3> mesh_registers{};
    ProgramHeader mesh_primitive_header{};
    Stage stage{};
    u32 start_address{};
    bool is_proprietary_driver{};
public:
    ::Common::unordered_map<CbufWordKey, u32, CbufWordKeyHash> cbuf_word_cache;
    ::Common::unordered_map<HandleKey,  u32, HandleKeyHash> handle_cache;
    ::Common::unordered_map<const IR::Inst*, ConstBufferAddr> track_cache;
};

} // namespace Shader
