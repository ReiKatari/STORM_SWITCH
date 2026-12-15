// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <cstring>
#include <fstream>
#include <functional>
#include <istream>
#include <streambuf>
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

struct SpanInputStreamBuf final : public std::streambuf {
    SpanInputStreamBuf(const u8* begin, std::size_t size) {
        char* const ptr = const_cast<char*>(reinterpret_cast<const char*>(begin));
        setg(ptr, ptr, ptr + size);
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

bool WriteFileAtomically(const std::filesystem::path& target_path,
                         const std::function<bool(std::ofstream&)>& write_fn) {
    std::filesystem::path temp_path = target_path;
    temp_path += ".tmp";
    {
        std::ofstream out(temp_path, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            return false;
        }
        if (!write_fn(out)) {
            out.close();
            Common::FS::RemoveFile(temp_path);
            return false;
        }
        out.flush();
        if (!out) {
            out.close();
            Common::FS::RemoveFile(temp_path);
            return false;
        }
    }
    std::error_code ec;
    std::filesystem::rename(temp_path, target_path, ec);
    if (ec) {
        Common::FS::RemoveFile(target_path);
        ec.clear();
        std::filesystem::rename(temp_path, target_path, ec);
    }
    if (ec) {
        Common::FS::RemoveFile(temp_path);
        return false;
    }
    return true;
}

struct ParsedCache {
    bool valid{false};
    bool truncated_tail{false};
    u32 cache_version{0};
    std::size_t valid_byte_end{0};
    std::vector<std::vector<u8>> entries;
    std::string error;
};

ParsedCache ParseVulkanBinBytes(const std::vector<u8>& bytes, bool allow_partial_tail) {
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
    out.valid_byte_end = 12;

    try {
        SpanInputStreamBuf mem_buf(bytes.data(), bytes.size());
        std::istream file(&mem_buf);
        const auto end = static_cast<std::streamoff>(bytes.size());
        file.seekg(12, std::ios::beg);
        file.exceptions(std::istream::failbit | std::istream::badbit);

        while (file.tellg() < end) {
            const std::streamoff entry_start = file.tellg();
            if (end - entry_start < static_cast<std::streamoff>(sizeof(u32))) {
                throw std::runtime_error("Truncated shader cache tail");
            }
            u32 first_word{};
            file.read(reinterpret_cast<char*>(&first_word), sizeof(first_word));
            if (first_word == VideoCommon::PIPELINE_RECORD_MAGIC) {
                if (end - entry_start < 12) {
                    throw std::runtime_error("Truncated framed shader cache header");
                }
                u32 payload_size{};
                u32 payload_crc32{};
                file.read(reinterpret_cast<char*>(&payload_size), sizeof(payload_size));
                file.read(reinterpret_cast<char*>(&payload_crc32), sizeof(payload_crc32));
                const std::streamoff payload_start = file.tellg();
                if (payload_size < sizeof(u32) || payload_size > 32U * 1024U * 1024U ||
                    payload_start + static_cast<std::streamoff>(payload_size) > end) {
                    throw std::runtime_error("Truncated framed shader cache entry");
                }
                const u32 actual_crc = VideoCommon::ComputePipelineRecordCrc32(
                    bytes.data() + static_cast<std::size_t>(payload_start), payload_size);
                if (actual_crc != payload_crc32) {
                    throw std::runtime_error("Corrupt framed shader cache entry CRC32");
                }
                file.seekg(static_cast<std::streamoff>(payload_size), std::ios::cur);
            } else {
                const u32 num_envs = first_word;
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
                if (file.tellg() + static_cast<std::streamoff>(key_size) > end) {
                    throw std::runtime_error("Truncated shader cache key");
                }
                file.seekg(static_cast<std::streamoff>(key_size), std::ios::cur);
            }
            const std::streamoff entry_end = file.tellg();
            if (entry_end > end || entry_end <= entry_start) {
                throw std::runtime_error("Truncated shader cache entry");
            }
            const std::size_t slice_len = static_cast<std::size_t>(entry_end - entry_start);
            std::vector<u8> entry(slice_len);
            std::memcpy(entry.data(), bytes.data() + static_cast<std::size_t>(entry_start), slice_len);
            out.entries.push_back(std::move(entry));
            out.valid_byte_end = static_cast<std::size_t>(entry_end);
        }
        out.valid = true;
    } catch (const std::exception& e) {
        if (allow_partial_tail && !out.entries.empty()) {
            out.valid = true;
            out.truncated_tail = true;
            out.error = e.what();
            LOG_WARNING(Render_Vulkan,
                        "Skipped truncated/corrupt shader cache tail after {} valid entries ({})",
                        out.entries.size(), e.what());
        } else {
            out.entries.clear();
            out.valid = false;
            out.error = e.what();
        }
    }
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
    VideoCommon::ClosePipelineCacheFile(cache_path);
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
    const auto parsed = ParseVulkanBinBytes(payload, /*allow_partial_tail=*/true);
    if (!parsed.valid) {
        return {false, 0, 0, parsed.error.empty() ? "Corrupted shader cache." : parsed.error};
    }
    if (parsed.truncated_tail && parsed.valid_byte_end <= payload.size()) {
        payload.resize(parsed.valid_byte_end);
    }

    NxspackHeader hdr{};
    hdr.magic = NXSPACK_MAGIC;
    hdr.version = NXSPACK_FORMAT_VERSION;
    hdr.title_id = title_id;
    hdr.payload_size = static_cast<u64>(payload.size());
    hdr.crc32 = ComputeCrc32(payload.data(), payload.size());

    const bool wrote = WriteFileAtomically(out_path, [&](std::ofstream& out) {
        out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
        out.write(reinterpret_cast<const char*>(payload.data()),
                  static_cast<std::streamsize>(payload.size()));
        return static_cast<bool>(out);
    });
    if (!wrote) {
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
    const auto incoming = ParseVulkanBinBytes(incoming_bytes, /*allow_partial_tail=*/false);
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
    VideoCommon::ClosePipelineCacheFile(dst_cache);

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
        const auto existing = ParseVulkanBinBytes(existing_bytes, /*allow_partial_tail=*/true);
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
            const bool wrote = WriteFileAtomically(dst_cache, [&](std::ofstream& out) {
                out.write(SHADER_CACHE_MAGIC.data(), SHADER_CACHE_MAGIC.size());
                out.write(reinterpret_cast<const char*>(&incoming.cache_version),
                          sizeof(incoming.cache_version));
                for (const auto* entry : merged) {
                    out.write(reinterpret_cast<const char*>(entry->data()),
                              static_cast<std::streamsize>(entry->size()));
                }
                return static_cast<bool>(out);
            });
            if (!wrote) {
                return {false, 0, 0, "Failed to write merged vulkan.bin."};
            }
            Common::FS::RemoveFile(driver_cache);
            LOG_INFO(Render_Vulkan, "Merged .nxspack for {:016x}: +{} new, {} duplicates skipped",
                     title_id, imported, skipped);
            return {true, imported, skipped,
                    fmt::format("Merged {} new shaders ({} duplicates skipped).", imported, skipped)};
        }
    }

    const bool wrote = WriteFileAtomically(dst_cache, [&](std::ofstream& out) {
        out.write(reinterpret_cast<const char*>(incoming_bytes.data()),
                  static_cast<std::streamsize>(incoming_bytes.size()));
        return static_cast<bool>(out);
    });
    if (!wrote) {
        return {false, 0, 0, "Failed to write vulkan.bin."};
    }
    Common::FS::RemoveFile(driver_cache);
    imported = incoming.entries.size();
    LOG_INFO(Render_Vulkan, "Imported .nxspack for {:016x}: {} shaders", title_id, imported);
    return {true, imported, 0, fmt::format("Imported {} portable shaders.", imported)};
}

} // namespace Vulkan::Nxspack
