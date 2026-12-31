// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/bug_bundle_exporter.h"

#include <algorithm>
#include <deque>
#include <fstream>
#include <regex>
#include <system_error>

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/settings.h"
#include "core/perf_bottleneck.h"

namespace Core {

std::string BugBundleExporter::SanitizeText(std::string_view raw) {
    std::string s(raw);
    static const std::regex kGhToken(R"((?:ghp|gho|github_pat)_[A-Za-z0-9_]{16,})");
    static const std::regex kBearer(R"((?:Bearer|Authorization:\s*Bearer)\s+[A-Za-z0-9._\-+/=]{8,})",
                                    std::regex::ECMAScript | std::regex::icase);
    static const std::regex kPinQuery(R"(([?&](?:pin|token|code)=)[^&\s"']+)",
                                      std::regex::ECMAScript | std::regex::icase);
    static const std::regex kWinUsers(R"([A-Za-z]:[\\/]+Users[\\/]+[^\\/\s"']+)");
    static const std::regex kWinDrivePath(R"([A-Za-z]:[\\/]+(?:[^\\/\s"']+[\\/]+)+)");
    static const std::regex kUncPath(R"(\\\\[A-Za-z0-9._-]+\\[^\\/\s"']+(?:\\[^\\/\s"']+)*)");
    static const std::regex kUnixHome(R"(/home/[^/\s"']+)");
    static const std::regex kAndroidStorage(R"(/storage/emulated/\d+)");
    static const std::regex kKeyFiles(R"((?:prod|title)\.keys[^\r\n]*)",
                                      std::regex::ECMAScript | std::regex::icase);
    static const std::regex kHexKeys(R"(\b[0-9A-Fa-f]{32,}\b)");
    static const std::regex kIpv4(R"(\b(?:\d{1,3}\.){3}\d{1,3}\b)");

    s = std::regex_replace(s, kGhToken, "[REDACTED_TOKEN]");
    s = std::regex_replace(s, kBearer, "[REDACTED_AUTH]");
    s = std::regex_replace(s, kPinQuery, "$1[REDACTED]");
    s = std::regex_replace(s, kWinUsers, "<USER_DIR>");
    s = std::regex_replace(s, kWinDrivePath, "<LOCAL_PATH>/");
    s = std::regex_replace(s, kUncPath, "<UNC_PATH>");
    s = std::regex_replace(s, kUnixHome, "<HOME_DIR>");
    s = std::regex_replace(s, kAndroidStorage, "<ANDROID_STORAGE>");
    s = std::regex_replace(s, kKeyFiles, "[REDACTED_KEY_FILE]");
    s = std::regex_replace(s, kHexKeys, "[REDACTED_HEX]");
    s = std::regex_replace(s, kIpv4, "<IP>");
    return s;
}

bool BugBundleExporter::ExportBugBundle(const BugBundleInput& input,
                                        const std::filesystem::path& out_path) {
    if (out_path.empty()) {
        return false;
    }

    std::vector<BottleneckSample> history;
    PerfBottleneck::Instance().CopyHistory(history);

    u64 avg_cpu = 0;
    u64 avg_gpu = 0;
    u64 avg_shd = 0;
    u64 avg_io = 0;
    nlohmann::json history_json = nlohmann::json::array();
    for (const auto& s : history) {
        avg_cpu += s.cpu_us;
        avg_gpu += s.gpu_wait_us;
        avg_shd += s.shader_compile_us;
        avg_io += s.io_us;
        history_json.push_back({
            {"cpu_us", s.cpu_us},
            {"gpu_wait_us", s.gpu_wait_us},
            {"shader_us", s.shader_compile_us},
            {"io_us", s.io_us},
            {"vram_used_mb", s.vram_used_mb},
            {"vram_budget_mb", s.vram_budget_mb},
            {"fps_x10", s.fps_x10},
            {"kind", PerfBottleneck::KindCode(s.kind)},
        });
    }
    const size_t cnt = history.size();
    if (cnt > 0) {
        avg_cpu /= cnt;
        avg_gpu /= cnt;
        avg_shd /= cnt;
        avg_io /= cnt;
    }

    nlohmann::json warnings_json = nlohmann::json::array();
    for (const auto& w : input.hardware.warnings) {
        warnings_json.push_back(SanitizeText(w));
    }
    nlohmann::json mod_warnings_json = nlohmann::json::array();
    for (const auto& w : input.mod_compat_warnings) {
        mod_warnings_json.push_back(SanitizeText(w));
    }

    // Read sanitized tail (last 200 lines) of the active emulator log.
    nlohmann::json log_tail = nlohmann::json::array();
    const auto log_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::LogDir);
    auto log_path = log_dir / "storm_switch.txt";
    std::error_code log_ec;
    if (!std::filesystem::exists(log_path, log_ec)) {
        log_path = log_dir / "storm_switch_log.txt";
    }
    std::ifstream log_ifs(log_path);
    if (log_ifs.is_open()) {
        std::deque<std::string> lines;
        std::string line;
        while (std::getline(log_ifs, line)) {
            if (lines.size() >= 200U) {
                lines.pop_front();
            }
            lines.push_back(SanitizeText(line));
        }
        for (const auto& l : lines) {
            log_tail.push_back(l);
        }
    }

    nlohmann::json bundle{
        {"schema_version", "storm.bug_bundle/1"},
        {"title_id", fmt::format("{:016X}", input.title_id)},
        {"game_version", SanitizeText(input.game_version)},
        {"hardware",
         {
             {"gpu_name", SanitizeText(input.hardware.gpu_name)},
             {"vendor_id", fmt::format("0x{:04X}", input.hardware.vendor_id)},
             {"vulkan_api_version", fmt::format("0x{:08X}", input.hardware.vulkan_api_version)},
             {"total_ram_mb", input.hardware.total_ram_mb},
             {"cpu_threads", input.hardware.cpu_threads},
             {"has_prod_keys", input.hardware.has_prod_keys},
             {"has_firmware", input.hardware.has_firmware},
             {"recommended_preset", HardwarePresetName(input.hardware.recommended_preset)},
             {"recommended_driver", input.hardware.recommended_driver_family},
             {"warnings", warnings_json},
         }},
        {"settings_summary",
         {
             {"backend", static_cast<u32>(Settings::values.renderer_backend.GetValue())},
             {"resolution_setup", static_cast<u32>(Settings::values.resolution_setup.GetValue())},
             {"gpu_accuracy", static_cast<u32>(Settings::values.gpu_accuracy.GetValue())},
             {"async_shaders", Settings::values.use_asynchronous_shaders.GetValue()},
             {"adaptive_vrs", static_cast<u32>(Settings::values.adaptive_vrs_mode.GetValue())},
             {"lowend_pass_guard",
              static_cast<u32>(Settings::values.lowend_halfres_shadow_postfx.GetValue())},
             {"lite_shader_tier", static_cast<u32>(Settings::values.lite_shader_tier.GetValue())},
             {"dynamic_fps_ladder",
              static_cast<u32>(Settings::values.dynamic_fps_cap_ladder.GetValue())},
             {"cold_ram_lz4_paging", Settings::values.use_cold_ram_lz4_paging.GetValue()},
             {"disk_transcode_cache", Settings::values.use_disk_transcode_cache.GetValue()},
             {"ncz_async_readahead", Settings::values.use_ncz_async_readahead.GetValue()},
             {"delta_save_states", Settings::values.use_delta_save_states.GetValue()},
             {"mmap_pipeline_cache", Settings::values.use_mmap_pipeline_cache.GetValue()},
         }},
        {"bottleneck_summary",
         {
             {"samples", cnt},
             {"avg_cpu_us", avg_cpu},
             {"avg_gpu_wait_us", avg_gpu},
             {"avg_shader_us", avg_shd},
             {"avg_io_us", avg_io},
             {"active_kind", PerfBottleneck::KindCode(PerfBottleneck::Instance().CurrentRouterMode())},
         }},
        {"bottleneck_history", history_json},
        {"mod_compat_warnings", mod_warnings_json},
        {"log_tail", log_tail},
    };

    void(Common::FS::CreateParentDirs(out_path));
    auto tmp = out_path;
    tmp += ".tmp";
    std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        return false;
    }
    const std::string dumped = bundle.dump(2);
    ofs.write(dumped.data(), static_cast<std::streamsize>(dumped.size()));
    ofs.flush();
    ofs.close();
    std::error_code ec;
    std::filesystem::rename(tmp, out_path, ec);
    if (ec) {
        std::filesystem::remove(out_path, ec);
        ec.clear();
        std::filesystem::rename(tmp, out_path, ec);
    }
    return !ec;
}

} // namespace Core
