// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <vector>

#include "common/assert.h"
#include "common/fs/file.h"
#include "common/fs/fs.h"
#ifdef __ANDROID__
#include "common/fs/fs_android.h"
#endif
#include "common/logging.h"

#ifdef _WIN32
#include <io.h>
#include <share.h>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

#ifdef _MSC_VER
#define fileno _fileno
#define fseeko _fseeki64
#define ftello _ftelli64
#endif

namespace Common::FS {

namespace fs = std::filesystem;

namespace {

#ifdef _WIN32

/**
 * Converts the file access mode and file type enums to a file access mode wide string.
 *
 * @param mode File access mode
 * @param type File type
 *
 * @returns A pointer to a wide string representing the file access mode.
 */
[[nodiscard]] constexpr const wchar_t* AccessModeToWStr(FileAccessMode mode, FileType type) {
    switch (type) {
    case FileType::BinaryFile:
        switch (mode) {
        case FileAccessMode::Read:
            return L"rb";
        case FileAccessMode::Write:
            return L"wb";
        case FileAccessMode::Append:
            return L"ab";
        case FileAccessMode::ReadWrite:
            return L"r+b";
        case FileAccessMode::ReadAppend:
            return L"a+b";
        }
        break;
    case FileType::TextFile:
        switch (mode) {
        case FileAccessMode::Read:
            return L"r";
        case FileAccessMode::Write:
            return L"w";
        case FileAccessMode::Append:
            return L"a";
        case FileAccessMode::ReadWrite:
            return L"r+";
        case FileAccessMode::ReadAppend:
            return L"a+";
        }
        break;
    }

    return L"";
}

/**
 * Converts the file-share access flag enum to a Windows defined file-share access flag.
 *
 * @param flag File-share access flag
 *
 * @returns Windows defined file-share access flag.
 */
[[nodiscard]] constexpr int ToWindowsFileShareFlag(FileShareFlag flag) {
    switch (flag) {
    case FileShareFlag::ShareNone:
    default:
        return _SH_DENYRW;
    case FileShareFlag::ShareReadOnly:
        return _SH_DENYWR;
    case FileShareFlag::ShareWriteOnly:
        return _SH_DENYRD;
    case FileShareFlag::ShareReadWrite:
        return _SH_DENYNO;
    }
}

#else

/**
 * Converts the file access mode and file type enums to a file access mode string.
 *
 * @param mode File access mode
 * @param type File type
 *
 * @returns A pointer to a string representing the file access mode.
 */
[[nodiscard]] constexpr const char* AccessModeToStr(FileAccessMode mode, FileType type) {
    switch (type) {
    case FileType::BinaryFile:
        switch (mode) {
        case FileAccessMode::Read:
            return "rb";
        case FileAccessMode::Write:
            return "wb";
        case FileAccessMode::Append:
            return "ab";
        case FileAccessMode::ReadWrite:
            return "r+b";
        case FileAccessMode::ReadAppend:
            return "a+b";
        }
        break;
    case FileType::TextFile:
        switch (mode) {
        case FileAccessMode::Read:
            return "r";
        case FileAccessMode::Write:
            return "w";
        case FileAccessMode::Append:
            return "a";
        case FileAccessMode::ReadWrite:
            return "r+";
        case FileAccessMode::ReadAppend:
            return "a+";
        }
        break;
    }

    return "";
}

#endif

/**
 * Converts the seek origin enum to a seek origin integer.
 *
 * @param origin Seek origin
 *
 * @returns Seek origin integer.
 */
[[nodiscard]] constexpr int ToSeekOrigin(SeekOrigin origin) {
    switch (origin) {
    case SeekOrigin::SetOrigin:
    default:
        return SEEK_SET;
    case SeekOrigin::CurrentPosition:
        return SEEK_CUR;
    case SeekOrigin::End:
        return SEEK_END;
    }
}

} // Anonymous namespace

std::string ReadStringFromFile(const std::filesystem::path& path, FileType type) {
    if (!IsFile(path)) {
        return "";
    }

    IOFile io_file{path, FileAccessMode::Read, type};

    return io_file.ReadString(io_file.GetSize());
}

size_t WriteStringToFile(const std::filesystem::path& path, FileType type,
                         std::string_view string) {
    if (Exists(path) && !IsFile(path)) {
        return 0;
    }

    IOFile io_file{path, FileAccessMode::Write, type};

    return io_file.WriteString(string);
}

size_t AppendStringToFile(const std::filesystem::path& path, FileType type,
                          std::string_view string) {
    if (Exists(path) && !IsFile(path)) {
        return 0;
    }

    IOFile io_file{path, FileAccessMode::Append, type};

    return io_file.WriteString(string);
}

IOFile::IOFile() = default;

IOFile::IOFile(const std::string& path, FileAccessMode mode, FileType type, FileShareFlag flag) {
    Open(path, mode, type, flag);
}

IOFile::IOFile(std::string_view path, FileAccessMode mode, FileType type, FileShareFlag flag) {
    Open(path, mode, type, flag);
}

IOFile::IOFile(const fs::path& path, FileAccessMode mode, FileType type, FileShareFlag flag) {
    Open(path, mode, type, flag);
}

IOFile::~IOFile() {
    Close();
}

IOFile::IOFile(IOFile&& other) noexcept {
    std::swap(file_path, other.file_path);
    std::swap(file_access_mode, other.file_access_mode);
    std::swap(file_type, other.file_type);
    std::swap(file, other.file);
    std::swap(cached_pos, other.cached_pos);
    const bool tmp_valid = cached_pos_valid.load(std::memory_order_relaxed);
    cached_pos_valid.store(other.cached_pos_valid.exchange(tmp_valid, std::memory_order_relaxed),
                           std::memory_order_relaxed);
}

IOFile& IOFile::operator=(IOFile&& other) noexcept {
    std::swap(file_path, other.file_path);
    std::swap(file_access_mode, other.file_access_mode);
    std::swap(file_type, other.file_type);
    std::swap(file, other.file);
    std::swap(cached_pos, other.cached_pos);
    const bool tmp_valid = cached_pos_valid.load(std::memory_order_relaxed);
    cached_pos_valid.store(other.cached_pos_valid.exchange(tmp_valid, std::memory_order_relaxed),
                           std::memory_order_relaxed);
    return *this;
}

fs::path IOFile::GetPath() const {
    return file_path;
}

FileAccessMode IOFile::GetAccessMode() const {
    return file_access_mode;
}

FileType IOFile::GetType() const {
    return file_type;
}

void IOFile::Open(const fs::path& path, FileAccessMode mode, FileType type, FileShareFlag flag) {
    Close();

    file_path = path;
    file_access_mode = mode;
    file_type = type;

    errno = 0;

#ifdef _WIN32
    std::wstring win_open_path = path.native();
    if (win_open_path.size() >= 240) {
        std::wstring norm = path.lexically_normal().native();
        for (auto& c : norm) {
            if (c == L'/') {
                c = L'\\';
            }
        }
        if (!norm.starts_with(L"\\\\?\\") && !norm.starts_with(L"\\\\.\\")) {
            if (norm.starts_with(L"\\\\")) {
                win_open_path = L"\\\\?\\UNC\\" + norm.substr(2);
            } else if (norm.size() >= 2 && norm[1] == L':') {
                win_open_path = L"\\\\?\\" + norm;
            }
        }
    }
    if (win_open_path.size() == 2 && win_open_path[1] == L':') {
        win_open_path.push_back(L'\\');
    }
    if (flag != FileShareFlag::ShareNone) {
        file = _wfsopen(win_open_path.c_str(), AccessModeToWStr(mode, type), ToWindowsFileShareFlag(flag));
    } else {
        _wfopen_s(&file, win_open_path.c_str(), AccessModeToWStr(mode, type));
    }
#elif __ANDROID__
    auto decode_file_uri = [](std::string s) -> std::string {
        if (s.starts_with("file://")) {
            s = s.substr(7);
            std::string out;
            out.reserve(s.size());
            for (size_t i = 0; i < s.size(); ++i) {
                if (s[i] == '%' && i + 2 < s.size()) {
                    auto hv = [](char c) -> int {
                        if (c >= '0' && c <= '9') return c - '0';
                        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                        return -1;
                    };
                    int hi = hv(s[i + 1]), lo = hv(s[i + 2]);
                    if (hi >= 0 && lo >= 0) { out.push_back(static_cast<char>((hi << 4) | lo)); i += 2; continue; }
                }
                out.push_back(s[i]);
            }
            return out;
        }
        return s;
    };
    auto try_direct_external_posix = [](const std::string& uri) -> std::string {
        static constexpr std::string_view kPrefix = "content://com.android.externalstorage.documents/";
        if (!uri.starts_with(kPrefix)) return {};
        auto url_dec = [](std::string_view sv) {
            std::string out;
            out.reserve(sv.size());
            auto hv = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            for (size_t i = 0; i < sv.size(); ++i) {
                if (sv[i] == '%' && i + 2 < sv.size()) {
                    const int hi = hv(sv[i + 1]), lo = hv(sv[i + 2]);
                    if (hi >= 0 && lo >= 0) { out.push_back(static_cast<char>((hi << 4) | lo)); i += 2; continue; }
                }
                out.push_back(sv[i]);
            }
            return out;
        };
        const size_t doc_pos = uri.rfind("/document/");
        if (doc_pos == std::string::npos) return {};
        const std::string doc_id = url_dec(std::string_view(uri).substr(doc_pos + 10));
        const size_t colon = doc_id.find(':');
        if (colon == std::string::npos) return {};
        const std::string vol = doc_id.substr(0, colon);
        const std::string rel = doc_id.substr(colon + 1);
        if (vol == "primary") {
            return rel.empty() ? "/storage/emulated/0" : ("/storage/emulated/0/" + rel);
        }
        if (!vol.empty()) {
            return rel.empty() ? ("/storage/" + vol) : ("/storage/" + vol + "/" + rel);
        }
        return {};
    };

    std::string resolved_path = decode_file_uri(path);
    if (Android::IsContentUri(resolved_path)) {
        ASSERT_MSG(mode == FileAccessMode::Read, "Content URI file access is for read-only!");
        const std::string direct_posix = try_direct_external_posix(resolved_path);
        if (!direct_posix.empty() && ::access(direct_posix.c_str(), R_OK) == 0) {
            file = std::fopen(direct_posix.c_str(), AccessModeToStr(mode, type));
        }
        if (file == nullptr) {
            const auto fd = Android::OpenContentUri(resolved_path, Android::OpenMode::Read);
            if (fd != -1) {
                file = fdopen(fd, "r");
                const auto error_num = errno;
                if (error_num != 0 && file == nullptr) {
                    LOG_ERROR(Common_Filesystem, "Error opening file: {}, error: {}", resolved_path.c_str(),
                              strerror(error_num));
                }
            } else {
                LOG_ERROR(Common_Filesystem, "Error opening file: {}", resolved_path.c_str());
            }
        }
    } else {
        file = std::fopen(resolved_path.c_str(), AccessModeToStr(mode, type));
    }
#else
    file = std::fopen(path.c_str(), AccessModeToStr(mode, type));
#endif
    if (file != nullptr && mode == FileAccessMode::Read) {
        std::setvbuf(file, nullptr, _IOFBF, 256 * 1024);
    }

    if (!IsOpen()) {
        const auto ec = std::error_code{errno, std::generic_category()};
        LOG_ERROR(Common_Filesystem, "Failed to open the file at path={}, ec_message={}",
                  PathToUTF8String(file_path), ec.message());
    }
}

void IOFile::Close() {
    if (!IsOpen()) {
        return;
    }

    errno = 0;

    const auto close_result = std::fclose(file) == 0;

    if (!close_result) {
        const auto ec = std::error_code{errno, std::generic_category()};
        LOG_ERROR(Common_Filesystem, "Failed to close the file at path={}, ec_message={}",
                  PathToUTF8String(file_path), ec.message());
    }

    file = nullptr;
    cached_pos = -1;
    cached_pos_valid = false;
}

bool IOFile::IsOpen() const {
    return file != nullptr;
}

std::string IOFile::ReadString(size_t length) const {
    std::vector<char> string_buffer(length);

    const auto chars_read = ReadSpan<char>(string_buffer);
    const auto string_size = chars_read != length ? chars_read : length;

    return std::string{string_buffer.data(), string_size};
}

size_t IOFile::WriteString(std::span<const char> string) const {
    return WriteSpan(string);
}

bool IOFile::Flush() const {
    if (!IsOpen()) {
        return false;
    }

    errno = 0;

#ifdef _WIN32
    const auto flush_result = std::fflush(file) == 0;
#else
    const auto flush_result = std::fflush(file) == 0;
#endif
    cached_pos_valid = false;

    if (!flush_result) {
        const auto ec = std::error_code{errno, std::generic_category()};
        LOG_ERROR(Common_Filesystem, "Failed to flush the file at path={}, ec_message={}",
                  PathToUTF8String(file_path), ec.message());
    }

    return flush_result;
}

bool IOFile::Commit() const {
    if (!IsOpen()) {
        return false;
    }

    errno = 0;

#ifdef _WIN32
    const auto commit_result = std::fflush(file) == 0 && _commit(fileno(file)) == 0;
#else
    const auto commit_result = std::fflush(file) == 0 && fsync(fileno(file)) == 0;
#endif

    if (!commit_result) {
        const auto ec = std::error_code{errno, std::generic_category()};
        LOG_ERROR(Common_Filesystem, "Failed to commit the file at path={}, ec_message={}",
                  PathToUTF8String(file_path), ec.message());
    }

    return commit_result;
}

bool IOFile::SetSize(u64 size) const {
    if (!IsOpen()) {
        return false;
    }

    errno = 0;

    // Flush any unwritten buffered data prior to resizing the underlying file descriptor.
    std::fflush(file);

#ifdef _WIN32
    const auto set_size_result = _chsize_s(fileno(file), static_cast<s64>(size)) == 0;
#else
    const auto set_size_result = ftruncate(fileno(file), static_cast<s64>(size)) == 0;
#endif

    if (!set_size_result) {
        const auto ec = std::error_code{errno, std::generic_category()};
        LOG_ERROR(Common_Filesystem, "Failed to resize the file at path={}, size={}, ec_message={}",
                  PathToUTF8String(file_path), size, ec.message());
    }

    return set_size_result;
}

u64 IOFile::GetSize() const {
    if (!IsOpen()) {
        return 0;
    }

    if (file_access_mode != FileAccessMode::Read) {
        // Flush any unwritten buffered data into the file prior to retrieving the file size.
        std::fflush(file);
    }

#ifdef _WIN32
    const s64 len = _filelengthi64(fileno(file));
    if (len >= 0) {
        return static_cast<u64>(len);
    }
    std::error_code ec;
    const auto file_size = fs::file_size(file_path, ec);
    if (ec) {
        LOG_ERROR(Common_Filesystem, "Failed to retrieve the file size of path={}, ec_message={}",
                  PathToUTF8String(file_path), ec.message());
        return 0;
    }
    return file_size;
#elif defined(__ANDROID__)
    u64 file_size = 0;
    if (Android::IsContentUri(PathToUTF8String(file_path))) {
        file_size = Android::GetSize(file_path);
    } else {
        std::error_code ec;

        file_size = fs::file_size(file_path, ec);

        if (ec) {
            LOG_ERROR(Common_Filesystem,
                      "Failed to retrieve the file size of path={}, ec_message={}",
                      PathToUTF8String(file_path), ec.message());
            return 0;
        }
    }
#else
    std::error_code ec;

    const auto file_size = fs::file_size(file_path, ec);

    if (ec) {
        LOG_ERROR(Common_Filesystem, "Failed to retrieve the file size of path={}, ec_message={}",
                  PathToUTF8String(file_path), ec.message());
        return 0;
    }
#endif

    return file_size;
}

bool IOFile::Seek(s64 offset, SeekOrigin origin) const {
    if (!IsOpen()) {
        return false;
    }
    if (origin == SeekOrigin::SetOrigin && cached_pos_valid && cached_pos == offset) {
        return true;
    }
    cached_pos_valid = false;

    errno = 0;

    const auto seek_result = fseeko(file, offset, ToSeekOrigin(origin)) == 0;

    if (seek_result && origin == SeekOrigin::SetOrigin) {
        cached_pos = offset;
        cached_pos_valid = true;
    } else if (!seek_result) {
        const auto ec = std::error_code{errno, std::generic_category()};
        LOG_ERROR(Common_Filesystem,
                  "Failed to seek the file at path={}, offset={}, origin={}, ec_message={}",
                  PathToUTF8String(file_path), offset, origin, ec.message());
    }

    return seek_result;
}

size_t IOFile::ReadAt(u8* data, size_t length, size_t offset) const {
    if (!IsOpen() || length == 0) {
        return 0;
    }
#if defined(_WIN32)
    if (file_access_mode != FileAccessMode::Read && !Flush()) {
        return 0;
    }
    const int fd = fileno(file);
    if (fd >= 0) {
        const HANDLE h = reinterpret_cast<HANDLE>(_get_osfhandle(fd));
        if (h != INVALID_HANDLE_VALUE) {
            cached_pos_valid = false;
            size_t total = 0;
            while (total < length) {
                const u64 cur_off = static_cast<u64>(offset) + total;
                OVERLAPPED ov{};
                ov.Offset = static_cast<DWORD>(cur_off & 0xFFFFFFFFULL);
                ov.OffsetHigh = static_cast<DWORD>(cur_off >> 32);
                const DWORD to_read = static_cast<DWORD>(
                    (std::min)(length - total, size_t{64u * 1024u * 1024u}));
                DWORD bytes_read = 0;
                if (!::ReadFile(h, data + total, to_read, &bytes_read, &ov)) {
                    const DWORD err = ::GetLastError();
                    if (err == ERROR_HANDLE_EOF) {
                        total += bytes_read;
                    }
                    break;
                }
                if (bytes_read == 0) {
                    break;
                }
                total += bytes_read;
            }
            return total;
        }
    }
#else
    cached_pos_valid = false;
    const int fd = fileno(file);
    if (fd >= 0) {
        size_t total = 0;
        while (total < length) {
#ifdef __ANDROID__
            const ssize_t r = ::pread64(fd, data + total, length - total, static_cast<off64_t>(offset + total));
#else
            const ssize_t r = ::pread(fd, data + total, length - total, static_cast<off_t>(offset + total));
#endif
            if (r > 0) {
                total += static_cast<size_t>(r);
            } else if (r == 0) {
                break;
            } else if (errno == EINTR) {
                continue;
            } else {
                break;
            }
        }
        if (total > 0) {
            return total;
        }
    }
#endif
    if (!Seek(static_cast<s64>(offset))) {
        return 0;
    }
    const size_t read_bytes = ReadSpan(std::span{data, length});
    if (read_bytes == length) {
        cached_pos = static_cast<s64>(offset + read_bytes);
        cached_pos_valid = true;
    }
    return read_bytes;
}

s64 IOFile::Tell() const {
    if (!IsOpen()) {
        return 0;
    }

    errno = 0;

    return ftello(file);
}

} // namespace Common::FS
