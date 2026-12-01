// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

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

inline std::wstring GetScopedSingleInstanceMutexName() {
    return L"Global\\STORM_SWITCH_SingleInstanceMutex_" + ComputeInstallDirHashHex();
}

inline std::wstring GetScopedRestoreEventName() {
    return L"Global\\STORM_SWITCH_RestoreEvent_" + ComputeInstallDirHashHex();
}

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

} // namespace StormWin

#endif // _WIN32
