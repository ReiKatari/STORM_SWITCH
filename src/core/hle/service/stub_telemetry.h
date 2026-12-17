// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "common/common_types.h"
#include "common/logging.h"

namespace Service {

enum class StubKind : u8 {
    Stub = 0,
    Unimplemented = 1,
};

struct StubEntrySnapshot {
    std::string service;
    std::string function;
    u32 cmd_id{};
    StubKind kind{StubKind::Stub};
    u64 hits{};
};

/// Thread-local active HLE IPC dispatch context pushed by ServiceFrameworkBase.
struct DispatchFrame {
    std::string_view service_name;
    std::string_view function_name;
    u32 cmd_id{};
    bool stub_recorded{false};
    DispatchFrame* previous{nullptr};
};

class ScopedDispatchContext {
public:
    ScopedDispatchContext(std::string_view service_name, u32 cmd_id,
                          std::string_view function_name) noexcept;
    ~ScopedDispatchContext() noexcept;

    ScopedDispatchContext(const ScopedDispatchContext&) = delete;
    ScopedDispatchContext& operator=(const ScopedDispatchContext&) = delete;

private:
    DispatchFrame frame;
};

/// Per-game telemetry collector for invoked HLE stubs and unimplemented IPC functions (H-01).
/// Aggregates call frequencies in memory with zero heap allocations on repeated hits,
/// logs each unique stub once to the per-game diagnostic log, and persists sorted
/// cumulative per-title JSON reports under LogDir/stub_telemetry/<TITLE_ID>.json on shutdown.
class StubTelemetry {
public:
    static StubTelemetry& Get();

    /// Starts a fresh telemetry session for the given title and registers the Service log observer.
    void BeginSession(u64 title_id, std::string_view game_name);

    /// Flushes top-frequency summary to WriteGameDiag and persists cumulative JSON telemetry.
    void EndSession();

    /// Flushes current snapshot to an explicit output directory (used by EndSession and tests).
    bool FlushToDirectory(const std::filesystem::path& output_dir);

    /// Records a stub invocation. Returns true if this is the first hit in the active session.
    bool RecordStub(std::string_view service_name, u32 cmd_id, std::string_view function_name);

    /// Records an unimplemented IPC command. Returns true on the first hit in the active session.
    bool RecordUnimplemented(std::string_view service_name, u32 cmd_id,
                             std::string_view function_name);

    /// Records a stub using the active thread-local IPC dispatch context (if present).
    /// Marks the active dispatch frame as recorded so the Service log observer will not double-count.
    bool RecordCurrentStub(std::string_view fallback_service = {},
                           std::string_view fallback_function = {});

    /// Returns a snapshot of all recorded entries sorted by descending hit count.
    [[nodiscard]] std::vector<StubEntrySnapshot> GetSnapshot() const;

    /// Returns total recorded stub/unimplemented hits in the current session.
    [[nodiscard]] u64 GetTotalHits() const noexcept;

    /// Records a recent IPC dispatch in a fixed-size ring buffer for post-mortem crash diagnosis.
    void RecordRecentDispatch(std::string_view service_name, u32 cmd_id,
                              std::string_view function_name, u32 result_raw = 0) noexcept;

    /// Logs the most recent IPC dispatches (up to 32) at INFO level.
    void DumpRecentDispatches(std::string_view reason) const;

private:
    StubTelemetry() = default;

    struct StubKey {
        std::string service;
        std::string function;
        u32 cmd_id{};
        StubKind kind{StubKind::Stub};
    };

    struct StubKeyView {
        std::string_view service;
        std::string_view function;
        u32 cmd_id{};
        StubKind kind{StubKind::Stub};
    };

    struct StubKeyLess {
        using is_transparent = void;

        template <typename A, typename B>
        bool operator()(const A& a, const B& b) const noexcept {
            if (a.service != b.service) {
                return a.service < b.service;
            }
            if (a.cmd_id != b.cmd_id) {
                return a.cmd_id < b.cmd_id;
            }
            if (a.function != b.function) {
                return a.function < b.function;
            }
            return static_cast<u8>(a.kind) < static_cast<u8>(b.kind);
        }
    };

    bool RecordInternal(std::string_view service_name, u32 cmd_id, std::string_view function_name,
                        StubKind kind);

    static void OnServiceStubLog(Common::Log::Class log_class, std::string_view message);

    mutable std::mutex mutex;
    std::map<StubKey, u64, StubKeyLess> entries;
    u64 current_title_id{};
    std::string current_game_name;
    std::atomic<bool> session_active{false};
    std::atomic<u64> total_hits{0};
};

/// Convenience helper for stub handlers to record telemetry and check first-hit status.
inline bool RecordCurrentStub(std::string_view fallback_service = {},
                              std::string_view fallback_function = {}) {
    return StubTelemetry::Get().RecordCurrentStub(fallback_service, fallback_function);
}

} // namespace Service

#define STORM_LOG_STUB_ONCE(log_class, ...)                                                        \
    do {                                                                                           \
        if (::Service::RecordCurrentStub(#log_class, __func__)) {                                  \
            LOG_WARNING(log_class, __VA_ARGS__);                                                   \
        }                                                                                          \
    } while (false)
