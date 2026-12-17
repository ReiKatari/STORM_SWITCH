// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cstring>
#include <fstream>
#include <tuple>
#include <utility>

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include "common/fs/path_util.h"
#include "core/hle/service/stub_telemetry.h"

namespace Service {

namespace {

thread_local DispatchFrame* t_current_dispatch = nullptr;

struct RecentIpcEntry {
    char service[32]{};
    char function[56]{};
    u32 cmd_id{};
    u32 result_raw{};
};

constexpr std::size_t RECENT_IPC_RING_SIZE = 32;
std::mutex g_recent_ipc_mutex;
RecentIpcEntry g_recent_ipc_ring[RECENT_IPC_RING_SIZE]{};
u64 g_recent_ipc_seq = 0;

std::string_view KindToString(StubKind kind) noexcept {
    return kind == StubKind::Unimplemented ? "unimplemented" : "stub";
}

StubKind StringToKind(std::string_view s) noexcept {
    return s == "unimplemented" ? StubKind::Unimplemented : StubKind::Stub;
}

std::string_view TrimStubMessageToFunction(std::string_view message) noexcept {
    // Strip trailing "(STUBBED)..." to obtain a compact fallback label when called outside IPC.
    const auto pos = message.find("(STUBBED)");
    std::string_view prefix = pos == std::string_view::npos ? message : message.substr(0, pos);
    while (!prefix.empty() && (prefix.back() == ' ' || prefix.back() == ':' || prefix.back() == '-')) {
        prefix.remove_suffix(1);
    }
    if (prefix.empty()) {
        return "<stubbed>";
    }
    constexpr std::size_t MAX_LABEL = 64;
    return prefix.size() > MAX_LABEL ? prefix.substr(0, MAX_LABEL) : prefix;
}

} // namespace

ScopedDispatchContext::ScopedDispatchContext(std::string_view service_name, u32 cmd_id,
                                             std::string_view function_name) noexcept
    : frame{
          .service_name = service_name,
          .function_name = function_name,
          .cmd_id = cmd_id,
          .stub_recorded = false,
          .previous = t_current_dispatch,
      } {
    t_current_dispatch = &frame;
}

ScopedDispatchContext::~ScopedDispatchContext() noexcept {
    t_current_dispatch = frame.previous;
}

StubTelemetry& StubTelemetry::Get() {
    static StubTelemetry instance;
    return instance;
}

void StubTelemetry::BeginSession(u64 title_id, std::string_view game_name) {
    {
        std::scoped_lock lock{mutex};
        entries.clear();
        current_title_id = title_id;
        current_game_name.assign(game_name.data(), game_name.size());
        total_hits.store(0, std::memory_order_relaxed);
        session_active.store(true, std::memory_order_release);
    }
    Common::Log::SetServiceStubObserver(&StubTelemetry::OnServiceStubLog);
}

void StubTelemetry::EndSession() {
    Common::Log::SetServiceStubObserver(nullptr);

    if (!session_active.exchange(false, std::memory_order_acq_rel)) {
        return;
    }

    const auto snapshot = GetSnapshot();
    const u64 hits_total = total_hits.load(std::memory_order_relaxed);

    if (!snapshot.empty()) {
        std::string summary = fmt::format("unique={} total_hits={} top=[", snapshot.size(), hits_total);
        const std::size_t top_count = (std::min)(snapshot.size(), static_cast<std::size_t>(15));
        for (std::size_t i = 0; i < top_count; ++i) {
            const auto& e = snapshot[i];
            if (i > 0) {
                summary += ", ";
            }
            summary += fmt::format("{}::{}[{}]={}", e.service, e.function, e.cmd_id, e.hits);
        }
        summary += ']';
        Common::Log::WriteGameDiag("HLE.STUB.SUMMARY", summary);
    }

    u64 tid{};
    {
        std::scoped_lock lock{mutex};
        tid = current_title_id;
    }
    if (tid != 0 || !snapshot.empty()) {
        const auto out_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::LogDir) / "stub_telemetry";
        (void)FlushToDirectory(out_dir);
    }
}

bool StubTelemetry::FlushToDirectory(const std::filesystem::path& output_dir) {
    u64 tid{};
    std::string game_name;
    std::vector<StubEntrySnapshot> snapshot;
    u64 session_hits{};
    {
        std::scoped_lock lock{mutex};
        tid = current_title_id;
        game_name = current_game_name;
        session_hits = total_hits.load(std::memory_order_relaxed);
        snapshot.reserve(entries.size());
        for (const auto& [key, count] : entries) {
            snapshot.push_back(StubEntrySnapshot{
                .service = key.service,
                .function = key.function,
                .cmd_id = key.cmd_id,
                .kind = key.kind,
                .hits = count,
            });
        }
    }

    std::error_code ec;
    std::filesystem::create_directories(output_dir, ec);
    if (ec) {
        return false;
    }

    const auto file_path = output_dir / fmt::format("{:016X}.json", tid);

    struct MergedEntry {
        u64 last_session_hits{};
        u64 total_hits{};
    };
    std::map<StubKey, MergedEntry, StubKeyLess> merged;
    u64 sessions = 1;

    // Merge with previous cumulative telemetry for this title if present and valid.
    {
        std::ifstream in{file_path};
        if (in.is_open()) {
            const auto existing = nlohmann::json::parse(in, nullptr, false);
            if (existing.is_object()) {
                if (existing.contains("sessions") && existing["sessions"].is_number_unsigned()) {
                    sessions = existing["sessions"].get<u64>() + 1;
                }
                if (existing.contains("entries") && existing["entries"].is_array()) {
                    for (const auto& item : existing["entries"]) {
                        if (!item.is_object()) {
                            continue;
                        }
                        StubKey key{
                            .service = item.value("service", std::string{}),
                            .function = item.value("function", std::string{}),
                            .cmd_id = item.value("cmd_id", u32{0}),
                            .kind = StringToKind(item.value("kind", std::string{"stub"})),
                        };
                        const u64 prev_total = item.value("total_hits", u64{0});
                        if (!key.service.empty() && prev_total > 0) {
                            merged[std::move(key)].total_hits += prev_total;
                        }
                    }
                }
            }
        }
    }

    for (const auto& e : snapshot) {
        StubKey key{
            .service = e.service,
            .function = e.function,
            .cmd_id = e.cmd_id,
            .kind = e.kind,
        };
        auto& slot = merged[std::move(key)];
        slot.last_session_hits = e.hits;
        slot.total_hits += e.hits;
    }

    struct RankedEntry {
        const StubKey* key;
        MergedEntry stats;
    };
    std::vector<RankedEntry> ranked;
    ranked.reserve(merged.size());
    u64 cumulative_hits = 0;
    for (const auto& [k, v] : merged) {
        cumulative_hits += v.total_hits;
        ranked.push_back(RankedEntry{.key = &k, .stats = v});
    }
    std::sort(ranked.begin(), ranked.end(), [](const RankedEntry& a, const RankedEntry& b) {
        if (a.stats.total_hits != b.stats.total_hits) {
            return a.stats.total_hits > b.stats.total_hits;
        }
        if (a.stats.last_session_hits != b.stats.last_session_hits) {
            return a.stats.last_session_hits > b.stats.last_session_hits;
        }
        return std::tie(a.key->service, a.key->cmd_id, a.key->function) <
               std::tie(b.key->service, b.key->cmd_id, b.key->function);
    });

    nlohmann::json root;
    root["title_id"] = fmt::format("{:016X}", tid);
    root["game_name"] = game_name;
    root["sessions"] = sessions;
    root["last_session_calls"] = session_hits;
    root["total_calls"] = cumulative_hits;
    auto& arr = root["entries"] = nlohmann::json::array();
    for (const auto& r : ranked) {
        arr.push_back(nlohmann::json{
            {"service", r.key->service},
            {"cmd_id", r.key->cmd_id},
            {"function", r.key->function},
            {"kind", KindToString(r.key->kind)},
            {"last_session_hits", r.stats.last_session_hits},
            {"total_hits", r.stats.total_hits},
        });
    }

    const auto tmp_path = output_dir / fmt::format("{:016X}.json.tmp", tid);
    {
        std::ofstream out{tmp_path, std::ios::trunc};
        if (!out.is_open()) {
            return false;
        }
        out << root.dump(2) << '\n';
        if (!out.good()) {
            return false;
        }
    }
    std::filesystem::rename(tmp_path, file_path, ec);
    if (ec) {
        std::filesystem::remove(file_path, ec);
        ec.clear();
        std::filesystem::rename(tmp_path, file_path, ec);
        return !ec;
    }
    return true;
}

bool StubTelemetry::RecordStub(std::string_view service_name, u32 cmd_id,
                               std::string_view function_name) {
    return RecordInternal(service_name, cmd_id, function_name, StubKind::Stub);
}

bool StubTelemetry::RecordUnimplemented(std::string_view service_name, u32 cmd_id,
                                        std::string_view function_name) {
    if (t_current_dispatch != nullptr) {
        t_current_dispatch->stub_recorded = true;
    }
    return RecordInternal(service_name, cmd_id, function_name, StubKind::Unimplemented);
}

bool StubTelemetry::RecordCurrentStub(std::string_view fallback_service,
                                      std::string_view fallback_function) {
    if (t_current_dispatch != nullptr) {
        t_current_dispatch->stub_recorded = true;
        return RecordInternal(t_current_dispatch->service_name, t_current_dispatch->cmd_id,
                              t_current_dispatch->function_name, StubKind::Stub);
    }
    return RecordInternal(fallback_service.empty() ? "Service" : fallback_service, 0,
                          fallback_function.empty() ? "<stubbed>" : fallback_function,
                          StubKind::Stub);
}

bool StubTelemetry::RecordInternal(std::string_view service_name, u32 cmd_id,
                                   std::string_view function_name, StubKind kind) {
    const std::string_view svc = service_name.empty() ? "Service" : service_name;
    const std::string_view fn = function_name.empty() ? "<unknown>" : function_name;

    bool first_hit = false;
    {
        std::scoped_lock lock{mutex};
        const StubKeyView view{.service = svc, .function = fn, .cmd_id = cmd_id, .kind = kind};
        auto it = entries.find(view);
        if (it == entries.end()) {
            StubKey key{
                .service = std::string{svc},
                .function = std::string{fn},
                .cmd_id = cmd_id,
                .kind = kind,
            };
            entries.emplace(std::move(key), u64{1});
            first_hit = true;
        } else {
            ++it->second;
        }
    }
    total_hits.fetch_add(1, std::memory_order_relaxed);

    if (first_hit && session_active.load(std::memory_order_relaxed)) {
        Common::Log::WriteGameDiag(
            "HLE.STUB",
            fmt::format("service={} cmd={} fn={} kind={}", svc, cmd_id, fn, KindToString(kind)));
    }
    return first_hit;
}

std::vector<StubEntrySnapshot> StubTelemetry::GetSnapshot() const {
    std::vector<StubEntrySnapshot> result;
    {
        std::scoped_lock lock{mutex};
        result.reserve(entries.size());
        for (const auto& [key, count] : entries) {
            result.push_back(StubEntrySnapshot{
                .service = key.service,
                .function = key.function,
                .cmd_id = key.cmd_id,
                .kind = key.kind,
                .hits = count,
            });
        }
    }
    std::sort(result.begin(), result.end(),
              [](const StubEntrySnapshot& a, const StubEntrySnapshot& b) {
                  if (a.hits != b.hits) {
                      return a.hits > b.hits;
                  }
                  return std::tie(a.service, a.cmd_id, a.function) <
                         std::tie(b.service, b.cmd_id, b.function);
              });
    return result;
}

u64 StubTelemetry::GetTotalHits() const noexcept {
    return total_hits.load(std::memory_order_relaxed);
}

void StubTelemetry::OnServiceStubLog(Common::Log::Class log_class, std::string_view message) {
    (void)log_class;
    auto& telemetry = Get();
    if (!telemetry.session_active.load(std::memory_order_relaxed)) {
        return;
    }
    if (t_current_dispatch != nullptr) {
        if (t_current_dispatch->stub_recorded) {
            return;
        }
        t_current_dispatch->stub_recorded = true;
        telemetry.RecordInternal(t_current_dispatch->service_name, t_current_dispatch->cmd_id,
                                 t_current_dispatch->function_name, StubKind::Stub);
        return;
    }
    telemetry.RecordInternal("Service", 0, TrimStubMessageToFunction(message), StubKind::Stub);
}

void StubTelemetry::RecordRecentDispatch(std::string_view service_name, u32 cmd_id,
                                         std::string_view function_name,
                                         u32 result_raw) noexcept {
    std::scoped_lock lock{g_recent_ipc_mutex};
    auto& e = g_recent_ipc_ring[g_recent_ipc_seq % RECENT_IPC_RING_SIZE];
    const auto slen = (std::min)(service_name.size(), sizeof(e.service) - 1);
    std::memcpy(e.service, service_name.data(), slen);
    e.service[slen] = '\0';
    const auto flen = (std::min)(function_name.size(), sizeof(e.function) - 1);
    std::memcpy(e.function, function_name.data(), flen);
    e.function[flen] = '\0';
    e.cmd_id = cmd_id;
    e.result_raw = result_raw;
    ++g_recent_ipc_seq;
}

void StubTelemetry::DumpRecentDispatches(std::string_view reason) const {
    RecentIpcEntry copy[RECENT_IPC_RING_SIZE]{};
    u64 seq = 0;
    {
        std::scoped_lock lock{g_recent_ipc_mutex};
        seq = g_recent_ipc_seq;
        std::memcpy(copy, g_recent_ipc_ring, sizeof(copy));
    }
    const u64 count = (std::min)(seq, static_cast<u64>(RECENT_IPC_RING_SIZE));
    const u64 start = seq - count;
    LOG_INFO(Service, "=== Recent IPC Dispatches ({}, total={}, showing {}) ===", reason, seq, count);
    for (u64 i = 0; i < count; ++i) {
        const auto& e = copy[(start + i) % RECENT_IPC_RING_SIZE];
        const u32 mod = e.result_raw & 0x1FFu;
        const u32 desc = (e.result_raw >> 9) & 0x1FFFu;
        LOG_INFO(Service, "  IPC[-{:02}] {}::{} (cmd={}) -> {:#x} ({:04}-{:04})",
                 count - i, e.service, e.function, e.cmd_id, e.result_raw,
                 e.result_raw ? (2000u + mod) : 0u, desc);
    }
}

} // namespace Service
