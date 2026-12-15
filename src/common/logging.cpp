// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2014 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <climits>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <regex>
#include <thread>
#include <unordered_map>

#if defined(__ANDROID__)
#include <android/log.h>
#endif
#ifdef _WIN32
#include <windows.h> // For OutputDebugStringW
#else
#include <fcntl.h>
#include <unistd.h>
#endif

#include <boost/algorithm/string/replace.hpp>
#include <fmt/ranges.h>

#include "common/fs/file.h"
#include "common/fs/fs.h"
#include "common/fs/fs_paths.h"
#include "common/fs/path_util.h"
#include "common/literals.h"
#include "common/polyfill_thread.h"
#include "common/thread.h"

#include "common/logging.h"
#include "common/settings.h"
#include "common/string_util.h"

namespace Common::Log {

/// @brief A log entry. Log entries are store in a structured format to permit more varied output
/// formatting on different frontends, as well as facilitating filtering and aggregation.
struct Entry {
    char const* message = nullptr;
    size_t message_len = 0;
    std::chrono::microseconds timestamp;
    Class log_class{};
    Level log_level{};
    const char* filename = nullptr;
    const char* function = nullptr;
    uint32_t line_num = 0;
};

namespace {

/// @brief Returns the name of the passed log class as a C-string. Subclasses are separated by periods
/// instead of underscores as in the enumeration.
/// @note GetClassName is a macro defined by Windows.h, grrr...
const char* GetLogClassName(Class log_class) {
    switch (log_class) {
#define CLS(x) case Class::x: return #x;
#define SUB(x, y) case Class::x##_##y: return #x "." #y;
#include "common/log_classes.inc"
#undef CLS
#undef SUB
    default: return "?";
    }
}

/// @brief Returns the name of the passed log level as a C-string.
const char* GetLevelName(Level log_level) {
    switch (log_level) {
#define LVL(x) case Level::x: return #x;
    LVL(Trace)
    LVL(Debug)
    LVL(Info)
    LVL(Warning)
    LVL(Error)
    LVL(Critical)
#undef LVL
    default: return "?";
    }
}

// Some IDEs prefer <file>:<line> instead, so let's just do that :)
std::string FormatLogMessage(const Entry& entry) noexcept {
    if (!entry.filename) return "";
    auto const time_seconds = uint32_t(entry.timestamp.count() / 1000000);
    auto const time_fractional = uint32_t(entry.timestamp.count() % 1000000);
    auto const class_name = GetLogClassName(entry.log_class);
    auto const level_name = GetLevelName(entry.log_level);
    return fmt::format("[{:4d}.{:06d}] {} <{}> {}:{}:{}: {}\n", time_seconds, time_fractional, class_name, level_name, entry.filename, entry.line_num, entry.function, entry.message);
}

template <typename It>
Level GetLevelByName(const It begin, const It end) {
    for (u32 i = 0; i < u32(Level::Count); ++i) {
        const char* level_name = GetLevelName(Level(i));
        if (Common::ComparePartialString(begin, end, level_name))
            return Level(i);
    }
    return Level::Count;
}

template <typename It>
Class GetClassByName(const It begin, const It end) {
    for (u32 i = 0; i < u32(Class::Count); ++i) {
        const char* level_name = GetLogClassName(Class(i));
        if (Common::ComparePartialString(begin, end, level_name))
            return Class(i);
    }
    return Class::Count;
}

template <typename Iterator>
bool ParseFilterRule(Filter& instance, Iterator begin, Iterator end) {
    auto level_separator = std::find(begin, end, ':');
    if (level_separator == end) {
        LOG_ERROR(Log, "Invalid log filter. Must specify a log level after `:`: {}", std::string(begin, end));
        return false;
    }
    const Level level = GetLevelByName(level_separator + 1, end);
    if (level == Level::Count) {
        LOG_ERROR(Log, "Unknown log level in filter: {}", std::string(begin, end));
        return false;
    }
    if (Common::ComparePartialString(begin, level_separator, "*")) {
        instance.class_levels.fill(level);
        return true;
    }
    const Class log_class = GetClassByName(begin, level_separator);
    if (log_class == Class::Count) {
        LOG_ERROR(Log, "Unknown log class in filter: {}", std::string(begin, end));
        return false;
    }
    instance.SetClassLevel(log_class, level);
    return true;
}

/// @brief Trims up to and including the last of ../, ..\, src/, src\ in a string
/// do not be fooled this isn't generating new strings on .rodata :)
constexpr const char* TrimSourcePath(std::string_view source) noexcept {
    const auto rfind = [source](const std::string_view match) {
        return source.rfind(match) == source.npos ? 0 : (source.rfind(match) + match.size());
    };
    auto idx = (std::max)({rfind("src/"), rfind("src\\"), rfind("../"), rfind("..\\")});
    return source.data() + idx;
}

/// @brief Interface for logging backends.
struct Backend {
    virtual ~Backend() noexcept = default;
    virtual void Write(const Entry& entry) noexcept = 0;
    virtual void Flush() noexcept = 0;
};

/// @brief Formatting specifier (to use with printf) of the equivalent fmt::format() expression
#define CCB_PRINTF_FMT "[%4d.%06d] %s <%s> %s:%u:%s: %s"

/// @brief Instead of using fmt::format() just use the system's formatting capabilities directly
struct DirectFormatArgs {
    const char *class_name;
    const char *level_name;
    uint32_t time_seconds;
    uint32_t time_fractional;
};
[[nodiscard]] inline DirectFormatArgs GetDirectFormatArgs(Entry const& entry) noexcept {
    return {
        .class_name = GetLogClassName(entry.log_class),
        .level_name = GetLevelName(entry.log_level),
        .time_seconds = uint32_t(entry.timestamp.count() / 1000000),
        .time_fractional = uint32_t(entry.timestamp.count() % 1000000),
    };
}

/// @brief Backend that writes to stdout and with color
struct ColorConsoleBackend final : public Backend {
#ifdef _WIN32
    explicit ColorConsoleBackend() noexcept {
        console_handle = GetStdHandle(STD_ERROR_HANDLE);
        GetConsoleScreenBufferInfo(console_handle, &original_info);
    }
    ~ColorConsoleBackend() noexcept override {
        SetConsoleTextAttribute(console_handle, original_info.wAttributes);
    }
    void Write(const Entry& entry) noexcept override {
        if (enabled && console_handle != INVALID_HANDLE_VALUE) {
            WORD color = WORD([&entry]() {
                switch (entry.log_level) {
                case Level::Debug: return FOREGROUND_GREEN | FOREGROUND_BLUE; // Cyan
                case Level::Info: return FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE; // Bright gray
                case Level::Warning: return FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_INTENSITY;
                case Level::Error: return FOREGROUND_RED | FOREGROUND_INTENSITY;
                case Level::Critical: return FOREGROUND_RED | FOREGROUND_BLUE | FOREGROUND_INTENSITY;
                default: break;
                }
                return FOREGROUND_INTENSITY; // Grey
            }());
            SetConsoleTextAttribute(console_handle, color);
            auto const df = GetDirectFormatArgs(entry);
            std::fprintf(stdout, CCB_PRINTF_FMT "\n", df.time_seconds, df.time_fractional, df.class_name, df.level_name, entry.filename, entry.line_num, entry.function, entry.message);
        }
    }
    void Flush() noexcept override {}
    CONSOLE_SCREEN_BUFFER_INFO original_info = {};
    HANDLE console_handle = INVALID_HANDLE_VALUE;
    std::atomic_bool enabled = false;
#else // ^^^ Windows vvv POSIX
    explicit ColorConsoleBackend() noexcept {}
    ~ColorConsoleBackend() noexcept override {}
    void Write(const Entry& entry) noexcept override {
        if (enabled) {
            auto const color_str = [&entry]() -> const char* {
                switch (entry.log_level) {
                case Level::Debug: return "[0;36m"; // Cyan
                case Level::Info: return "[0;37m"; // Bright gray
                case Level::Warning: return "[1;33m"; // Bright yellow
                case Level::Error: return "[1;31m"; // Bright red
                case Level::Critical: return "[1;35m"; // Bright magenta
                default: return "[1;30m"; // Grey
                }
            }();
            auto const df = GetDirectFormatArgs(entry);
            // more restrictive, because take for example this simple prelude:
            // [  50.872256] Config <Info> common/settings.cpp:142:LogSettings:
            char buffer[256];
            auto result = fmt::format_to_n(buffer, sizeof(buffer) - 1, "\x1b{}[{:4d}.{:06d}] {} <{}> {}:{}:{}: ", color_str, df.time_seconds, df.time_fractional, df.class_name, df.level_name, entry.filename, entry.line_num, entry.function, entry.message);
            std::fwrite(buffer, 1, (std::min)(sizeof(buffer) - 1, result.size), stdout);
            std::fwrite(entry.message, 1, entry.message_len, stdout);
            std::fwrite("\x1b[0m\n", 1, sizeof("\x1b[0m\n") - 1, stdout);
        }
    }
    void Flush() noexcept override {}
    std::atomic_bool enabled = false;
#endif
};

#ifndef __OPENORBIS__
/// @brief Backend that writes to a file passed into the constructor
struct FileBackend final : public Backend {
    explicit FileBackend(const std::filesystem::path& filename,
                         std::string_view old_extension = "") noexcept {
        try {
            enabled = true;
            auto old_filename = filename;
            if (old_extension.empty()) {
                old_filename += ".old.txt";
            } else {
                old_filename.replace_extension(old_extension);
            }
            // Do not call Common::FS::RemoveFile/RenameFile here: they log on missing files
            // and would re-enter log_mutex or trigger std::terminate inside noexcept.
            std::error_code ec;
            std::filesystem::remove(old_filename, ec);
            ec.clear();
            std::filesystem::rename(filename, old_filename, ec);
            file.emplace(filename, FS::FileAccessMode::Write, FS::FileType::TextFile);
            if (!file || !file->IsOpen()) {
                enabled = false;
            }
        } catch (const std::exception& e) {
            std::fprintf(stderr, "[Log] Failed to open log file: %s\n", e.what());
            enabled = false;
        } catch (...) {
            std::fprintf(stderr, "[Log] Failed to open log file: unknown exception\n");
            enabled = false;
        }
    }
    ~FileBackend() noexcept override = default;

    void Write(const Entry& entry) noexcept override {
        if (!enabled || !file || !file->IsOpen())
            return;

        auto message = FormatLogMessage(entry);
#ifndef __ANDROID__
        if (Settings::values.censor_username.GetValue()) {
            // This must be a static otherwise it would get checked on EVERY
            // instance of logging an entry...
            static std::string username = []() -> std::string {
                // in order of precedence
                // LOGNAME usually works on UNIX, USERNAME on Windows
                // Some UNIX systems suck and don't use LOGNAME so we also need USER :(
                for (auto const var : { "LOGNAME", "USERNAME", "USER", })
                    if (auto const s = ::getenv(var); s != nullptr)
                        return std::string{s};
                return std::string{};
            }();
            if (!username.empty())
                boost::replace_all(message, username, "user");
        }
#endif
        bytes_written += file->WriteSpan(std::span<const char>{message.begin(), message.end()});

        using namespace Common::Literals;
        // Prevent logs from exceeding a set maximum size in the event that log entries are spammed.
        const auto write_limit = Settings::values.extended_logging.GetValue() ? 1_GiB : 100_MiB;
        const bool write_limit_exceeded = bytes_written > write_limit;
        if (write_limit_exceeded) {
            enabled = false;
        }
        if (entry.log_level >= Level::Error || write_limit_exceeded ||
            Settings::values.log_flush_line.GetValue() || (++unflushed_entries >= 64)) {
            unflushed_entries = 0;
            file->Flush();
        }
    }

    void WriteRaw(std::string_view raw) noexcept {
        if (!enabled || !file || !file->IsOpen() || raw.empty()) {
            return;
        }
        bytes_written += file->WriteSpan(std::span<const char>{raw.data(), raw.size()});
        if (++unflushed_entries >= 64) {
            unflushed_entries = 0;
            file->Flush();
        }
    }

    void Flush() noexcept override {
        if (file && file->IsOpen()) {
            unflushed_entries = 0;
            file->Flush();
        }
    }
    void SetEnabled(bool enable) noexcept {
        enabled = enable;
    }
private:
    std::optional<FS::IOFile> file;
    std::size_t bytes_written = 0;
    u32 unflushed_entries = 0;
    bool enabled = true;
};
#endif
#ifdef _WIN32
/// @brief Backend that writes to Visual Studio's output window
struct DebuggerBackend final : public Backend {
    explicit DebuggerBackend() noexcept = default;
    ~DebuggerBackend() noexcept override = default;
    void Write(const Entry& entry) noexcept override {
        if (::IsDebuggerPresent()) {
            ::OutputDebugStringW(UTF8ToUTF16W(FormatLogMessage(entry)).c_str());
        }
    }
    void Flush() noexcept override {}
};
#endif
#ifdef __ANDROID__
/// @brief Backend that writes to the Android logcat
struct LogcatBackend : public Backend {
    explicit LogcatBackend() noexcept = default;
    ~LogcatBackend() noexcept override = default;
    void Write(const Entry& entry) noexcept override {
        android_LogPriority android_log_priority = [&]() {
            switch (entry.log_level) {
            case Level::Debug: return ANDROID_LOG_DEBUG;
            case Level::Info: return ANDROID_LOG_INFO;
            case Level::Warning: return ANDROID_LOG_WARN;
            case Level::Error: return ANDROID_LOG_ERROR;
            case Level::Critical: return ANDROID_LOG_FATAL;
            case Level::Count:
            case Level::Trace: return ANDROID_LOG_VERBOSE;
            }
        }();
        auto const df = GetDirectFormatArgs(entry);
        __android_log_print(android_log_priority, "YuzuNative", CCB_PRINTF_FMT, df.time_seconds, df.time_fractional, df.class_name, df.level_name, entry.filename, entry.line_num, entry.function, entry.message);
    }
    void Flush() noexcept override {}
};
#endif

struct DedupState {
    u64 window_start_us = 0;
    u32 count_in_window = 0;
    u32 suppressed = 0;
    Class log_class{};
    Level log_level{};
    const char* filename = nullptr;
    const char* function = nullptr;
    u32 line_num = 0;
    std::string last_msg;
};

static constexpr u64 DEDUP_WINDOW_US = 5'000'000ULL;
static constexpr u32 DEDUP_BURST_LIMIT = 6U;
static constexpr size_t LOG_QUEUE_CAPACITY = 8192;
static constexpr size_t MAX_LOG_MESSAGE_LEN = 65535;

/// @brief Item transferred lock-free from producer threads to the dedicated LogWriter thread.
struct QueuedItem {
    enum class Kind : u8 {
        LogEntry = 0,
        GameDiag = 1,
    };
    Kind kind = Kind::LogEntry;
    std::string message;
    std::string diag_category;
    std::chrono::microseconds timestamp{};
    Class log_class{};
    Level log_level{};
    const char* filename = nullptr;
    const char* function = nullptr;
    uint32_t line_num = 0;
    bool force_flush = false;
};

/// @brief Bounded lock-free Vyukov MPSC ring buffer.
/// Producers never take a mutex and never block on file I/O.
template <typename T, size_t Capacity>
class LockFreeMPSCQueue {
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two.");
    static constexpr size_t MASK = Capacity - 1;

    struct Slot {
        std::atomic<size_t> sequence{0};
        T value{};
    };

public:
    LockFreeMPSCQueue() {
        for (size_t i = 0; i < Capacity; ++i) {
            slots[i].sequence.store(i, std::memory_order_relaxed);
        }
    }

    bool TryPush(T&& item) noexcept {
        size_t pos = enqueue_pos.load(std::memory_order_relaxed);
        for (;;) {
            Slot& slot = slots[pos & MASK];
            const size_t seq = slot.sequence.load(std::memory_order_acquire);
            const std::ptrdiff_t diff = static_cast<std::ptrdiff_t>(seq - pos);
            if (diff == 0) {
                if (enqueue_pos.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed)) {
                    slot.value = std::move(item);
                    slot.sequence.store(pos + 1, std::memory_order_release);
                    return true;
                }
            } else if (diff < 0) {
                return false;
            } else {
                pos = enqueue_pos.load(std::memory_order_relaxed);
            }
        }
    }

    bool TryPop(T& out) noexcept {
        Slot& slot = slots[dequeue_pos & MASK];
        const size_t seq = slot.sequence.load(std::memory_order_acquire);
        const std::ptrdiff_t diff = static_cast<std::ptrdiff_t>(seq - (dequeue_pos + 1));
        if (diff == 0) {
            out = std::move(slot.value);
            slot.value = T{};
            slot.sequence.store(dequeue_pos + Capacity, std::memory_order_release);
            ++dequeue_pos;
            return true;
        }
        return false;
    }

    [[nodiscard]] bool HasReadyEntry() const noexcept {
        const Slot& slot = slots[dequeue_pos & MASK];
        const size_t seq = slot.sequence.load(std::memory_order_acquire);
        return static_cast<std::ptrdiff_t>(seq - (dequeue_pos + 1)) == 0;
    }

private:
    alignas(64) std::atomic<size_t> enqueue_pos{0};
    alignas(64) size_t dequeue_pos{0};
    std::unique_ptr<Slot[]> slots{std::make_unique<Slot[]>(Capacity)};
};

std::string SanitizeGameLogName(std::string_view title) {
    std::string out;
    out.reserve(48);
    bool last_sep = false;
    for (unsigned char c : title) {
        if (std::isalnum(c)) {
            out.push_back(static_cast<char>(c));
            last_sep = false;
        } else if (!out.empty() && !last_sep) {
            out.push_back('_');
            last_sep = true;
        }
        if (out.size() >= 48) {
            break;
        }
    }
    while (!out.empty() && out.back() == '_') {
        out.pop_back();
    }
    return out.empty() ? std::string{"Game"} : out;
}

/// @brief Static state as a singleton.
static std::atomic<bool> g_logging_initialized{false};

struct Impl {
    explicit Impl() noexcept : filter(Level::Trace) {
        for (auto& level : atomic_filter_levels) {
            level.store(static_cast<u8>(Level::Trace), std::memory_order_relaxed);
        }
    }

    ~Impl() noexcept {
        g_logging_initialized.store(false, std::memory_order_release);
        if (!stopped_once.load(std::memory_order_acquire)) {
            StopWriterAndFlush();
        } else {
            if (writer_thread.joinable() &&
                std::this_thread::get_id() != writer_thread.get_id()) {
                writer_thread.request_stop();
                {
                    std::scoped_lock lock{wake_mutex};
                    wake_cv.notify_all();
                }
                writer_thread.join();
            }
            std::scoped_lock io_lock{log_mutex};
            dedup_map.clear();
            ForEachBackend([](Backend& backend) { backend.Flush(); });
            has_unflushed_output = false;
        }
    }

    [[nodiscard]] bool CheckFilterFast(Class log_class, Level log_level) const noexcept {
        return static_cast<u8>(log_level) >=
               atomic_filter_levels[static_cast<size_t>(log_class)].load(std::memory_order_relaxed);
    }

    void ApplyFilter(const Filter& new_filter) noexcept {
        for (size_t i = 0; i < static_cast<size_t>(Class::Count); ++i) {
            atomic_filter_levels[i].store(static_cast<u8>(new_filter.class_levels[i]),
                                          std::memory_order_relaxed);
        }
        std::scoped_lock lock{log_mutex};
        filter = new_filter;
    }

    [[nodiscard]] std::chrono::microseconds CurrentTimestamp() const noexcept {
        return std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - time_origin);
    }

    [[nodiscard]] u64 CurrentTimestampUs() const noexcept {
        return static_cast<u64>(CurrentTimestamp().count());
    }

    template<typename F>
    void ForEachBackend(F&& lambda) noexcept {
        lambda(static_cast<Backend&>(color_console_backend));
#ifndef __OPENORBIS__
        if (file_backend)
            lambda(static_cast<Backend&>(*file_backend));
        if (game_file_backend)
            lambda(static_cast<Backend&>(*game_file_backend));
#endif
#ifdef _WIN32
        lambda(static_cast<Backend&>(debugger_backend));
#endif
#ifdef __ANDROID__
        lambda(static_cast<Backend&>(lc_backend));
#endif
    }

    void EmitDedupSummaryLocked(const DedupState& st, u64 now_us) noexcept {
        if (st.suppressed == 0 || !st.filename) {
            return;
        }
        const std::string summary = fmt::format("[dedup] {} (suppressed {} repeats in last 5s)",
                                                st.last_msg, st.suppressed);
        const Entry sum_entry{
            .message = summary.c_str(),
            .message_len = summary.size(),
            .timestamp = std::chrono::microseconds(now_us),
            .log_class = st.log_class,
            .log_level = st.log_level,
            .filename = st.filename,
            .function = st.function,
            .line_num = st.line_num,
        };
        ForEachBackend([&](Backend& backend) { backend.Write(sum_entry); });
    }

    void FlushAllDedupLocked(u64 now_us) noexcept {
        for (auto& [key, st] : dedup_map) {
            if (st.suppressed > 0) {
                EmitDedupSummaryLocked(st, now_us);
                st.suppressed = 0;
            }
            st.count_in_window = 0;
            st.window_start_us = now_us;
        }
    }

    void EmitDroppedSummaryLocked(u64 dropped, u64 now_us) noexcept {
        if (dropped == 0) {
            return;
        }
        const std::string summary =
            fmt::format("[log] dropped {} log entries due to async queue saturation", dropped);
        const Entry entry{
            .message = summary.c_str(),
            .message_len = summary.size(),
            .timestamp = std::chrono::microseconds(now_us),
            .log_class = Class::Log,
            .log_level = Level::Warning,
            .filename = "common/logging.cpp",
            .function = "WriterLoop",
            .line_num = 0,
        };
        ForEachBackend([&](Backend& backend) { backend.Write(entry); });
    }

    void ProcessItemLocked(const QueuedItem& item, bool& need_flush) noexcept {
#ifndef __OPENORBIS__
        if (item.kind == QueuedItem::Kind::GameDiag) {
            if (!game_file_backend) {
                return;
            }
            const u32 secs = static_cast<u32>(item.timestamp.count() / 1000000);
            const u32 usecs = static_cast<u32>(item.timestamp.count() % 1000000);
            const std::string line =
                fmt::format("[{:4d}.{:06d}] DIAG.{} {}\n", secs, usecs, item.diag_category,
                            item.message);
            game_file_backend->WriteRaw(line);
            has_unflushed_output = true;
            return;
        }
#endif
        const Class log_class = item.log_class;
        const Level log_level = item.log_level;
        const u64 now_us = static_cast<u64>(item.timestamp.count());

        if ((log_level == Level::Info || log_level == Level::Warning) && log_class != Class::Config) {
            u64 site_key = reinterpret_cast<uintptr_t>(item.filename) ^
                           (static_cast<u64>(item.line_num) * 0x9e3779b97f4a7c15ULL);
            if (log_level == Level::Info) {
                u64 msg_hash = 14695981039346656037ULL;
                const size_t prefix_len = (std::min)(item.message.size(), static_cast<size_t>(48));
                for (size_t i = 0; i < prefix_len; ++i) {
                    msg_hash ^= static_cast<unsigned char>(item.message[i]);
                    msg_hash *= 1099511628211ULL;
                }
                site_key ^= msg_hash;
            }
            if (dedup_map.size() > 4096) {
                FlushAllDedupLocked(now_us);
                dedup_map.clear();
            }
            auto& st = dedup_map[site_key];
            if (st.window_start_us == 0) {
                st.window_start_us = now_us;
                st.log_class = log_class;
                st.log_level = log_level;
                st.filename = item.filename;
                st.function = item.function;
                st.line_num = item.line_num;
            } else if (now_us >= st.window_start_us && (now_us - st.window_start_us) >= DEDUP_WINDOW_US) {
                EmitDedupSummaryLocked(st, now_us);
                st.window_start_us = now_us;
                st.count_in_window = 0;
                st.suppressed = 0;
            }
            if (++st.count_in_window > DEDUP_BURST_LIMIT) {
                if (st.suppressed == 0) {
                    st.last_msg.assign(item.message.data(),
                                       item.message.size() > 180 ? 180 : item.message.size());
                }
                ++st.suppressed;
                return;
            }
        }

        const Entry entry{
            .message = item.message.c_str(),
            .message_len = item.message.size(),
            .timestamp = item.timestamp,
            .log_class = log_class,
            .log_level = log_level,
            .filename = item.filename,
            .function = item.function,
            .line_num = item.line_num,
        };
        ForEachBackend([&](Backend& backend) { backend.Write(entry); });
        has_unflushed_output = true;
        if (item.force_flush || log_level >= Level::Error) {
            need_flush = true;
        }
    }

    void DrainQueueAndControls(bool final_drain) noexcept {
        bool need_flush = final_drain;
        QueuedItem item{};
        size_t drained = 0;
        const size_t max_batch = final_drain ? (LOG_QUEUE_CAPACITY * 2) : 256;

        while (drained < max_batch && queue.TryPop(item)) {
            std::scoped_lock io_lock{log_mutex};
            ProcessItemLocked(item, need_flush);
            ++drained;
        }

        const u64 dropped = dropped_entries.exchange(0, std::memory_order_relaxed);
        if (dropped > 0) {
            std::scoped_lock io_lock{log_mutex};
            EmitDroppedSummaryLocked(dropped, CurrentTimestampUs());
            has_unflushed_output = true;
        }

        // Execute any queued lifecycle control operations strictly after prior entries drain.
        std::deque<std::function<void()>> local_controls;
        {
            std::scoped_lock lock{wake_mutex};
            if (!control_queue.empty()) {
                local_controls.swap(control_queue);
            }
        }
        if (!local_controls.empty()) {
            // Drain any remaining entries produced before the control barrier was posted.
            while (queue.TryPop(item)) {
                std::scoped_lock io_lock{log_mutex};
                ProcessItemLocked(item, need_flush);
            }
            for (auto& fn : local_controls) {
                fn();
            }
            need_flush = true;
        }

        const auto now = std::chrono::steady_clock::now();
        if (need_flush ||
            (has_unflushed_output &&
             (startup_flushes < 16 ||
              (now - last_flush_time) >= std::chrono::milliseconds(250)))) {
            std::scoped_lock io_lock{log_mutex};
            ForEachBackend([](Backend& backend) { backend.Flush(); });
            has_unflushed_output = false;
            last_flush_time = now;
            if (startup_flushes < 16) {
                ++startup_flushes;
            }
        }
    }

    void NotifyWriterIfSleeping() noexcept {
        pending_hint.fetch_add(1, std::memory_order_seq_cst);
        if (writer_sleeping.load(std::memory_order_seq_cst)) {
            std::scoped_lock lock{wake_mutex};
            wake_cv.notify_one();
        }
    }

    void Enqueue(QueuedItem&& item, bool important) noexcept {
        if (queue.TryPush(std::move(item))) {
            NotifyWriterIfSleeping();
            return;
        }
        if (important && writer_running.load(std::memory_order_acquire)) {
            for (int attempt = 0; attempt < 4; ++attempt) {
                std::this_thread::yield();
                if (queue.TryPush(std::move(item))) {
                    NotifyWriterIfSleeping();
                    return;
                }
            }
        }
        dropped_entries.fetch_add(1, std::memory_order_relaxed);
    }

    void WriterLoop(std::stop_token stop_token) noexcept {
        Common::SetCurrentThreadName("LogWriter");
        Common::SetCurrentThreadPriority(Common::ThreadPriority::Low);
        Common::SetCurrentThreadToBackgroundWork();

        while (!stop_token.stop_requested()) {
            DrainQueueAndControls(false);

            const u64 seen = pending_hint.load(std::memory_order_seq_cst);
            if (queue.HasReadyEntry()) {
                continue;
            }
            std::unique_lock lock{wake_mutex};
            writer_sleeping.store(true, std::memory_order_seq_cst);
            if (pending_hint.load(std::memory_order_seq_cst) == seen &&
                !queue.HasReadyEntry() &&
                control_queue.empty() &&
                !stop_token.stop_requested()) {
                wake_cv.wait_for(lock, std::chrono::milliseconds(50), [&] {
                    return pending_hint.load(std::memory_order_seq_cst) != seen ||
                           queue.HasReadyEntry() ||
                           !control_queue.empty() ||
                           stop_token.stop_requested();
                });
            }
            writer_sleeping.store(false, std::memory_order_release);
        }

        DrainQueueAndControls(true);
        {
            std::scoped_lock io_lock{log_mutex};
            FlushAllDedupLocked(CurrentTimestampUs());
            ForEachBackend([](Backend& backend) { backend.Flush(); });
            has_unflushed_output = false;
        }
    }

    void StartWriter() noexcept {
        std::scoped_lock ctrl_lock{control_mutex};
        if (writer_running.load(std::memory_order_acquire)) {
            return;
        }
        stopped_once.store(false, std::memory_order_release);
        writer_running.store(true, std::memory_order_release);
        writer_thread = std::jthread([this](std::stop_token st) { WriterLoop(st); });
    }

    void StopWriterAndFlush() noexcept {
        std::scoped_lock ctrl_lock{control_mutex};
        stopped_once.store(true, std::memory_order_release);
        if (writer_thread.joinable()) {
            if (std::this_thread::get_id() != writer_thread.get_id()) {
                writer_thread.request_stop();
                {
                    std::scoped_lock lock{wake_mutex};
                    wake_cv.notify_all();
                }
                writer_thread.join();
            }
        }
        writer_running.store(false, std::memory_order_release);
        {
            std::scoped_lock lock{wake_mutex};
            control_cv.notify_all();
        }
        DrainQueueAndControls(true);
        std::scoped_lock io_lock{log_mutex};
        FlushAllDedupLocked(CurrentTimestampUs());
        dedup_map.clear();
        ForEachBackend([](Backend& backend) { backend.Flush(); });
        has_unflushed_output = false;
    }

    void RunControlOp(std::function<void()> op) noexcept {
        std::scoped_lock ctrl_lock{control_mutex};
        if (writer_running.load(std::memory_order_acquire) &&
            writer_thread.joinable() &&
            std::this_thread::get_id() != writer_thread.get_id()) {
            bool done = false;
            {
                std::scoped_lock lock{wake_mutex};
                control_queue.push_back([this, &op, &done] {
                    {
                        std::scoped_lock io_lock{log_mutex};
                        op();
                    }
                    {
                        std::scoped_lock done_lock{wake_mutex};
                        done = true;
                    }
                    control_cv.notify_all();
                });
                wake_cv.notify_one();
            }
            std::unique_lock lock{wake_mutex};
            control_cv.wait(lock, [&] {
                return done || !writer_running.load(std::memory_order_acquire);
            });
            if (done) {
                return;
            }
        }
        std::scoped_lock io_lock{log_mutex};
        op();
    }

    // Backend & control-path mutex (never acquired on the lock-free FmtLogMessageImpl/WriteGameDiag hot path).
    std::recursive_mutex log_mutex;
    std::recursive_mutex control_mutex;
    std::mutex wake_mutex;
    std::condition_variable wake_cv;
    std::condition_variable control_cv;
    std::deque<std::function<void()>> control_queue;

    LockFreeMPSCQueue<QueuedItem, LOG_QUEUE_CAPACITY> queue;
    std::array<std::atomic<u8>, static_cast<size_t>(Class::Count)> atomic_filter_levels{};
    std::atomic<u64> pending_hint{0};
    std::atomic<u64> dropped_entries{0};
    std::atomic<bool> writer_sleeping{false};
    std::atomic<bool> writer_running{false};
    std::atomic<bool> stopped_once{false};
    std::atomic<bool> game_log_active{false};
    bool has_unflushed_output = false;
    u32 startup_flushes = 0;
    std::chrono::steady_clock::time_point last_flush_time{std::chrono::steady_clock::now()};

    Filter filter;
    ColorConsoleBackend color_console_backend{};
#ifndef __OPENORBIS__
    std::optional<FileBackend> file_backend;
    std::optional<FileBackend> game_file_backend;
    u64 active_game_title_id = 0;
#endif
    std::unordered_map<u64, DedupState> dedup_map;
#ifdef _WIN32
    DebuggerBackend debugger_backend{};
#endif
#ifdef __ANDROID__
    LogcatBackend lc_backend{};
#endif
    std::chrono::steady_clock::time_point time_origin{std::chrono::steady_clock::now()};
    std::jthread writer_thread;
};
} // Anonymous namespace

void Filter::ParseFilterString(std::string_view filter_view) {
    auto clause_begin = filter_view.cbegin();
    while (clause_begin < filter_view.cend()) {
        auto clause_end = std::find_if(clause_begin, filter_view.cend(), [](char c) {
            return c == ' ' || c == ',';
        });
        // If clause isn't empty
        if (clause_end != clause_begin) {
            ParseFilterRule(*this, clause_begin, clause_end);
        }
        if (clause_end != filter_view.cend()) {
            // Skip over the separator
            ++clause_end;
        }
        clause_begin = clause_end;
    }
}

// Constructor shall NOT depend upon Settings() or whatever
// it's ran at global static ctor() time... so BE CAREFUL MFER!
static std::optional<Common::Log::Impl> logging_instance{};

void Initialize() {
    if (g_logging_initialized.load(std::memory_order_acquire) && logging_instance.has_value()) {
        LOG_WARNING(Log, "Reinitializing logging backend");
    } else {
        logging_instance.emplace();
#ifndef __OPENORBIS__
        using namespace Common::FS;
        const auto& log_dir = GetEdenPath(EdenPath::LogDir);
        std::error_code ec;
        std::filesystem::create_directories(log_dir, ec);
        logging_instance->file_backend.emplace(log_dir / LOG_FILE);
#endif
        Filter initial_filter(Level::Info);
        logging_instance->ApplyFilter(initial_filter);
        g_logging_initialized.store(true, std::memory_order_release);
        const std::string configured_filter = Settings::values.log_filter.GetValue();
        if (!configured_filter.empty() && configured_filter != "*:Warning") {
            initial_filter.ParseFilterString(configured_filter);
            logging_instance->ApplyFilter(initial_filter);
        }
    }
}

void Start() {
    if (g_logging_initialized.load(std::memory_order_acquire) && logging_instance.has_value()) {
        logging_instance->StartWriter();
    }
}

void Stop() {
    if (g_logging_initialized.load(std::memory_order_acquire) && logging_instance.has_value()) {
        logging_instance->StopWriterAndFlush();
    }
}

void AttachGameLog(u64 title_id, std::string_view title) {
#ifndef __OPENORBIS__
    if (!g_logging_initialized.load(std::memory_order_acquire) || !logging_instance.has_value() || title_id == 0) {
        return;
    }
    std::string title_copy{title};
    logging_instance->RunControlOp([title_id, title_copy = std::move(title_copy)] {
        const u64 now_us = logging_instance->CurrentTimestampUs();
        logging_instance->FlushAllDedupLocked(now_us);
        if (logging_instance->game_file_backend) {
            logging_instance->game_file_backend->WriteRaw("=== END OF GAME DIAGNOSTIC SESSION ===\n");
            logging_instance->game_file_backend->Flush();
            logging_instance->game_file_backend.reset();
        }

        using namespace Common::FS;
        const auto games_dir = GetEdenPath(EdenPath::LogDir) / "games";
        std::error_code ec;
        std::filesystem::create_directories(games_dir, ec);
        const auto safe_name = SanitizeGameLogName(title_copy);
        const auto log_path = games_dir / fmt::format("{:016X}_{}.log", title_id, safe_name);

        logging_instance->active_game_title_id = title_id;
        logging_instance->game_file_backend.emplace(log_path, ".old.log");
        const std::string banner = fmt::format(
            "=== STORM SWITCH PER-GAME DIAGNOSTIC LOG ===\n"
            "Title ID : {:016X}\n"
            "Title    : {}\n"
            "Started  : {:.6f}s\n"
            "============================================\n",
            title_id, title_copy, static_cast<double>(now_us) / 1'000'000.0);
        logging_instance->game_file_backend->WriteRaw(banner);
        logging_instance->game_file_backend->Flush();
        logging_instance->game_log_active.store(true, std::memory_order_release);
    });
#else
    (void)title_id;
    (void)title;
#endif
}

void DetachGameLog() {
#ifndef __OPENORBIS__
    if (!g_logging_initialized.load(std::memory_order_acquire) || !logging_instance.has_value()) {
        return;
    }
    logging_instance->RunControlOp([] {
        logging_instance->game_log_active.store(false, std::memory_order_release);
        const u64 now_us = logging_instance->CurrentTimestampUs();
        logging_instance->FlushAllDedupLocked(now_us);
        if (logging_instance->game_file_backend) {
            logging_instance->game_file_backend->WriteRaw(
                fmt::format("=== END OF GAME DIAGNOSTIC SESSION ({:016X} at {:.6f}s) ===\n",
                            logging_instance->active_game_title_id,
                            static_cast<double>(now_us) / 1'000'000.0));
            logging_instance->game_file_backend->Flush();
            logging_instance->game_file_backend.reset();
        }
        logging_instance->active_game_title_id = 0;
    });
#endif
}

void WriteGameDiag(std::string_view category, std::string_view message) {
#ifndef __OPENORBIS__
    if (!g_logging_initialized.load(std::memory_order_acquire) || !logging_instance.has_value()) {
        return;
    }
    auto& inst = *logging_instance;
    if (!inst.game_log_active.load(std::memory_order_acquire)) {
        return;
    }
    QueuedItem item{};
    item.kind = QueuedItem::Kind::GameDiag;
    item.diag_category.assign(category.data(), category.size());
    item.message.assign(message.data(), (std::min)(message.size(), MAX_LOG_MESSAGE_LEN));
    item.timestamp = inst.CurrentTimestamp();
    inst.Enqueue(std::move(item), false);
#else
    (void)category;
    (void)message;
#endif
}

void SetGlobalFilter(const Filter& filter) {
    if (g_logging_initialized.load(std::memory_order_acquire) && logging_instance.has_value()) {
        logging_instance->ApplyFilter(filter);
    }
}

bool IsMessageEnabled(Class log_class, Level log_level) {
    if (!g_logging_initialized.load(std::memory_order_acquire) || !logging_instance.has_value()) {
        return false;
    }
    return logging_instance->CheckFilterFast(log_class, log_level);
}

void SetColorConsoleBackendEnabled(bool enabled) {
    if (g_logging_initialized.load(std::memory_order_acquire) && logging_instance.has_value()) {
        logging_instance->color_console_backend.enabled = enabled;
    }
}

void SetFileBackendEnabled(bool enabled) {
    if (g_logging_initialized.load(std::memory_order_acquire) && logging_instance.has_value()) {
        logging_instance->RunControlOp([enabled] {
#ifndef __OPENORBIS__
            if (logging_instance->file_backend) {
                logging_instance->file_backend->SetEnabled(enabled);
            }
#else
            (void)enabled;
#endif
        });
    }
}

static std::atomic<ServiceStubObserver> g_service_stub_observer{nullptr};

void SetServiceStubObserver(ServiceStubObserver observer) {
    g_service_stub_observer.store(observer, std::memory_order_release);
}

void FmtLogMessageImpl(Class log_class, Level log_level, const char* filename, unsigned int line_num, const char* function, fmt::string_view format, const fmt::format_args& args) {
    if (!g_logging_initialized.load(std::memory_order_acquire) || !logging_instance.has_value()) {
        return;
    }
    auto& inst = *logging_instance;
    if (!inst.CheckFilterFast(log_class, log_level)) {
        return;
    }

    // G-12: Format into a small inline fmt::memory_buffer (~500B stack, heap-backed for rare
    // long messages) instead of a 64 KiB stack array that risks overflowing fiber / JNI stacks.
    fmt::memory_buffer format_buf;
    try {
        fmt::vformat_to(fmt::appender(format_buf), format, args);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "[Log] Format failure: %s\n", e.what());
        return;
    } catch (...) {
        std::fprintf(stderr, "[Log] Format failure: unknown exception\n");
        return;
    }
    const size_t msg_len = (std::min)(format_buf.size(), MAX_LOG_MESSAGE_LEN);

    // H-01: Notify active per-game HLE stub telemetry observer for Service* "(STUBBED)" logs.
    if (const auto observer = g_service_stub_observer.load(std::memory_order_acquire);
        observer != nullptr && log_class >= Class::Service && log_class <= Class::Service_WLAN) {
        const std::string_view formatted_sv{format_buf.data(), msg_len};
        if (formatted_sv.find("(STUBBED)") != std::string_view::npos) {
            observer(log_class, formatted_sv);
        }
    }

    QueuedItem item{};
    item.kind = QueuedItem::Kind::LogEntry;
    item.message.assign(format_buf.data(), msg_len);
    item.timestamp = inst.CurrentTimestamp();
    item.log_class = log_class;
    item.log_level = log_level;
    item.filename = TrimSourcePath(filename);
    item.function = function;
    item.line_num = line_num;
    item.force_flush = ::Settings::values.log_flush_line.GetValue();

    // After Stop() has joined the writer thread, persist Error/Critical synchronously
    // (e.g. post-assert diagnostics) without losing crash context.
    if (!inst.writer_running.load(std::memory_order_acquire) &&
        inst.stopped_once.load(std::memory_order_acquire)) {
        if (log_level >= Level::Error) {
            std::scoped_lock io_lock{inst.log_mutex};
            bool need_flush = true;
            inst.ProcessItemLocked(item, need_flush);
            inst.ForEachBackend([](Backend& backend) { backend.Flush(); });
        }
        return;
    }

    inst.Enqueue(std::move(item), log_level >= Level::Error);
}
} // namespace Common::Log
