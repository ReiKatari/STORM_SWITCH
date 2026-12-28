// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include "common/common_types.h"
#include "common/fs/fs_paths.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "fmt/format.h"

namespace VideoCommon {

/// Lightweight, hot-reloadable HD texture pack index.
/// Scans `<load>/<TITLE_ID_HEX>/textures/` for replacement files named `<hash16>.(dds|raw|png)`.
class CustomTexturePackIndex {
public:
    static CustomTexturePackIndex& Instance() noexcept {
        static CustomTexturePackIndex instance;
        return instance;
    }

    size_t HotReload(u64 title_id) {
        std::unordered_map<u64, std::filesystem::path> scanned;
        if (title_id != 0) {
            const auto load_dir = Common::FS::GetStormPath(Common::FS::StormPath::LoadDir);
            const auto tex_dir = load_dir / fmt::format("{:016X}", title_id) / "textures";
            std::error_code ec;
            if (!load_dir.empty() && std::filesystem::is_directory(tex_dir, ec)) {
                for (const auto& entry : std::filesystem::directory_iterator(tex_dir, ec)) {
                    if (!entry.is_regular_file(ec)) {
                        continue;
                    }
                    const auto ext = entry.path().extension().string();
                    if (ext != ".dds" && ext != ".DDS" && ext != ".raw" && ext != ".RAW" &&
                        ext != ".png" && ext != ".PNG") {
                        continue;
                    }
                    const std::string stem = entry.path().stem().string();
                    if (stem.size() != 16) {
                        continue;
                    }
                    try {
                        size_t parsed = 0;
                        const u64 hash = std::stoull(stem, &parsed, 16);
                        if (parsed == 16) {
                            scanned[hash] = entry.path();
                        }
                    } catch (const std::exception& e) {
                        LOG_DEBUG(Render_Vulkan, "Skipping non-hex custom texture '{}': {}", stem, e.what());
                    }
                }
            }
        }
        const size_t count = scanned.size();
        {
            std::scoped_lock lk{mutex};
            active_title_id = title_id;
            entries = std::move(scanned);
        }
        generation.fetch_add(1, std::memory_order_release);
        indexed_count.store(count, std::memory_order_release);
        return count;
    }

    [[nodiscard]] bool HasReplacement(u64 hash) const {
        if (indexed_count.load(std::memory_order_acquire) == 0) {
            return false;
        }
        std::scoped_lock lk{mutex};
        return entries.contains(hash);
    }

    [[nodiscard]] std::filesystem::path FindReplacement(u64 hash) const {
        if (indexed_count.load(std::memory_order_acquire) == 0) {
            return {};
        }
        std::scoped_lock lk{mutex};
        if (auto it = entries.find(hash); it != entries.end()) {
            return it->second;
        }
        return {};
    }

    [[nodiscard]] u64 Generation() const noexcept {
        return generation.load(std::memory_order_acquire);
    }

    [[nodiscard]] size_t Count() const noexcept {
        return indexed_count.load(std::memory_order_acquire);
    }

private:
    mutable std::mutex mutex;
    u64 active_title_id{0};
    std::unordered_map<u64, std::filesystem::path> entries;
    std::atomic<u64> generation{0};
    std::atomic<size_t> indexed_count{0};
};

} // namespace VideoCommon
