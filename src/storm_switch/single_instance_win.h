// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sddl.h>
#ifdef _MSC_VER
#pragma comment(lib, "advapi32.lib")
#endif

#include <cstdint>
#include <cstdio>
#include <string>

namespace StormWin {

/// Normalizes a Win32 executable path into a lowercase parent directory without trailing backslash.
inline std::wstring NormalizeExeParentDirLower(std::wstring path) {
    if (path.rfind(L"\\\\?\\UNC\\", 0) == 0) {
        path = L"\\\\" + path.substr(8);
    } else if (path.rfind(L"\\\\?\\", 0) == 0) {
        path = path.substr(4);
    }
    for (wchar_t& ch : path) {
        if (ch == L'/') {
            ch = L'\\';
        }
    }
    const size_t slash = path.find_last_of(L'\\');
    if (slash != std::wstring::npos) {
        path.resize(slash);
    }
    while (path.size() > 3 && path.back() == L'\\') {
        path.pop_back();
    }
    if (!path.empty()) {
        CharLowerBuffW(path.data(), static_cast<DWORD>(path.size()));
    }
    return path;
}

/// Returns the canonical lowercase installation directory of the running executable.
inline std::wstring GetCurrentInstallDirLower() {
    std::wstring buf(32768, L'\0');
    const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (len == 0 || len >= buf.size()) {
        return {};
    }
    buf.resize(len);
    return NormalizeExeParentDirLower(std::move(buf));
}

/// Computes a deterministic 64-bit FNV-1a hex digest of the lowercase installation directory.
inline std::wstring ComputeInstallDirHashHex() {
    const std::wstring dir = GetCurrentInstallDirLower();
    uint64_t hash = 14695981039346656037ULL;
    for (const wchar_t wc : dir) {
        hash ^= static_cast<uint16_t>(wc);
        hash *= 1099511628211ULL;
    }
    wchar_t hex[17]{};
    swprintf_s(hex, L"%016llX", static_cast<unsigned long long>(hash));
    return std::wstring(hex);
}

/// Optional isolation suffix for automated QA runs (empty for all normal user launches).
inline std::wstring GetInstanceScopeSuffix() {
    wchar_t buf[128]{};
    const DWORD len = GetEnvironmentVariableW(L"STORM_SWITCH_INSTANCE_SCOPE", buf, 128);
    if (len == 0 || len >= 128) {
        return {};
    }
    std::wstring sanitized;
    sanitized.reserve(48);
    for (DWORD i = 0; i < len && sanitized.size() < 48; ++i) {
        const wchar_t c = buf[i];
        if ((c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') ||
            (c >= L'0' && c <= L'9') || c == L'_' || c == L'-') {
            sanitized.push_back(c);
        }
    }
    if (sanitized.empty()) {
        return {};
    }
    return L"_" + sanitized;
}

inline std::wstring GetScopedSingleInstanceMutexName() {
    return L"Local\\STORM_SWITCH_SingleInstanceMutex" + GetInstanceScopeSuffix();
}

inline std::wstring GetScopedRestoreEventName() {
    return L"Local\\STORM_SWITCH_RestoreEvent" + GetInstanceScopeSuffix();
}

inline std::wstring GetScopedRestoreAckEventName() {
    return L"Local\\STORM_SWITCH_RestoreAckEvent" + GetInstanceScopeSuffix();
}

inline std::wstring GetScopedInstanceInfoMappingName() {
    return L"Local\\STORM_SWITCH_SingleInstanceInfo" + GetInstanceScopeSuffix();
}

inline std::wstring GetRestoreWindowMessageName() {
    return L"STORM_SWITCH_WM_RESTORE" + GetInstanceScopeSuffix();
}

inline constexpr ULONG_PTR kStormCopyDataBootRom = 0x5354524DULL; // "STRM"

struct SharedInstanceInfo {
    DWORD version;
    DWORD pid;
    uint64_t hwnd;
};

/// Restricted DACL granting full access only to Owner, Administrators, and SYSTEM (never NULL DACL).
struct RestrictedSecurityAttributes {
    SECURITY_ATTRIBUTES sa{};
    PSECURITY_DESCRIPTOR sd{nullptr};

    RestrictedSecurityAttributes() {
        // Owner (OW) + Builtin Administrators (BA) + Local System (SY)
        if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
                L"D:(A;;GA;;;OW)(A;;GA;;;BA)(A;;GA;;;SY)", SDDL_REVISION_1, &sd, nullptr)) {
            sa.nLength = sizeof(SECURITY_ATTRIBUTES);
            sa.lpSecurityDescriptor = sd;
            sa.bInheritHandle = FALSE;
        }
    }

    ~RestrictedSecurityAttributes() {
        if (sd != nullptr) {
            LocalFree(sd);
            sd = nullptr;
        }
    }

    RestrictedSecurityAttributes(const RestrictedSecurityAttributes&) = delete;
    RestrictedSecurityAttributes& operator=(const RestrictedSecurityAttributes&) = delete;

    LPSECURITY_ATTRIBUTES get() {
        return sd != nullptr ? &sa : nullptr;
    }
};

/// Returns true only if the top-level window belongs to an executable inside target_dir_lower.
inline bool DoesWindowBelongToInstallDir(HWND hwnd, const std::wstring& target_dir_lower) {
    if (target_dir_lower.empty()) {
        return true;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0) {
        return false;
    }
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) {
        return false;
    }
    std::wstring exe_path(32768, L'\0');
    DWORD len = static_cast<DWORD>(exe_path.size());
    const BOOL ok = QueryFullProcessImageNameW(proc, 0, exe_path.data(), &len);
    CloseHandle(proc);
    if (!ok || len == 0) {
        return false;
    }
    exe_path.resize(len);
    return NormalizeExeParentDirLower(std::move(exe_path)) == target_dir_lower;
}

/// Restores a hidden/minimized window and promotes it to the foreground reliably on Windows.
inline void ForceWindowToForeground(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) {
        return;
    }
    if (IsIconic(hwnd)) {
        ShowWindow(hwnd, SW_RESTORE);
    } else if (!IsWindowVisible(hwnd)) {
        ShowWindow(hwnd, SW_SHOW);
    }
    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
    if (GetForegroundWindow() == hwnd) {
        return;
    }

    const HWND fg_wnd = GetForegroundWindow();
    const DWORD fg_tid = fg_wnd ? GetWindowThreadProcessId(fg_wnd, nullptr) : 0;
    const DWORD cur_tid = GetCurrentThreadId();
    const bool attached = (fg_tid != 0 && fg_tid != cur_tid)
                              ? (AttachThreadInput(fg_tid, cur_tid, TRUE) != FALSE)
                              : false;

    const bool was_topmost = (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    if (!was_topmost) {
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    }
    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
    SetActiveWindow(hwnd);

    if (attached) {
        AttachThreadInput(fg_tid, cur_tid, FALSE);
    }
}

/// Fallback window lookup when shared-memory mapping is unavailable.
inline HWND FindFallbackExistingWindow(DWORD* out_pid) {
    if (out_pid) {
        *out_pid = 0;
    }
    struct RestoreSearchContext {
        HWND existing_wnd{nullptr};
        DWORD existing_pid{0};
        DWORD self_pid{GetCurrentProcessId()};
        bool filter_by_dir{false};
        std::wstring target_dir;
    } ctx{};
    ctx.filter_by_dir = !GetInstanceScopeSuffix().empty();
    if (ctx.filter_by_dir) {
        ctx.target_dir = GetCurrentInstallDirLower();
    }

    EnumWindows([](HWND hwnd, LPARAM lParam) -> BOOL {
        auto* search = reinterpret_cast<RestoreSearchContext*>(lParam);
        if (GetWindow(hwnd, GW_OWNER) != nullptr) {
            return TRUE;
        }
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid == 0 || pid == search->self_pid) {
            return TRUE;
        }
        wchar_t class_name[256]{};
        if (GetClassNameW(hwnd, class_name, 256) <= 0) {
            return TRUE;
        }
        if (wcsstr(class_name, L"Qt") == nullptr && wcsstr(class_name, L"QWindow") == nullptr) {
            return TRUE;
        }
        wchar_t title[256]{};
        if (GetWindowTextW(hwnd, title, 256) <= 0) {
            return TRUE;
        }
        if (wcsstr(title, L"STORM SWITCH") == nullptr) {
            return TRUE;
        }
        if (search->filter_by_dir && !DoesWindowBelongToInstallDir(hwnd, search->target_dir)) {
            return TRUE;
        }
        search->existing_wnd = hwnd;
        search->existing_pid = pid;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&ctx));

    if (out_pid) {
        *out_pid = ctx.existing_pid;
    }
    return ctx.existing_wnd;
}

namespace detail {

struct SingleInstanceHostState {
    HANDLE restore_event{nullptr};
    HANDLE restore_ack_event{nullptr};
    HANDLE info_mapping{nullptr};
};

inline SingleInstanceHostState& GetSingleInstanceHostState() {
    static SingleInstanceHostState s_host;
    return s_host;
}

struct ExitWatchdogState {
    HANDLE cancel_event{nullptr};
    HANDLE thread{nullptr};
    DWORD timeout_ms{7000};
    UINT exit_code{0};
};

inline ExitWatchdogState& GetExitWatchdogState() {
    static ExitWatchdogState s_state;
    return s_state;
}

inline DWORD WINAPI ExitWatchdogThreadProc(LPVOID param) {
    auto* state = static_cast<ExitWatchdogState*>(param);
    if (!state || !state->cancel_event) {
        return 0;
    }
    if (::WaitForSingleObject(state->cancel_event, state->timeout_ms) == WAIT_TIMEOUT) {
        ::TerminateProcess(::GetCurrentProcess(), state->exit_code);
    }
    return 0;
}

} // namespace detail

/// Arms a cancellable Win32 exit watchdog after configs and saves are flushed.
inline void ArmExitWatchdog(DWORD timeout_ms, UINT exit_code) {
    auto& state = detail::GetExitWatchdogState();
    if (state.thread != nullptr) {
        return;
    }
    if (!state.cancel_event) {
        state.cancel_event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    } else {
        ::ResetEvent(state.cancel_event);
    }
    if (!state.cancel_event) {
        return;
    }
    state.timeout_ms = timeout_ms;
    state.exit_code = exit_code;
    state.thread =
        ::CreateThread(nullptr, 0, detail::ExitWatchdogThreadProc, &state, 0, nullptr);
}

/// Cancels an armed close-event exit watchdog when main() proceeds cleanly to teardown.
inline void CancelExitWatchdog() {
    auto& state = detail::GetExitWatchdogState();
    if (state.cancel_event) {
        ::SetEvent(state.cancel_event);
    }
    if (state.thread) {
        ::WaitForSingleObject(state.thread, 1000);
        ::CloseHandle(state.thread);
        state.thread = nullptr;
    }
    if (state.cancel_event) {
        ::CloseHandle(state.cancel_event);
        state.cancel_event = nullptr;
    }
}

/// Initializes primary instance IPC objects (auto-reset wake event, ack event, shared HWND mapping).
inline void InitPrimaryInstanceIpc() {
    auto& host = detail::GetSingleInstanceHostState();
    RestrictedSecurityAttributes rsa;
    LPSECURITY_ATTRIBUTES psa = rsa.get();

    if (!host.restore_event) {
        const std::wstring name = GetScopedRestoreEventName();
        host.restore_event = CreateEventW(psa, FALSE, FALSE, name.c_str());
    }
    if (!host.restore_ack_event) {
        const std::wstring name = GetScopedRestoreAckEventName();
        host.restore_ack_event = CreateEventW(psa, FALSE, FALSE, name.c_str());
    }
    if (!host.info_mapping) {
        const std::wstring name = GetScopedInstanceInfoMappingName();
        host.info_mapping = CreateFileMappingW(
            INVALID_HANDLE_VALUE, psa, PAGE_READWRITE, 0, sizeof(SharedInstanceInfo), name.c_str());
        if (host.info_mapping) {
            if (auto* view = static_cast<SharedInstanceInfo*>(
                    MapViewOfFile(host.info_mapping, FILE_MAP_WRITE, 0, 0, sizeof(SharedInstanceInfo)))) {
                view->version = 1;
                view->pid = GetCurrentProcessId();
                view->hwnd = 0;
                UnmapViewOfFile(view);
            }
        }
    }
}

/// Publishes the live primary MainWindow HWND for cross-process wake and fallback restore.
inline void UpdatePrimaryInstanceHwnd(HWND hwnd) {
    auto& host = detail::GetSingleInstanceHostState();
    if (!host.info_mapping) {
        return;
    }
    if (auto* view = static_cast<SharedInstanceInfo*>(
            MapViewOfFile(host.info_mapping, FILE_MAP_WRITE, 0, 0, sizeof(SharedInstanceInfo)))) {
        view->version = 1;
        view->pid = GetCurrentProcessId();
        view->hwnd = reinterpret_cast<uint64_t>(hwnd);
        UnmapViewOfFile(view);
    }
}

inline HANDLE GetPrimaryRestoreEventHandle() {
    return detail::GetSingleInstanceHostState().restore_event;
}

inline HANDLE GetPrimaryRestoreAckEventHandle() {
    return detail::GetSingleInstanceHostState().restore_ack_event;
}

inline void SignalRestoreAck() {
    if (HANDLE hAck = detail::GetSingleInstanceHostState().restore_ack_event) {
        SetEvent(hAck);
    }
}

/// Closes primary instance IPC handles. Detach QWinEventNotifier before calling this.
inline void ShutdownPrimaryInstanceIpc() {
    auto& host = detail::GetSingleInstanceHostState();
    if (host.info_mapping) {
        CloseHandle(host.info_mapping);
        host.info_mapping = nullptr;
    }
    if (host.restore_ack_event) {
        CloseHandle(host.restore_ack_event);
        host.restore_ack_event = nullptr;
    }
    if (host.restore_event) {
        CloseHandle(host.restore_event);
        host.restore_event = nullptr;
    }
}

/// Signals the existing primary instance to restore from tray/taskbar (and optionally boot a ROM
/// forwarded via WM_COPYDATA) while verifying process identity before sending window messages.
inline void WakeExistingInstance(const std::wstring& rom_path = {}) {
    DWORD target_pid = 0;
    HWND target_hwnd = nullptr;
    const std::wstring current_dir = GetCurrentInstallDirLower();

    const std::wstring mapping_name = GetScopedInstanceInfoMappingName();
    if (HANDLE hMap = OpenFileMappingW(FILE_MAP_READ, FALSE, mapping_name.c_str())) {
        if (const auto* view = static_cast<const SharedInstanceInfo*>(
                MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, sizeof(SharedInstanceInfo)))) {
            if (view->version == 1) {
                HWND candidate = reinterpret_cast<HWND>(static_cast<uintptr_t>(view->hwnd));
                if (candidate && IsWindow(candidate) &&
                    DoesWindowBelongToInstallDir(candidate, current_dir)) {
                    target_pid = view->pid;
                    target_hwnd = candidate;
                }
            }
            UnmapViewOfFile(view);
        }
        CloseHandle(hMap);
    }

    if (!target_hwnd || !IsWindow(target_hwnd)) {
        DWORD fallback_pid = 0;
        target_hwnd = FindFallbackExistingWindow(&fallback_pid);
        if (target_pid == 0) {
            target_pid = fallback_pid;
        }
    }

    AllowSetForegroundWindow(ASFW_ANY);
    if (target_pid != 0) {
        AllowSetForegroundWindow(target_pid);
    }

    const std::wstring ack_name = GetScopedRestoreAckEventName();
    HANDLE hAck = OpenEventW(SYNCHRONIZE | EVENT_MODIFY_STATE, FALSE, ack_name.c_str());
    if (hAck) {
        ResetEvent(hAck);
    }

    const std::wstring restore_name = GetScopedRestoreEventName();
    HANDLE hRestore = OpenEventW(EVENT_MODIFY_STATE, FALSE, restore_name.c_str());
    bool event_signaled = false;
    if (hRestore) {
        event_signaled = (SetEvent(hRestore) != FALSE);
        CloseHandle(hRestore);
    }

    if (!rom_path.empty() && target_hwnd && IsWindow(target_hwnd) &&
        rom_path.size() <= 32760) {
        COPYDATASTRUCT cds{};
        cds.dwData = kStormCopyDataBootRom;
        cds.cbData = static_cast<DWORD>((rom_path.size() + 1) * sizeof(wchar_t));
        cds.lpData = const_cast<wchar_t*>(rom_path.c_str());
        DWORD_PTR send_result = 0;
        SendMessageTimeoutW(target_hwnd, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cds),
                            SMTO_ABORTIFHUNG, 2000, &send_result);
    }

    const UINT wm_restore = RegisterWindowMessageW(GetRestoreWindowMessageName().c_str());
    bool message_posted = false;
    if (!event_signaled && target_hwnd && IsWindow(target_hwnd) && wm_restore != 0) {
        message_posted = (PostMessageW(target_hwnd, wm_restore, 0, 0) != FALSE);
    }

    bool acknowledged = false;
    if (hAck && (event_signaled || message_posted)) {
        acknowledged = (WaitForSingleObject(hAck, 400) == WAIT_OBJECT_0);
    }

    if (!acknowledged && target_hwnd && IsWindow(target_hwnd)) {
        if (!message_posted && wm_restore != 0) {
            message_posted = (PostMessageW(target_hwnd, wm_restore, 0, 0) != FALSE);
            if (hAck && message_posted) {
                acknowledged = (WaitForSingleObject(hAck, 150) == WAIT_OBJECT_0);
            } else {
                Sleep(150);
            }
        }
        if (!acknowledged && (!IsWindowVisible(target_hwnd) || IsIconic(target_hwnd))) {
            ShowWindow(target_hwnd, IsIconic(target_hwnd) ? SW_RESTORE : SW_SHOW);
            ForceWindowToForeground(target_hwnd);
        }
    }

    if (hAck) {
        CloseHandle(hAck);
    }
}

} // namespace StormWin

#endif // _WIN32
