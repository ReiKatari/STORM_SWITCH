// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/save_state_delta.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <mutex>
#include <thread>
#include <fmt/format.h>
#include <zstd.h>

#include "common/cityhash.h"
#include "common/memory_detect.h"
#include "common/settings.h"

namespace Core {
namespace {

struct BaselineState {
    u64 title_id{};
    u64 hash{};
    std::vector<u8> raw;
};

std::mutex g_baseline_mutex;
BaselineState g_baseline{};

std::filesystem::path BasePathForState(const std::filesystem::path& state_path, u64 title_id,
                                       u64 hash) {
    return state_path.parent_path() / fmt::format("base_{:016x}_{:016x}.sesb", title_id, hash);
}

void PruneOldKeyframes(const std::filesystem::path& dir, u64 title_id, size_t keep_newest = 4U) {
    std::error_code ec;
    const std::string prefix = fmt::format("base_{:016x}_", title_id);
    struct Entry {
        std::filesystem::path path;
        std::filesystem::file_time_type mtime;
    };
    std::vector<Entry> items;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        if (ec || !e.is_regular_file(ec)) {
            continue;
        }
        const std::string name = e.path().filename().string();
        if (name.starts_with(prefix) && e.path().extension() == ".sesb") {
            items.push_back(Entry{e.path(), e.last_write_time(ec)});
        }
    }
    if (items.size() <= keep_newest) {
        return;
    }
    std::sort(items.begin(), items.end(),
              [](const Entry& a, const Entry& b) { return a.mtime > b.mtime; });
    for (size_t i = keep_newest; i < items.size(); ++i) {
        std::filesystem::remove(items[i].path, ec);
    }
}

void XorBuffers(std::span<const u8> a, std::span<const u8> b, std::vector<u8>& out) {
    const size_t n = a.size();
    out.resize(n);
    const size_t words = n / 8U;
    for (size_t i = 0; i < words; ++i) {
        u64 wa{}, wb{};
        std::memcpy(&wa, a.data() + i * 8U, 8U);
        std::memcpy(&wb, b.data() + i * 8U, 8U);
        const u64 xr = wa ^ wb;
        std::memcpy(out.data() + i * 8U, &xr, 8U);
    }
    for (size_t i = words * 8U; i < n; ++i) {
        out[i] = static_cast<u8>(a[i] ^ b[i]);
    }
}

bool ZstdCompressMT(std::span<const u8> src, std::vector<u8>& dst) {
    ZSTD_CCtx* cctx = ZSTD_createCCtx();
    if (!cctx) {
        return false;
    }
    const int workers = std::clamp<int>(static_cast<int>(std::thread::hardware_concurrency() / 2), 1, 4);
    (void)ZSTD_CCtx_setParameter(cctx, ZSTD_c_compressionLevel, 3);
    (void)ZSTD_CCtx_setParameter(cctx, ZSTD_c_nbWorkers, workers);
    dst.resize(ZSTD_compressBound(src.size()));
    const size_t res = ZSTD_compress2(cctx, dst.data(), dst.size(), src.data(), src.size());
    ZSTD_freeCCtx(cctx);
    if (ZSTD_isError(res)) {
        dst.clear();
        return false;
    }
    dst.resize(res);
    return true;
}

bool ZstdDecompress(std::span<const u8> src, size_t expected_size, std::vector<u8>& dst) {
    dst.resize(expected_size);
    const size_t res = ZSTD_decompress(dst.data(), dst.size(), src.data(), src.size());
    if (ZSTD_isError(res) || res != expected_size) {
        dst.clear();
        return false;
    }
    return true;
}

void SaveBaseKeyframeFile(const std::filesystem::path& base_path, u64 hash,
                          std::span<const u8> raw) {
    std::vector<u8> comp;
    if (!ZstdCompressMT(raw, comp)) {
        return;
    }
    auto tmp = base_path;
    tmp += ".tmp";
    std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        return;
    }
    const u64 raw_sz = raw.size();
    ofs.write(reinterpret_cast<const char*>(&hash), sizeof(hash));
    ofs.write(reinterpret_cast<const char*>(&raw_sz), sizeof(raw_sz));
    ofs.write(reinterpret_cast<const char*>(comp.data()), static_cast<std::streamsize>(comp.size()));
    ofs.flush();
    ofs.close();
    std::error_code ec;
    std::filesystem::rename(tmp, base_path, ec);
    if (ec) {
        std::filesystem::remove(base_path, ec);
        ec.clear();
        std::filesystem::rename(tmp, base_path, ec);
    }
}

bool LoadBaseKeyframeFile(const std::filesystem::path& base_path, u64 expected_hash,
                          size_t expected_size, std::vector<u8>& out_raw) {
    std::ifstream ifs(base_path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) {
        return false;
    }
    const auto total = ifs.tellg();
    if (total <= 16) {
        return false;
    }
    ifs.seekg(0, std::ios::beg);
    u64 hash = 0;
    u64 raw_sz = 0;
    ifs.read(reinterpret_cast<char*>(&hash), sizeof(hash));
    ifs.read(reinterpret_cast<char*>(&raw_sz), sizeof(raw_sz));
    if (!ifs || hash != expected_hash || raw_sz != expected_size) {
        return false;
    }
    std::vector<u8> comp(static_cast<size_t>(total) - 16U);
    ifs.read(reinterpret_cast<char*>(comp.data()), static_cast<std::streamsize>(comp.size()));
    return ifs && ZstdDecompress(comp, expected_size, out_raw);
}

} // namespace

bool SaveStateDelta::Encode(u64 title_id, const std::filesystem::path& state_path,
                            std::span<const u8> raw_payload, std::vector<u8>& out_compressed,
                            bool& out_is_delta, u64& out_base_hash) {
    out_is_delta = false;
    out_base_hash = 0;
    const u64 new_hash = Common::CityHash64(reinterpret_cast<const char*>(raw_payload.data()),
                                            raw_payload.size());
    const u64 host_ram = Common::GetMemInfo().TotalPhysicalMemory;
    const bool allow_delta = Settings::values.use_delta_save_states.GetValue() &&
                             (host_ram == 0 || host_ram > (4608ULL * 1024ULL * 1024ULL) ||
                              raw_payload.size() <= (128ULL << 20));
    std::vector<u8> xor_buf;
    u64 base_hash = 0;
    bool use_delta = false;
    if (allow_delta) {
        std::scoped_lock lock{g_baseline_mutex};
        if (g_baseline.title_id == title_id && g_baseline.raw.size() == raw_payload.size()) {
            XorBuffers(raw_payload, g_baseline.raw, xor_buf);
            base_hash = g_baseline.hash;
            use_delta = true;
        }
    }
    if (use_delta && ZstdCompressMT(xor_buf, out_compressed)) {
        out_is_delta = true;
        out_base_hash = base_hash;
        return true;
    }
    if (!ZstdCompressMT(raw_payload, out_compressed)) {
        return false;
    }
    if (allow_delta) {
        std::scoped_lock lock{g_baseline_mutex};
        g_baseline.title_id = title_id;
        g_baseline.hash = new_hash;
        g_baseline.raw.assign(raw_payload.begin(), raw_payload.end());
        SaveBaseKeyframeFile(BasePathForState(state_path, title_id, new_hash), new_hash,
                             raw_payload);
        PruneOldKeyframes(state_path.parent_path(), title_id, 4U);
    }
    return true;
}

bool SaveStateDelta::Decode(u64 title_id, const std::filesystem::path& state_path,
                            std::span<const u8> compressed, size_t expected_raw_size,
                            bool is_delta, u64 expected_base_hash, std::vector<u8>& out_raw) {
    if (!is_delta) {
        return ZstdDecompress(compressed, expected_raw_size, out_raw);
    }
    std::vector<u8> xor_buf;
    if (!ZstdDecompress(compressed, expected_raw_size, xor_buf)) {
        return false;
    }
    std::vector<u8> base_raw;
    bool have_base = false;
    {
        std::scoped_lock lock{g_baseline_mutex};
        if (g_baseline.title_id == title_id && g_baseline.hash == expected_base_hash &&
            g_baseline.raw.size() == expected_raw_size) {
            base_raw = g_baseline.raw;
            have_base = true;
        }
    }
    if (!have_base) {
        if (!LoadBaseKeyframeFile(BasePathForState(state_path, title_id, expected_base_hash),
                                  expected_base_hash, expected_raw_size, base_raw)) {
            return false;
        }
        std::scoped_lock lock{g_baseline_mutex};
        g_baseline.title_id = title_id;
        g_baseline.hash = expected_base_hash;
        g_baseline.raw = base_raw;
    }
    XorBuffers(xor_buf, base_raw, out_raw);
    return true;
}

void SaveStateDelta::ClearBaseline(u64 title_id) noexcept {
    std::scoped_lock lock{g_baseline_mutex};
    if (title_id == 0 || g_baseline.title_id == title_id) {
        g_baseline.title_id = 0;
        g_baseline.hash = 0;
        g_baseline.raw.clear();
        g_baseline.raw.shrink_to_fit();
    }
}

} // namespace Core
