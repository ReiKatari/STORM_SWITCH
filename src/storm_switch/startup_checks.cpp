// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2022 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// Don't move this! put it below and MSVC will get angry!
#include "common/logging.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

#ifdef _WIN32
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <processthreadsapi.h>
#include <windows.h>
#include "common/fs/path_util.h"
#else
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <errno.h>
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>
#endif

#include <fmt/core.h>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include "common/fs/path_util.h"
#include "video_core/vulkan_common/vulkan_instance.h"
#include "video_core/vulkan_common/vulkan_library.h"
#include "storm_switch/startup_checks.h"

namespace {

bool ReadVulkanStamp(const std::filesystem::path& stamp_path, std::string& out_stamp) {
    std::error_code ec;
    if (stamp_path.empty() || !std::filesystem::exists(stamp_path, ec)) {
        return false;
    }
    std::ifstream file(stamp_path);
    if (!file.is_open()) {
        return false;
    }
    std::string line;
    if (std::getline(file, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) {
            line.pop_back();
        }
        out_stamp = line;
        return !out_stamp.empty();
    }
    return false;
}

void WriteVulkanStamp(const std::filesystem::path& stamp_path, const std::string& sig) {
    if (stamp_path.empty() || sig.empty()) {
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(stamp_path.parent_path(), ec);
    if (ec) {
        return;
    }
    std::ofstream file(stamp_path, std::ios::trunc);
    if (file.is_open()) {
        file << sig << '\n';
    }
}

std::string HashFnv1aHex(const void* data, size_t size_bytes) {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < size_bytes; ++i) {
        hash ^= bytes[i];
        hash *= 0x100000001b3ULL;
    }
    return fmt::format("{:016x}", hash);
}

} // anonymous namespace

#ifdef _WIN32
namespace {

std::filesystem::path GetVulkanStampPath(const char* arg0) {
    std::error_code ec;
    std::filesystem::path exe_dir;
    const std::wstring exe_path = GetExecutablePathW();
    if (!exe_path.empty()) {
        exe_dir = std::filesystem::path(exe_path).parent_path();
    } else if (arg0 && *arg0) {
        exe_dir = std::filesystem::u8path(arg0).parent_path();
    }

    // 1. Portable mode: check if user folder exists next to executable
    if (!exe_dir.empty()) {
        const auto portable_user = exe_dir / L"user";
        if (std::filesystem::is_directory(portable_user, ec)) {
            return portable_user / L"cache" / L"vulkan_check_ok.stamp";
        }
    }

    // 2. Check Common::FS::GetEdenPath if initialized
    try {
        const auto& eden_cache = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir);
        if (!eden_cache.empty()) {
            return eden_cache / "vulkan_check_ok.stamp";
        }
    } catch (const std::exception& e) {
        LOG_WARNING(Frontend, "StartupChecks: failed to resolve Eden CacheDir: {}", e.what());
    }

    // 3. Fallback to %APPDATA%/storm_switch/cache/vulkan_check_ok.stamp
    const wchar_t* appdata = _wgetenv(L"APPDATA");
    if (appdata && *appdata) {
        return std::filesystem::path(appdata) / L"storm_switch" / L"cache" / L"vulkan_check_ok.stamp";
    }

    if (!exe_dir.empty()) {
        return exe_dir / L"cache" / L"vulkan_check_ok.stamp";
    }

    return {};
}

std::string GetVulkanDllSignature() {
    wchar_t sys_dir[MAX_PATH];
    std::wstring vk_dll_path;
    if (GetSystemDirectoryW(sys_dir, MAX_PATH) > 0) {
        vk_dll_path = std::wstring(sys_dir) + L"\\vulkan-1.dll";
    } else {
        vk_dll_path = L"C:\\Windows\\System32\\vulkan-1.dll";
    }

    WIN32_FILE_ATTRIBUTE_DATA attr;
    if (!GetFileAttributesExW(vk_dll_path.c_str(), GetFileExInfoStandard, &attr)) {
        return {};
    }

    ULARGE_INTEGER file_size;
    file_size.HighPart = attr.nFileSizeHigh;
    file_size.LowPart = attr.nFileSizeLow;

    ULARGE_INTEGER mtime;
    mtime.HighPart = attr.ftLastWriteTime.dwHighDateTime;
    mtime.LowPart = attr.ftLastWriteTime.dwLowDateTime;

    return fmt::format("{}:{}", file_size.QuadPart, mtime.QuadPart);
}

// A-03: the cached "Vulkan works" stamp must also change when the GPU driver changes, not only
// when vulkan-1.dll (the loader) changes. Otherwise a driver update that breaks Vulkan skips the
// child-process check and the emulator crashes on start.
std::wstring ReadRegistryText(HKEY root, const wchar_t* sub_key, const wchar_t* value_name) {
    DWORD size = 0;
    constexpr DWORD flags = RRF_RT_REG_SZ | RRF_RT_REG_MULTI_SZ | RRF_RT_REG_EXPAND_SZ |
                            RRF_NOEXPAND | RRF_SUBKEY_WOW6464KEY;
    if (RegGetValueW(root, sub_key, value_name, flags, nullptr, nullptr, &size) != ERROR_SUCCESS ||
        size == 0) {
        return {};
    }
    std::wstring text(size / sizeof(wchar_t) + 1, L'\0');
    DWORD read_size = static_cast<DWORD>(text.size() * sizeof(wchar_t));
    if (RegGetValueW(root, sub_key, value_name, flags, nullptr, text.data(), &read_size) !=
        ERROR_SUCCESS) {
        return {};
    }
    text.resize(read_size / sizeof(wchar_t));
    return text;
}

std::wstring ReadEnvVarW(const wchar_t* name) {
    const DWORD len = GetEnvironmentVariableW(name, nullptr, 0);
    if (len == 0) {
        return {};
    }
    std::wstring val(len, L'\0');
    const DWORD got = GetEnvironmentVariableW(name, val.data(), len);
    if (got == 0 || got >= len) {
        return {};
    }
    val.resize(got);
    return val;
}

void AppendFileStamp(std::wstring& out, const std::filesystem::path& path) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec) {
        out += L"|missing";
        return;
    }
    const auto mtime = std::filesystem::last_write_time(path, ec);
    out += L'|';
    out += std::to_wstring(size);
    out += L'|';
    out += ec ? std::wstring{L"0"} : std::to_wstring(mtime.time_since_epoch().count());
}

void CollectRegistryDriverState(std::wstring& out, bool include_manifest_file_stamps) {
    for (const wchar_t* env_name : {L"VK_ICD_FILENAMES", L"VK_DRIVER_FILES", L"VK_ADD_DRIVER_FILES"}) {
        const std::wstring v = ReadEnvVarW(env_name);
        if (!v.empty()) {
            out += env_name;
            out += L'=';
            out += v;
            out += L';';
        }
    }

    // 1. Registered Vulkan ICD manifests (64-bit registry view).
    HKEY drivers_key{};
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Khronos\\Vulkan\\Drivers", 0,
                      KEY_READ | KEY_WOW64_64KEY, &drivers_key) == ERROR_SUCCESS) {
        for (DWORD index = 0;; ++index) {
            std::array<wchar_t, 2048> name{};
            DWORD name_len = static_cast<DWORD>(name.size());
            DWORD type = 0;
            DWORD enabled = 0;
            DWORD enabled_size = sizeof(enabled);
            const LSTATUS status =
                RegEnumValueW(drivers_key, index, name.data(), &name_len, nullptr, &type,
                              reinterpret_cast<LPBYTE>(&enabled), &enabled_size);
            if (status == ERROR_NO_MORE_ITEMS) {
                break;
            }
            if (status != ERROR_SUCCESS) {
                continue;
            }
            const std::wstring manifest(name.data(), name_len);
            out += manifest;
            out += L'=';
            out += (type == REG_DWORD) ? std::to_wstring(enabled) : std::wstring{L"?"};
            if (include_manifest_file_stamps) {
                AppendFileStamp(out, std::filesystem::path(manifest));
            }
            out += L';';
        }
        RegCloseKey(drivers_key);
    }

    // 2. Display adapters: installed driver version, date, and published Vulkan ICD names.
    constexpr wchar_t display_class[] =
        L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}";
    HKEY class_key{};
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, display_class, 0, KEY_READ | KEY_WOW64_64KEY,
                      &class_key) == ERROR_SUCCESS) {
        for (DWORD index = 0;; ++index) {
            std::array<wchar_t, 256> sub_key{};
            DWORD sub_key_len = static_cast<DWORD>(sub_key.size());
            const LSTATUS status = RegEnumKeyExW(class_key, index, sub_key.data(), &sub_key_len,
                                                 nullptr, nullptr, nullptr, nullptr);
            if (status == ERROR_NO_MORE_ITEMS) {
                break;
            }
            if (status != ERROR_SUCCESS) {
                continue;
            }
            for (const wchar_t* value_name :
                 {L"MatchingDeviceId", L"DriverVersion", L"DriverDate", L"VulkanDriverName"}) {
                out += ReadRegistryText(class_key, sub_key.data(), value_name);
                out += L'|';
            }
            out += L';';
        }
        RegCloseKey(class_key);
    }
}

// M-10: Fast registry-only signature computed BEFORE touching ICD JSON manifests on disk.
std::string GetVulkanFastRegistrySignature() {
    const std::string loader_sig = GetVulkanDllSignature();
    if (loader_sig.empty()) {
        return {};
    }
    std::wstring reg_data;
    CollectRegistryDriverState(reg_data, false);
    if (reg_data.empty()) {
        return {};
    }
    return fmt::format("{};reg={}", loader_sig,
                       HashFnv1aHex(reg_data.data(), reg_data.size() * sizeof(wchar_t)));
}

std::string GetVulkanDriverSignature() {
    std::wstring data;
    CollectRegistryDriverState(data, true);
    if (data.empty()) {
        return {};
    }
    return HashFnv1aHex(data.data(), data.size() * sizeof(wchar_t));
}

// Full stamp signature: Vulkan loader file plus GPU driver state and ICD file stamps.
std::string GetVulkanSignature() {
    const std::string loader_sig = GetVulkanDllSignature();
    if (loader_sig.empty()) {
        return {};
    }
    const std::string driver_sig = GetVulkanDriverSignature();
    return driver_sig.empty() ? loader_sig : fmt::format("{};drv={}", loader_sig, driver_sig);
}

} // anonymous namespace
#else
namespace {

std::filesystem::path GetUnixVulkanStampPath(const char* arg0) {
    std::error_code ec;
    if (arg0 && *arg0) {
        const std::filesystem::path exe_dir = std::filesystem::path(arg0).parent_path();
        if (!exe_dir.empty()) {
            const auto portable_user = exe_dir / "user";
            if (std::filesystem::is_directory(portable_user, ec)) {
                return portable_user / "cache" / "vulkan_check_ok.stamp";
            }
        }
    }

    try {
        const auto& eden_cache = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir);
        if (!eden_cache.empty()) {
            return eden_cache / "vulkan_check_ok.stamp";
        }
    } catch (const std::exception& e) {
        LOG_WARNING(Frontend, "StartupChecks: failed to resolve Eden CacheDir: {}", e.what());
    }

    if (const char* xdg_cache = std::getenv("XDG_CACHE_HOME"); xdg_cache && *xdg_cache) {
        return std::filesystem::path(xdg_cache) / "storm_switch" / "vulkan_check_ok.stamp";
    }
    if (const char* home = std::getenv("HOME"); home && *home) {
#ifdef __APPLE__
        return std::filesystem::path(home) / "Library" / "Caches" / "storm_switch" /
               "vulkan_check_ok.stamp";
#else
        return std::filesystem::path(home) / ".cache" / "storm_switch" / "vulkan_check_ok.stamp";
#endif
    }
    return {};
}

bool AppendUnixFileStamp(std::string& out, const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) {
        return false;
    }
    const auto size = std::filesystem::file_size(path, ec);
    if (ec) {
        return false;
    }
    const auto mtime = std::filesystem::last_write_time(path, ec);
    out += path.string();
    out += '|';
    out += std::to_string(size);
    out += '|';
    out += ec ? std::string{"0"} : std::to_string(mtime.time_since_epoch().count());
    out += ';';
    return true;
}

std::string ExtractIcdLibraryPath(const std::filesystem::path& icd_json) {
    std::ifstream file(icd_json, std::ios::binary);
    if (!file.is_open()) {
        return {};
    }
    std::string buf(8192, '\0');
    file.read(buf.data(), static_cast<std::streamsize>(buf.size()));
    buf.resize(static_cast<size_t>(file.gcount()));
    const auto key_pos = buf.find("\"library_path\"");
    if (key_pos == std::string::npos) {
        return {};
    }
    const auto colon_pos = buf.find(':', key_pos + 14);
    if (colon_pos == std::string::npos) {
        return {};
    }
    const auto q1 = buf.find('"', colon_pos + 1);
    if (q1 == std::string::npos) {
        return {};
    }
    const auto q2 = buf.find('"', q1 + 1);
    if (q2 == std::string::npos || q2 <= q1 + 1) {
        return {};
    }
    return buf.substr(q1 + 1, q2 - q1 - 1);
}

std::string GetUnixVulkanSignature() {
    std::string data;
    std::vector<std::filesystem::path> icd_files;

    auto collect_icd_dir = [&icd_files](const std::filesystem::path& dir) {
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec)) {
            return;
        }
        for (const auto& entry : std::filesystem::directory_iterator(
                 dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
            if (ec) {
                break;
            }
            if (entry.is_regular_file(ec) && entry.path().extension() == ".json") {
                icd_files.push_back(entry.path());
            }
        }
    };

    for (const char* env_name :
         {"VK_ICD_FILENAMES", "VK_DRIVER_FILES", "VK_ADD_DRIVER_FILES", "VK_LAYER_PATH"}) {
        if (const char* val = std::getenv(env_name); val && *val) {
            data += env_name;
            data += '=';
            data += val;
            data += ';';
            if (std::strcmp(env_name, "VK_LAYER_PATH") != 0) {
                std::string_view sv{val};
                while (!sv.empty()) {
                    const size_t sep = sv.find(':');
                    const std::string_view item =
                        (sep == std::string_view::npos) ? sv : sv.substr(0, sep);
                    if (!item.empty()) {
                        const std::filesystem::path p{item};
                        std::error_code ec;
                        if (std::filesystem::is_directory(p, ec)) {
                            collect_icd_dir(p);
                        } else {
                            icd_files.push_back(p);
                        }
                    }
                    if (sep == std::string_view::npos) {
                        break;
                    }
                    sv.remove_prefix(sep + 1);
                }
            }
        }
    }

    for (const char* dir_path : {"/usr/share/vulkan/icd.d", "/usr/local/share/vulkan/icd.d",
                                 "/etc/vulkan/icd.d", "/etc/xdg/vulkan/icd.d",
                                 "/run/host/usr/share/vulkan/icd.d"}) {
        collect_icd_dir(dir_path);
    }
    if (const char* home = std::getenv("HOME"); home && *home) {
        collect_icd_dir(std::filesystem::path(home) / ".local" / "share" / "vulkan" / "icd.d");
    }
#ifdef __APPLE__
    collect_icd_dir("/opt/homebrew/share/vulkan/icd.d");
#endif

    std::sort(icd_files.begin(), icd_files.end());
    icd_files.erase(std::unique(icd_files.begin(), icd_files.end()), icd_files.end());

    bool has_any_stamp = false;
    for (const auto& icd : icd_files) {
        if (AppendUnixFileStamp(data, icd)) {
            has_any_stamp = true;
            const std::string lib_str = ExtractIcdLibraryPath(icd);
            if (!lib_str.empty()) {
                std::filesystem::path lib_path(lib_str);
                if (lib_path.is_relative() && lib_str.find('/') != std::string::npos) {
                    lib_path = icd.parent_path() / lib_path;
                }
                if (lib_path.is_absolute()) {
                    AppendUnixFileStamp(data, lib_path);
                } else {
                    for (const char* lib_dir : {"/usr/lib", "/usr/lib64",
                                                "/usr/lib/x86_64-linux-gnu",
                                                "/usr/lib/aarch64-linux-gnu", "/usr/local/lib",
                                                "/opt/homebrew/lib"}) {
                        if (AppendUnixFileStamp(data, std::filesystem::path(lib_dir) / lib_path)) {
                            break;
                        }
                    }
                }
            }
        }
    }

#ifdef __APPLE__
    for (const char* loader_path :
         {"/usr/local/lib/libvulkan.1.dylib", "/opt/homebrew/lib/libvulkan.1.dylib",
          "/usr/local/lib/libMoltenVK.dylib", "/opt/homebrew/lib/libMoltenVK.dylib"}) {
        if (AppendUnixFileStamp(data, loader_path)) {
            has_any_stamp = true;
        }
    }
#else
    for (const char* loader_path :
         {"/usr/lib/libvulkan.so.1", "/usr/lib64/libvulkan.so.1",
          "/usr/lib/x86_64-linux-gnu/libvulkan.so.1",
          "/usr/lib/aarch64-linux-gnu/libvulkan.so.1", "/usr/local/lib/libvulkan.so.1"}) {
        if (AppendUnixFileStamp(data, loader_path)) {
            has_any_stamp = true;
        }
    }
    if (std::ifstream nvidia_ver("/sys/module/nvidia/version"); nvidia_ver.is_open()) {
        std::string line;
        if (std::getline(nvidia_ver, line) && !line.empty()) {
            data += "nvidia=";
            data += line;
            data += ';';
            has_any_stamp = true;
        }
    }
#endif

    if (!has_any_stamp || data.empty()) {
        return {};
    }
    return fmt::format("unix:{}", HashFnv1aHex(data.data(), data.size()));
}

} // anonymous namespace
#endif

namespace {

std::string_view TrimIniToken(std::string_view text) {
    constexpr std::string_view whitespace{" \t\r\n"};
    const auto first = text.find_first_not_of(whitespace);
    if (first == std::string_view::npos) {
        return {};
    }
    const auto last = text.find_last_not_of(whitespace);
    text = text.substr(first, last - first + 1);
    if (text.size() >= 2 && text.front() == '"' && text.back() == '"') {
        text = text.substr(1, text.size() - 2);
    }
    return text;
}

std::optional<bool> ParseIniBool(std::string_view text) {
    std::string value(TrimIniToken(text));
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (value == "true" || value == "1" || value == "yes" || value == "on") {
        return true;
    }
    if (value == "false" || value == "0" || value == "no" || value == "off") {
        return false;
    }
    return std::nullopt;
}

} // anonymous namespace

bool ReadPerformVulkanCheckSetting(bool fallback) {
    // A-02: the Qt configuration is loaded later by MainWindow, so the startup Vulkan check
    // reads its own key directly from qt-config.ini. Format written by FrontendCommon::Config:
    //   [Debugging]
    //   perform_vulkan_check\default=false
    //   perform_vulkan_check=false
    std::filesystem::path config_file;
    try {
        config_file = Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "qt-config.ini";
    } catch (const std::exception& e) {
        LOG_WARNING(Frontend, "StartupChecks: failed to resolve qt-config.ini path: {}", e.what());
        return fallback;
    }

    std::error_code ec;
    if (config_file.empty() || !std::filesystem::is_regular_file(config_file, ec)) {
        return fallback;
    }

    std::ifstream file(config_file, std::ios::binary);
    if (!file.is_open()) {
        return fallback;
    }

    constexpr std::string_view section_name{"[Debugging]"};
    constexpr std::string_view value_key{"perform_vulkan_check"};
    constexpr std::string_view default_key{"perform_vulkan_check\\default"};

    bool in_section = false;
    bool first_line = true;
    std::optional<bool> is_default;
    std::optional<bool> value;
    std::string line;
    while (std::getline(file, line)) {
        std::string_view view{line};
        if (first_line) {
            first_line = false;
            if (view.size() >= 3 && static_cast<unsigned char>(view[0]) == 0xEF &&
                static_cast<unsigned char>(view[1]) == 0xBB &&
                static_cast<unsigned char>(view[2]) == 0xBF) {
                view.remove_prefix(3);
            }
        }
        view = TrimIniToken(view);
        if (view.empty() || view.front() == ';' || view.front() == '#') {
            continue;
        }
        if (view.front() == '[') {
            in_section = (view == section_name);
            continue;
        }
        if (!in_section) {
            continue;
        }
        const auto separator = view.find('=');
        if (separator == std::string_view::npos) {
            continue;
        }
        const std::string_view key = TrimIniToken(view.substr(0, separator));
        const std::string_view raw_value = view.substr(separator + 1);
        if (key == default_key) {
            is_default = ParseIniBool(raw_value);
        } else if (key == value_key) {
            value = ParseIniBool(raw_value);
        }
    }

    if (is_default.value_or(false)) {
        return fallback;
    }
    return value.value_or(fallback);
}

void CheckVulkan() {
    // Just start the Vulkan loader, this will crash if something is wrong
    try {
        Vulkan::vk::InstanceDispatch dld;
        const auto library = Vulkan::OpenLibrary();
        const Vulkan::vk::Instance instance =
            Vulkan::CreateInstance(*library, dld, VK_API_VERSION_1_1);

    } catch (const Vulkan::vk::Exception& exception) {
        fmt::print(stderr, "Failed to initialize Vulkan: {}\n", exception.what());
    }
}

bool CheckEnvVars(bool* is_child) {
#ifdef _WIN32
    // Check environment variable to see if we are the child
    char variable_contents[8];
    const DWORD startup_check_var =
        GetEnvironmentVariableA(STARTUP_CHECK_ENV_VAR, variable_contents, 8);
    if (startup_check_var > 0 && std::strncmp(variable_contents, ENV_VAR_ENABLED_TEXT, 8) == 0) {
        SetEnvironmentVariableA(STARTUP_CHECK_ENV_VAR, nullptr);
        CheckVulkan();
        return true;
    }

    // Don't perform startup checks if we are a child process
    char is_child_s[8];
    const DWORD is_child_len = GetEnvironmentVariableA(IS_CHILD_ENV_VAR, is_child_s, 8);
    if (is_child_len > 0 && std::strncmp(is_child_s, ENV_VAR_ENABLED_TEXT, 8) == 0) {
        *is_child = true;
        return false;
    }
#else
    const char* startup_check_var = getenv(STARTUP_CHECK_ENV_VAR);
    if (startup_check_var != nullptr &&
        std::strncmp(startup_check_var, ENV_VAR_ENABLED_TEXT, 8) == 0) {
        unsetenv(STARTUP_CHECK_ENV_VAR);
        CheckVulkan();
        return true;
    }
#endif
    return false;
}

bool StartupChecks(const char* arg0, bool* has_broken_vulkan, bool perform_vulkan_check) {
#ifdef _WIN32
    if (perform_vulkan_check) {
        const std::filesystem::path stamp_path = GetVulkanStampPath(arg0);
        const std::string fast_sig = GetVulkanFastRegistrySignature();

        if (!stamp_path.empty() && !fast_sig.empty()) {
            std::string cached_stamp;
            if (ReadVulkanStamp(stamp_path, cached_stamp)) {
                const size_t sep = cached_stamp.find('|');
                const std::string_view cached_fast =
                    (sep == std::string::npos) ? std::string_view{cached_stamp}
                                               : std::string_view{cached_stamp}.substr(0, sep);
                if (cached_fast == fast_sig) {
                    // Instant cached path: fast registry signature matches prior healthy Vulkan boot
                    if (has_broken_vulkan) {
                        *has_broken_vulkan = false;
                    }
                    return false;
                }
            }
        }

        const std::string current_sig = GetVulkanSignature();

        SetEnvironmentVariableA(STARTUP_CHECK_ENV_VAR, ENV_VAR_ENABLED_TEXT);
        SetEnvironmentVariableA(IS_CHILD_ENV_VAR, ENV_VAR_ENABLED_TEXT);

        // Spawn child process that performs Vulkan check
        PROCESS_INFORMATION process_info;
        std::memset(&process_info, '\0', sizeof(process_info));

        if (SpawnChild(arg0, &process_info, 0)) {
            // A-03: a hung driver must not hang the emulator launch forever. Instance creation
            // takes well under a second on a working system; after the timeout the child is
            // terminated and Vulkan is treated as broken (the UI falls back to OpenGL).
            constexpr DWORD VULKAN_CHECK_TIMEOUT_MS = 8000;
            const DWORD wait_result =
                WaitForSingleObject(process_info.hProcess, VULKAN_CHECK_TIMEOUT_MS);
            DWORD exit_code = STILL_ACTIVE;
            if (wait_result == WAIT_TIMEOUT) {
                fmt::print(stderr, "Vulkan startup check did not finish in {} ms, terminating it\n",
                           VULKAN_CHECK_TIMEOUT_MS);
                TerminateProcess(process_info.hProcess, 1);
                WaitForSingleObject(process_info.hProcess, 2000);
                exit_code = 1;
            } else if (wait_result != WAIT_OBJECT_0) {
                fmt::print(stderr, "WaitForSingleObject failed with error {}\n", GetLastError());
                exit_code = 0;
            } else {
                const int err = GetExitCodeProcess(process_info.hProcess, &exit_code);
                if (err == 0) {
                    fmt::print(stderr, "GetExitCodeProcess failed with error {}\n",
                               GetLastError());
                }
            }

            // Vulkan is broken if the child crashed or hung (return value is not zero)
            if (has_broken_vulkan) {
                *has_broken_vulkan = (exit_code != 0);
            }

            if (wait_result == WAIT_OBJECT_0 && exit_code == 0 && !stamp_path.empty() &&
                !fast_sig.empty()) {
                const std::string combined =
                    current_sig.empty() ? fast_sig : fmt::format("{}|{}", fast_sig, current_sig);
                WriteVulkanStamp(stamp_path, combined);
            } else if (has_broken_vulkan && *has_broken_vulkan && !stamp_path.empty()) {
                std::error_code ec;
                std::filesystem::remove(stamp_path, ec);
            }

            if (CloseHandle(process_info.hProcess) == 0) {
                fmt::print(stderr, "CloseHandle failed with error {}\n", GetLastError());
            }
            if (CloseHandle(process_info.hThread) == 0) {
                fmt::print(stderr, "CloseHandle failed with error {}\n", GetLastError());
            }
        } else {
            if (has_broken_vulkan) {
                *has_broken_vulkan = false;
            }
        }

        SetEnvironmentVariableA(STARTUP_CHECK_ENV_VAR, nullptr);
        SetEnvironmentVariableA(IS_CHILD_ENV_VAR, nullptr);
    }

#else
    if (perform_vulkan_check) {
        const std::filesystem::path stamp_path = GetUnixVulkanStampPath(arg0);
        const std::string current_sig = GetUnixVulkanSignature();
        if (!stamp_path.empty() && !current_sig.empty()) {
            std::string cached_sig;
            if (ReadVulkanStamp(stamp_path, cached_sig) && cached_sig == current_sig) {
                if (has_broken_vulkan) {
                    *has_broken_vulkan = false;
                }
                return false;
            }
        }

        const int env_var_set = setenv(STARTUP_CHECK_ENV_VAR, ENV_VAR_ENABLED_TEXT, 1);
        if (env_var_set == -1) {
            const int err = errno;
            fmt::print(stderr, "setenv failed to set {} with error {}\n", STARTUP_CHECK_ENV_VAR,
                       err);
            return false;
        }

        const pid_t pid = SpawnChild(arg0);
        if (pid == -1) {
            unsetenv(STARTUP_CHECK_ENV_VAR);
            return false;
        }

        // Get exit code from child process
        int status = 0;
        const int r_val = waitpid(pid, &status, 0);
        if (r_val == -1) {
            const int err = errno;
            fmt::print(stderr, "wait failed with error {}\n", err);
            unsetenv(STARTUP_CHECK_ENV_VAR);
            return false;
        }
        // Vulkan is broken if the child crashed (return value is not zero)
        const bool broken = (status != 0);
        if (has_broken_vulkan) {
            *has_broken_vulkan = broken;
        }
        if (!broken && !stamp_path.empty() && !current_sig.empty()) {
            WriteVulkanStamp(stamp_path, current_sig);
        } else if (broken && !stamp_path.empty()) {
            std::error_code ec;
            std::filesystem::remove(stamp_path, ec);
        }

        const int env_var_cleared = unsetenv(STARTUP_CHECK_ENV_VAR);
        if (env_var_cleared == -1) {
            const int err = errno;
            fmt::print(stderr, "unsetenv failed to clear {} with error {}\n", STARTUP_CHECK_ENV_VAR,
                       err);
        }
    }
#endif
    return false;
}

#ifdef _WIN32
std::wstring GetExecutablePathW() {
    // A-04: GetModuleFileNameW with a growing buffer: works for paths with characters outside
    // the ANSI code page and for paths longer than MAX_PATH (the manifest is longPathAware).
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (len == 0) {
            return {};
        }
        if (len < path.size()) {
            path.resize(len);
            return path;
        }
        if (path.size() >= 32768) {
            return {};
        }
        path.resize(path.size() * 2);
    }
}

bool SpawnChild(const char* arg0, PROCESS_INFORMATION* pi, int flags) {
    STARTUPINFOW startup_info;

    std::memset(&startup_info, '\0', sizeof(startup_info));
    startup_info.cb = sizeof(startup_info);

    // A-04: argv[0] is encoded in the ANSI code page and loses characters outside it, so the
    // child is started from the real module path. argv[0] is only a fallback.
    std::wstring exe_path = GetExecutablePathW();
    if (exe_path.empty() && arg0 && *arg0) {
        const int wide_len = MultiByteToWideChar(CP_ACP, 0, arg0, -1, nullptr, 0);
        if (wide_len > 1) {
            exe_path.resize(static_cast<size_t>(wide_len));
            MultiByteToWideChar(CP_ACP, 0, arg0, -1, exe_path.data(), wide_len);
            exe_path.resize(static_cast<size_t>(wide_len - 1));
        }
    }
    if (exe_path.empty()) {
        fmt::print(stderr, "SpawnChild: could not resolve the executable path\n");
        return false;
    }

    std::wstring cmd = L"\"" + exe_path + L"\"";

    const bool process_created = CreateProcessW(exe_path.c_str(), // lpApplicationName
                                                cmd.data(),       // lpCommandLine
                                                nullptr,          // lpProcessAttributes
                                                nullptr,          // lpThreadAttributes
                                                false,            // bInheritHandles
                                                flags,            // dwCreationFlags
                                                nullptr,          // lpEnvironment
                                                nullptr,          // lpCurrentDirectory
                                                &startup_info,    // lpStartupInfo
                                                pi                // lpProcessInformation
    );
    if (!process_created) {
        fmt::print(stderr, "CreateProcessW failed with error {}\n", GetLastError());
        return false;
    }

    return true;
}
#else
pid_t SpawnChild(const char* arg0) {
    const pid_t pid = fork();

    if (pid == -1) {
        // error
        const int err = errno;
        fmt::print(stderr, "fork failed with error {}\n", err);
        return pid;
    } else if (pid == 0) {
        // child
        execlp(arg0, arg0, nullptr);
        const int err = errno;
        fmt::print(stderr, "execl failed with error {}\n", err);
        _exit(0);
    }

    return pid;
}
#endif
