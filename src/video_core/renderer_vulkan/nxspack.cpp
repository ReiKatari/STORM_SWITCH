// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <cstring>
#include <fstream>
#include <unordered_set>
#include <vector>

#include <fmt/format.h>

#include "common/cityhash.h"
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "shader_recompiler/frontend/maxwell/control_flow.h"
#include "video_core/engines/maxwell_3d.h"
#include "video_core/renderer_vulkan/nxspack.h"
#include "video_core/renderer_vulkan/vk_pipeline_cache.h"
#include "video_core/shader_environment.h"

namespace Vulkan::Nxspack {
namespace {

constexpr std::array<char, 8> NXSPACK_MAGIC{'N', 'X', 'S', 'P', 'A', 'C', 'K', '1'};
constexpr u32 NXSPACK_FORMAT_VERSION = 1;
constexpr std::array<char, 8> SHADER_CACHE_MAGIC{'y', 'u', 'z', 'u', 'c', 'a', 'c', 'h'};

#pragma pack(push, 1)
struct NxspackHeader {
    std::array<char, 8> magic;
    u32 version;
    u32 reserved;
    u64 title_id;
    u64 payload_size;
    u32 crc32;
    u32 reserved2;
};
#pragma pack(pop)
static_assert(sizeof(NxspackHeader) == 40);

u32 ComputeCrc32(const u8* data, std::size_t len) {
    u32 crc = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            const u32 mask = static_cast<u32>(-(static_cast<s32>(crc & 1u)));
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

struct ParsedCache {
    bool valid{false};
    u32 cache_version{0};
    std::vector<std::vector<u8>> entries;
    std::string error;
};

ParsedCache ParseVulkanBinBytes(const std::vector<u8>& bytes) {
    ParsedCache out;
    if (bytes.size() < 12) {
        out.error = "Shader cache file is too small or empty.";
        return out;
    }
    if (std::memcmp(bytes.data(), SHADER_CACHE_MAGIC.data(), SHADER_CACHE_MAGIC.size()) != 0) {
        out.error = "Invalid shader cache header magic.";
        return out;
    }
    std::memcpy(&out.cache_version, bytes.data() + 8, sizeof(out.cache_version));

    // Write temporary in-memory slice via temp file or parse directly with ifstream?
    // FileEnvironment::Deserialize takes std::ifstream&, so parse through a short-lived temp path
    // in the shader cache directory cleanly if bytes exist.
    const auto temp_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::ShaderDir);
    (void)Common::FS::CreateDir(temp_dir);
    const auto tmp_path = temp_dir / fmt::format("nxspack_parse_{}.tmp", ComputeCrc32(bytes.data(), bytes.size()));
    {
        std::ofstream tmp(tmp_path, std::ios::binary | std::ios::trunc);
        if (!tmp.is_open()) {
            out.error = "Unable to allocate temporary parse buffer.";
            return out;
        }
        tmp.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }

    try {
        std::ifstream file(tmp_path, std::ios::binary | std::ios::ate);
        const auto end = file.tellg();
        file.seekg(12, std::ios::beg);
        file.exceptions(std::ifstream::failbit);

        while (file.tellg() < end) {
            const std::streamoff entry_start = file.tellg();
            u32 num_envs{};
            file.read(reinterpret_cast<char*>(&num_envs), sizeof(num_envs));
            if (num_envs == 0 || num_envs > Tegra::Engines::Maxwell3D::Regs::MaxShaderProgram) {
                throw std::runtime_error("Corrupt shader entry count");
            }
            bool is_compute = false;
            for (u32 i = 0; i < num_envs; ++i) {
                VideoCommon::FileEnvironment env;
                env.Deserialize(file);
                if (i == 0 && env.ShaderStage() == Shader::Stage::Compute) {
                    is_compute = true;
                }
            }
            const std::size_t key_size = is_compute ? sizeof(ComputePipelineCacheKey)
                                                    : sizeof(GraphicsPipelineCacheKey);
            file.seekg(static_cast<std::streamoff>(key_size), std::ios::cur);
            const std::streamoff entry_end = file.tellg();
            if (entry_end > end || entry_end <= entry_start) {
                throw std::runtime_error("Truncated shader cache entry");
            }
            const std::size_t slice_len = static_cast<std::size_t>(entry_end - entry_start);
            std::vector<u8> entry(slice_len);
            std::memcpy(entry.data(), bytes.data() + static_cast<std::size_t>(entry_start), slice_len);
            out.entries.push_back(std::move(entry));
        }
        out.valid = true;
    } catch (const std::exception& e) {
        out.entries.clear();
        out.valid = false;
        out.error = e.what();
    }
    Common::FS::RemoveFile(tmp_path);
    return out;
}

} // namespace

std::filesystem::path GetTitleVulkanCachePath(u64 title_id) {
    const auto shader_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::ShaderDir);
    return shader_dir / fmt::format("{:016x}", title_id) / "vulkan.bin";
}

TransferResult ExportNxspack(u64 title_id, const std::filesystem::path& out_path) {
    if (title_id == 0) {
        return {false, 0, 0, "Invalid title ID."};
    }
    const auto cache_path = GetTitleVulkanCachePath(title_id);
    std::ifstream in(cache_path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        return {false, 0, 0, "No transferable Vulkan shader cache found for this game yet."};
    }
    const auto file_size = static_cast<std::size_t>(in.tellg());
    in.seekg(0, std::ios::beg);
    if (file_size < 12) {
        return {false, 0, 0, "Local Vulkan shader cache is empty or truncated."};
    }
    std::vector<u8> payload(file_size);
    in.read(reinterpret_cast<char*>(payload.data()), static_cast<std::streamsize>(file_size));
    if (!in) {
        return {false, 0, 0, "Failed to read local Vulkan shader cache."};
    }
    const auto parsed = ParseVulkanBinBytes(payload);
    if (!parsed.valid) {
        return {false, 0, 0, parsed.error.empty() ? "Corrupted shader cache." : parsed.error};
    }

    NxspackHeader hdr{};
    hdr.magic = NXSPACK_MAGIC;
    hdr.version = NXSPACK_FORMAT_VERSION;
    hdr.title_id = title_id;
    hdr.payload_size = static_cast<u64>(payload.size());
    hdr.crc32 = ComputeCrc32(payload.data(), payload.size());

    std::ofstream out(out_path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return {false, 0, 0, "Failed to create output .nxspack file."};
    }
    out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    out.write(reinterpret_cast<const char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
    out.flush();
    if (!out) {
        return {false, 0, 0, "Failed to write .nxspack payload."};
    }
    return {true, parsed.entries.size(), 0,
            fmt::format("Exported {} portable shader entries.", parsed.entries.size())};
}

TransferResult ImportNxspack(u64 title_id, const std::filesystem::path& in_path, bool merge) {
    if (title_id == 0) {
        return {false, 0, 0, "Invalid title ID."};
    }
    std::ifstream in(in_path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        return {false, 0, 0, "Cannot open .nxspack file."};
    }
    const auto total_size = static_cast<std::size_t>(in.tellg());
    in.seekg(0, std::ios::beg);
    if (total_size < sizeof(NxspackHeader) + 12) {
        return {false, 0, 0, "File is too small to be a valid .nxspack package."};
    }
    NxspackHeader hdr{};
    in.read(reinterpret_cast<char*>(&hdr), sizeof(hdr));
    if (hdr.magic != NXSPACK_MAGIC || hdr.version != NXSPACK_FORMAT_VERSION) {
        return {false, 0, 0, "Invalid .nxspack file signature or unsupported version."};
    }
    if (hdr.title_id != 0 && hdr.title_id != title_id) {
        return {false, 0, 0,
                fmt::format("Shader pack belongs to Title ID {:016X}, not {:016X}.", hdr.title_id,
                            title_id)};
    }
    if (hdr.payload_size != total_size - sizeof(NxspackHeader)) {
        return {false, 0, 0, "Truncated or malformed .nxspack payload size."};
    }
    std::vector<u8> incoming_bytes(static_cast<std::size_t>(hdr.payload_size));
    in.read(reinterpret_cast<char*>(incoming_bytes.data()),
            static_cast<std::streamsize>(incoming_bytes.size()));
    if (!in) {
        return {false, 0, 0, "Failed to read .nxspack payload."};
    }
    if (ComputeCrc32(incoming_bytes.data(), incoming_bytes.size()) != hdr.crc32) {
        return {false, 0, 0, "CRC32 checksum mismatch in .nxspack package."};
    }
    const auto incoming = ParseVulkanBinBytes(incoming_bytes);
    if (!incoming.valid) {
        return {false, 0, 0,
                incoming.error.empty() ? "Invalid shader payload inside .nxspack." : incoming.error};
    }

    const auto shader_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::ShaderDir);
    const auto base_dir = shader_dir / fmt::format("{:016x}", title_id);
    if (!Common::FS::CreateDir(shader_dir) || !Common::FS::CreateDir(base_dir)) {
        return {false, 0, 0, "Failed to create title shader cache directory."};
    }
    const auto dst_cache = base_dir / "vulkan.bin";
    const auto driver_cache = base_dir / "vulkan_pipelines.bin";

    std::size_t imported = 0;
    std::size_t skipped = 0;

    if (merge && std::filesystem::exists(dst_cache)) {
        std::ifstream existing_in(dst_cache, std::ios::binary | std::ios::ate);
        const auto existing_size = static_cast<std::size_t>(existing_in.tellg());
        existing_in.seekg(0, std::ios::beg);
        std::vector<u8> existing_bytes(existing_size);
        if (existing_size > 0) {
            existing_in.read(reinterpret_cast<char*>(existing_bytes.data()),
                             static_cast<std::streamsize>(existing_size));
        }
        existing_in.close();
        const auto existing = ParseVulkanBinBytes(existing_bytes);
        if (existing.valid && existing.cache_version == incoming.cache_version) {
            std::unordered_set<u64> seen;
            seen.reserve(existing.entries.size() + incoming.entries.size());
            std::vector<const std::vector<u8>*> merged;
            merged.reserve(existing.entries.size() + incoming.entries.size());
            for (const auto& entry : existing.entries) {
                const u64 h = Common::CityHash64(reinterpret_cast<const char*>(entry.data()), entry.size());
                if (seen.insert(h).second) {
                    merged.push_back(&entry);
                }
            }
            for (const auto& entry : incoming.entries) {
                const u64 h = Common::CityHash64(reinterpret_cast<const char*>(entry.data()), entry.size());
                if (seen.insert(h).second) {
                    merged.push_back(&entry);
                    ++imported;
                } else {
                    ++skipped;
                }
            }
            std::ofstream out(dst_cache, std::ios::binary | std::ios::trunc);
            if (!out.is_open()) {
                return {false, 0, 0, "Failed to write merged vulkan.bin."};
            }
            out.write(SHADER_CACHE_MAGIC.data(), SHADER_CACHE_MAGIC.size());
            out.write(reinterpret_cast<const char*>(&incoming.cache_version),
                      sizeof(incoming.cache_version));
            for (const auto* entry : merged) {
                out.write(reinterpret_cast<const char*>(entry->data()),
                          static_cast<std::streamsize>(entry->size()));
            }
            Common::FS::RemoveFile(driver_cache);
            LOG_INFO(Render_Vulkan, "Merged .nxspack for {:016x}: +{} new, {} duplicates skipped",
                     title_id, imported, skipped);
            return {true, imported, skipped,
                    fmt::format("Merged {} new shaders ({} duplicates skipped).", imported, skipped)};
        }
    }

    std::ofstream out(dst_cache, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return {false, 0, 0, "Failed to write vulkan.bin."};
    }
    out.write(reinterpret_cast<const char*>(incoming_bytes.data()),
              static_cast<std::streamsize>(incoming_bytes.size()));
    Common::FS::RemoveFile(driver_cache);
    imported = incoming.entries.size();
    LOG_INFO(Render_Vulkan, "Imported .nxspack for {:016x}: {} shaders", title_id, imported);
    return {true, imported, 0, fmt::format("Imported {} portable shaders.", imported)};
}

} // namespace Vulkan::Nxspack
