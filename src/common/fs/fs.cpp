// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "common/fs/file.h"
#include "common/fs/fs.h"
#ifdef __ANDROID__
#include "common/fs/fs_android.h"
#endif
#include "common/fs/path_util.h"
#include "common/logging.h"

namespace Common::FS {

namespace fs = std::filesystem;

#ifdef _WIN32
static fs::path ToSafePlatformPath(const fs::path& path, bool force_long_prefix = false) {
    std::wstring w = path.lexically_normal().native();
    for (auto& c : w) {
        if (c == L'/') {
            c = L'\\';
        }
    }
    if ((force_long_prefix || w.size() >= 240) && !w.starts_with(L"\\\\?\\") && !w.starts_with(L"\\\\.\\")) {
        if (w.size() == 2 && w[1] == L':') {
            w.push_back(L'\\');
        }
        if (w.starts_with(L"\\\\")) {
            return fs::path(L"\\\\?\\UNC\\" + w.substr(2));
        } else if (w.size() >= 2 && w[1] == L':') {
            return fs::path(L"\\\\?\\" + w);
        }
    }
    if (w.size() == 2 && w[1] == L':') {
        return fs::path(w + L'\\');
    }
    return path;
}

static fs::path StripLongPathPrefix(const fs::path& path) {
    const std::wstring w = path.native();
    if (w.starts_with(L"\\\\?\\UNC\\")) {
        return fs::path(L"\\\\" + w.substr(8));
    }
    if (w.starts_with(L"\\\\?\\") || w.starts_with(L"\\\\.\\")) {
        return fs::path(w.substr(4));
    }
    return path;
}
#else
[[maybe_unused]] static inline const fs::path& ToSafePlatformPath(const fs::path& path, bool /*force_long_prefix*/ = false) {
    return path;
}

[[maybe_unused]] static inline const fs::path& StripLongPathPrefix(const fs::path& path) {
    return path;
}
#endif

// File Operations

bool NewFile(const fs::path& path, u64 size) {
    if (!ValidatePath(path)) {
        LOG_ERROR(Common_Filesystem, "Input path is not valid, path={}", PathToUTF8String(path));
        return false;
    }

    if (!Exists(path.parent_path())) {
        LOG_ERROR(Common_Filesystem, "Parent directory of path={} does not exist",
                  PathToUTF8String(path));
        return false;
    }

    if (Exists(path)) {
        LOG_ERROR(Common_Filesystem, "Filesystem object at path={} exists", PathToUTF8String(path));
        return false;
    }

    IOFile io_file{path, FileAccessMode::Write};

    if (!io_file.IsOpen()) {
        LOG_ERROR(Common_Filesystem, "Failed to create a file at path={}", PathToUTF8String(path));
        return false;
    }

    if (!io_file.SetSize(size)) {
        LOG_ERROR(Common_Filesystem, "Failed to resize the file at path={} to size={}",
                  PathToUTF8String(path), size);
        return false;
    }

    io_file.Close();

    LOG_DEBUG(Common_Filesystem, "Successfully created a file at path={} with size={}",
              PathToUTF8String(path), size);

    return true;
}

bool RemoveFile(const fs::path& path) {
    if (!ValidatePath(path)) {
        LOG_ERROR(Common_Filesystem, "Input path is not valid, path={}", PathToUTF8String(path));
        return false;
    }

    if (!Exists(path)) {
        LOG_DEBUG(Common_Filesystem, "Filesystem object at path={} does not exist",
                  PathToUTF8String(path));
        return true;
    }

    if (!IsFile(path)) {
        LOG_ERROR(Common_Filesystem, "Filesystem object at path={} is not a file",
                  PathToUTF8String(path));
        return false;
    }

    std::error_code ec;

    fs::remove(path, ec);

    if (ec) {
        LOG_ERROR(Common_Filesystem, "Failed to remove the file at path={}, ec_message={}",
                  PathToUTF8String(path), ec.message());
        return false;
    }

    LOG_DEBUG(Common_Filesystem, "Successfully removed the file at path={}",
              PathToUTF8String(path));

    return true;
}

bool RenameFile(const fs::path& old_path, const fs::path& new_path) {
    if (!ValidatePath(old_path) || !ValidatePath(new_path)) {
        LOG_ERROR(Common_Filesystem,
                  "One or both input path(s) is not valid, old_path={}, new_path={}",
                  PathToUTF8String(old_path), PathToUTF8String(new_path));
        return false;
    }

    if (!Exists(old_path)) {
        LOG_ERROR(Common_Filesystem, "Filesystem object at old_path={} does not exist",
                  PathToUTF8String(old_path));
        return false;
    }

    if (!IsFile(old_path)) {
        LOG_ERROR(Common_Filesystem, "Filesystem object at old_path={} is not a file",
                  PathToUTF8String(old_path));
        return false;
    }

    if (Exists(new_path)) {
        LOG_ERROR(Common_Filesystem, "Filesystem object at new_path={} exists",
                  PathToUTF8String(new_path));
        return false;
    }

    std::error_code ec;

    fs::rename(old_path, new_path, ec);

    if (ec) {
        LOG_ERROR(Common_Filesystem,
                  "Failed to rename the file from old_path={} to new_path={}, ec_message={}",
                  PathToUTF8String(old_path), PathToUTF8String(new_path), ec.message());
        return false;
    }

    LOG_DEBUG(Common_Filesystem, "Successfully renamed the file from old_path={} to new_path={}",
              PathToUTF8String(old_path), PathToUTF8String(new_path));

    return true;
}

std::shared_ptr<IOFile> FileOpen(const fs::path& path, FileAccessMode mode, FileType type,
                                 FileShareFlag flag) {
    if (!ValidatePath(path)) {
        LOG_ERROR(Common_Filesystem, "Input path is not valid, path={}", PathToUTF8String(path));
        return nullptr;
    }

    if (Exists(path) && !IsFile(path)) {
        LOG_ERROR(Common_Filesystem,
                  "Filesystem object at path={} exists and is not a regular file",
                  PathToUTF8String(path));
        return nullptr;
    }

    auto io_file = std::make_shared<IOFile>(path, mode, type, flag);

    if (!io_file->IsOpen()) {
        io_file.reset();

        LOG_ERROR(Common_Filesystem,
                  "Failed to open the file at path={} with mode={}, type={}, flag={}",
                  PathToUTF8String(path), mode, type, flag);

        return nullptr;
    }

    LOG_DEBUG(Common_Filesystem,
              "Successfully opened the file at path={} with mode={}, type={}, flag={}",
              PathToUTF8String(path), mode, type, flag);

    return io_file;
}

// Directory Operations

bool CreateDir(const fs::path& path) {
    if (!ValidatePath(path)) {
        LOG_ERROR(Common_Filesystem, "Input path is not valid, path={}", PathToUTF8String(path));
        return false;
    }

    if (!Exists(path.parent_path())) {
        LOG_ERROR(Common_Filesystem, "Parent directory of path={} does not exist",
                  PathToUTF8String(path));
        return false;
    }

    if (IsDir(path)) {
        LOG_DEBUG(Common_Filesystem, "Filesystem object at path={} exists and is a directory",
                  PathToUTF8String(path));
        return true;
    }

    std::error_code ec;

    fs::create_directory(path, ec);

    if (ec) {
        LOG_ERROR(Common_Filesystem, "Failed to create the directory at path={}, ec_message={}",
                  PathToUTF8String(path), ec.message());
        return false;
    }

    LOG_DEBUG(Common_Filesystem, "Successfully created the directory at path={}",
              PathToUTF8String(path));

    return true;
}

bool CreateDirs(const fs::path& path) {
    if (!ValidatePath(path)) {
        LOG_ERROR(Common_Filesystem, "Input path is not valid, path={}", PathToUTF8String(path));
        return false;
    }

    if (IsDir(path)) {
        LOG_DEBUG(Common_Filesystem, "Filesystem object at path={} exists and is a directory",
                  PathToUTF8String(path));
        return true;
    }

    std::error_code ec;

    fs::create_directories(path, ec);

    if (ec) {
        LOG_ERROR(Common_Filesystem, "Failed to create the directories at path={}, ec_message={}",
                  PathToUTF8String(path), ec.message());
        return false;
    }

    LOG_DEBUG(Common_Filesystem, "Successfully created the directories at path={}",
              PathToUTF8String(path));

    return true;
}

bool CreateParentDir(const fs::path& path) {
    return CreateDir(path.parent_path());
}

bool CreateParentDirs(const fs::path& path) {
    return CreateDirs(path.parent_path());
}

bool RemoveDir(const fs::path& path) {
    if (!ValidatePath(path)) {
        LOG_ERROR(Common_Filesystem, "Input path is not valid, path={}", PathToUTF8String(path));
        return false;
    }

    if (!Exists(path)) {
        LOG_DEBUG(Common_Filesystem, "Filesystem object at path={} does not exist",
                  PathToUTF8String(path));
        return true;
    }

    if (!IsDir(path)) {
        LOG_ERROR(Common_Filesystem, "Filesystem object at path={} is not a directory",
                  PathToUTF8String(path));
        return false;
    }

    std::error_code ec;

    fs::remove(path, ec);

    if (ec) {
        LOG_ERROR(Common_Filesystem, "Failed to remove the directory at path={}, ec_message={}",
                  PathToUTF8String(path), ec.message());
        return false;
    }

    LOG_DEBUG(Common_Filesystem, "Successfully removed the directory at path={}",
              PathToUTF8String(path));

    return true;
}

bool RemoveDirRecursively(const fs::path& path) {
    if (!ValidatePath(path)) {
        LOG_ERROR(Common_Filesystem, "Input path is not valid, path={}", PathToUTF8String(path));
        return false;
    }

    if (!Exists(path)) {
        LOG_DEBUG(Common_Filesystem, "Filesystem object at path={} does not exist",
                  PathToUTF8String(path));
        return true;
    }

    if (!IsDir(path)) {
        LOG_ERROR(Common_Filesystem, "Filesystem object at path={} is not a directory",
                  PathToUTF8String(path));
        return false;
    }

    std::error_code ec;

    fs::remove_all(path, ec);

    if (ec) {
        LOG_ERROR(Common_Filesystem,
                  "Failed to remove the directory and its contents at path={}, ec_message={}",
                  PathToUTF8String(path), ec.message());
        return false;
    }

    LOG_DEBUG(Common_Filesystem, "Successfully removed the directory and its contents at path={}",
              PathToUTF8String(path));

    return true;
}

bool RemoveDirContentsRecursively(const fs::path& path) {
    if (!ValidatePath(path)) {
        LOG_ERROR(Common_Filesystem, "Input path is not valid, path={}", PathToUTF8String(path));
        return false;
    }

    if (!Exists(path)) {
        LOG_DEBUG(Common_Filesystem, "Filesystem object at path={} does not exist",
                  PathToUTF8String(path));
        return true;
    }

    if (!IsDir(path)) {
        LOG_ERROR(Common_Filesystem, "Filesystem object at path={} is not a directory",
                  PathToUTF8String(path));
        return false;
    }

    std::error_code ec;

    // TODO (Morph): Replace this with recursive_directory_iterator once it's fixed in MSVC.
    for (const auto& entry : fs::directory_iterator(path, ec)) {
        if (ec) {
            LOG_ERROR(Common_Filesystem,
                      "Failed to completely enumerate the directory at path={}, ec_message={}",
                      PathToUTF8String(path), ec.message());
            break;
        }

        fs::remove(entry.path(), ec);

        if (ec) {
            LOG_ERROR(Common_Filesystem,
                      "Failed to remove the filesystem object at path={}, ec_message={}",
                      PathToUTF8String(entry.path()), ec.message());
            break;
        }

        // TODO (Morph): Remove this when MSVC fixes recursive_directory_iterator.
        // recursive_directory_iterator throws an exception despite passing in a std::error_code.
        if (entry.status().type() == fs::file_type::directory) {
            return RemoveDirContentsRecursively(entry.path());
        }
    }

    if (ec) {
        LOG_ERROR(Common_Filesystem,
                  "Failed to remove all the contents of the directory at path={}, ec_message={}",
                  PathToUTF8String(path), ec.message());
        return false;
    }

    LOG_DEBUG(Common_Filesystem,
              "Successfully removed all the contents of the directory at path={}",
              PathToUTF8String(path));

    return true;
}

bool RenameDir(const fs::path& old_path, const fs::path& new_path) {
    if (!ValidatePath(old_path) || !ValidatePath(new_path)) {
        LOG_ERROR(Common_Filesystem,
                  "One or both input path(s) is not valid, old_path={}, new_path={}",
                  PathToUTF8String(old_path), PathToUTF8String(new_path));
        return false;
    }

    if (!Exists(old_path)) {
        LOG_ERROR(Common_Filesystem, "Filesystem object at old_path={} does not exist",
                  PathToUTF8String(old_path));
        return false;
    }

    if (!IsDir(old_path)) {
        LOG_ERROR(Common_Filesystem, "Filesystem object at old_path={} is not a directory",
                  PathToUTF8String(old_path));
        return false;
    }

    if (Exists(new_path)) {
        LOG_ERROR(Common_Filesystem, "Filesystem object at new_path={} exists",
                  PathToUTF8String(new_path));
        return false;
    }

    std::error_code ec;

    fs::rename(old_path, new_path, ec);

    if (ec) {
        LOG_ERROR(Common_Filesystem,
                  "Failed to rename the file from old_path={} to new_path={}, ec_message={}",
                  PathToUTF8String(old_path), PathToUTF8String(new_path), ec.message());
        return false;
    }

    LOG_DEBUG(Common_Filesystem, "Successfully renamed the file from old_path={} to new_path={}",
              PathToUTF8String(old_path), PathToUTF8String(new_path));

    return true;
}

void IterateDirEntries(const std::filesystem::path& path, const DirEntryCallable& callback, DirEntryFilter filter) {
    try {
        if (path.empty()) {
            LOG_ERROR(Common_Filesystem, "Input path is empty");
            return;
        }
        if (path.native().size() < 240 && !ValidatePath(path)) {
            LOG_ERROR(Common_Filesystem, "Input path is not valid, path={}", PathToUTF8String(path));
            return;
        }
        const auto safe_path = ToSafePlatformPath(path, true);
        if (!Exists(safe_path)) {
            LOG_ERROR(Common_Filesystem, "Filesystem object at path={} does not exist", PathToUTF8String(path));
            return;
        }
        if (!IsDir(safe_path)) {
            LOG_DEBUG(Common_Filesystem, "Filesystem object at path={} is not a directory", PathToUTF8String(path));
            return;
        }

        std::error_code ec;
        bool callback_error = false;
        fs::directory_iterator it(safe_path, fs::directory_options::skip_permission_denied, ec);
        const fs::directory_iterator end;

        while (!ec && it != end) {
            std::error_code type_ec;
            const bool want_file = True(filter & DirEntryFilter::File) && it->is_regular_file(type_ec);
            const bool want_dir = !want_file && True(filter & DirEntryFilter::Directory) && it->is_directory(type_ec);
            if (!type_ec && (want_file || want_dir)) {
#ifdef _WIN32
                const auto stripped = StripLongPathPrefix(it->path());
                if (stripped != it->path() && stripped.native().size() < 244) {
                    fs::directory_entry clean_entry(stripped, type_ec);
                    if (!callback(clean_entry)) {
                        callback_error = true;
                        break;
                    }
                } else
#endif
                {
                    if (!callback(*it)) {
                        callback_error = true;
                        break;
                    }
                }
            }
            it.increment(ec);
            if (ec) {
                ec.clear();
                break;
            }
        }

        if (callback_error || ec) {
            LOG_ERROR(Common_Filesystem, "Failed to visit all the directory entries of path={}, ec_message={}, callback_error={}", PathToUTF8String(path), ec.message(), callback_error);
        } else {
            LOG_DEBUG(Common_Filesystem, "Visited all the directory entries of path={}", PathToUTF8String(path));
        }
    } catch (const std::exception& e) {
        LOG_ERROR(Common_Filesystem, "Exception during IterateDirEntries for path={}: {}", PathToUTF8String(path), e.what());
    } catch (...) {
        LOG_ERROR(Common_Filesystem, "Unknown exception during IterateDirEntries for path={}", PathToUTF8String(path));
    }
}

void IterateDirEntriesRecursively(const std::filesystem::path& path, const DirEntryCallable& callback, DirEntryFilter filter) {
    try {
        if (path.empty()) {
            LOG_ERROR(Common_Filesystem, "Input path is empty");
            return;
        }
        if (path.native().size() < 240 && !ValidatePath(path)) {
            LOG_ERROR(Common_Filesystem, "Input path is not valid, path={}", PathToUTF8String(path));
            return;
        }
        const auto safe_path = ToSafePlatformPath(path, true);
        if (!Exists(safe_path)) {
            LOG_ERROR(Common_Filesystem, "Filesystem object at path={} does not exist", PathToUTF8String(path));
            return;
        }
        if (!IsDir(safe_path)) {
            LOG_DEBUG(Common_Filesystem, "Filesystem object at path={} is not a directory", PathToUTF8String(path));
            return;
        }

        std::error_code ec;
        bool callback_error = false;
        fs::recursive_directory_iterator it(safe_path, fs::directory_options::skip_permission_denied, ec);
        const fs::recursive_directory_iterator end;

        while (!ec && it != end) {
            std::error_code type_ec;
            const bool want_file = True(filter & DirEntryFilter::File) && it->is_regular_file(type_ec);
            const bool want_dir = !want_file && True(filter & DirEntryFilter::Directory) && it->is_directory(type_ec);
            if (!type_ec && (want_file || want_dir)) {
#ifdef _WIN32
                const auto stripped = StripLongPathPrefix(it->path());
                if (stripped != it->path() && stripped.native().size() < 244) {
                    fs::directory_entry clean_entry(stripped, type_ec);
                    if (!callback(clean_entry)) {
                        callback_error = true;
                        break;
                    }
                } else
#endif
                {
                    if (!callback(*it)) {
                        callback_error = true;
                        break;
                    }
                }
            }
            it.increment(ec);
            if (ec) {
                ec.clear();
                std::error_code pop_ec;
                if (it.depth() > 0) {
                    it.pop(pop_ec);
                    if (pop_ec) {
                        break;
                    }
                } else {
                    break;
                }
            }
        }

        if (callback_error || ec) {
            LOG_ERROR(Common_Filesystem, "Failed to visit all the directory entries of path={}, ec_message={}, callback_error={}", PathToUTF8String(path), ec.message(), callback_error);
        } else {
            LOG_DEBUG(Common_Filesystem, "Visited all the directory entries of path={}", PathToUTF8String(path));
        }
    } catch (const std::exception& e) {
        LOG_ERROR(Common_Filesystem, "Exception during IterateDirEntriesRecursively for path={}: {}", PathToUTF8String(path), e.what());
    } catch (...) {
        LOG_ERROR(Common_Filesystem, "Unknown exception during IterateDirEntriesRecursively for path={}", PathToUTF8String(path));
    }
}

// Generic Filesystem Operations
#ifdef __ANDROID__
static std::string DecodeAndroidFileUri(std::string s) {
    if (s.starts_with("file://")) {
        s = s.substr(7);
        std::string out;
        out.reserve(s.size());
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '%' && i + 2 < s.size()) {
                auto hex_val = [](char c) -> int {
                    if (c >= '0' && c <= '9') return c - '0';
                    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                    return -1;
                };
                const int hi = hex_val(s[i + 1]);
                const int lo = hex_val(s[i + 2]);
                if (hi >= 0 && lo >= 0) {
                    out.push_back(static_cast<char>((hi << 4) | lo));
                    i += 2;
                    continue;
                }
            }
            out.push_back(s[i]);
        }
        return out;
    }
    return s;
}
#endif


bool Exists(const fs::path& path) {
    std::error_code ec;
#ifdef __ANDROID__
    std::string path_str = DecodeAndroidFileUri(path.string());
    if (Android::IsContentUri(path_str)) {
        return Android::Exists(path_str);
    } else {
        return fs::exists(path_str, ec);
    }
#else
    return fs::exists(ToSafePlatformPath(path), ec);
#endif
}

bool IsFile(const fs::path& path) {
    std::error_code ec;
#ifdef __ANDROID__
    std::string path_str = DecodeAndroidFileUri(path.string());
    if (Android::IsContentUri(path_str)) {
        return !Android::IsDirectory(path_str);
    } else {
        return fs::is_regular_file(path_str, ec);
    }
#else
    return fs::is_regular_file(ToSafePlatformPath(path), ec);
#endif
}

bool IsDir(const fs::path& path) {
    std::error_code ec;
#ifdef __ANDROID__
    std::string path_str = DecodeAndroidFileUri(path.string());
    if (Android::IsContentUri(path_str)) {
        return Android::IsDirectory(path_str);
    } else {
        return fs::is_directory(path_str, ec);
    }
#else
    return fs::is_directory(ToSafePlatformPath(path), ec);
#endif
}

fs::path GetCurrentDir() {
    std::error_code ec;

    const auto current_path = fs::current_path(ec);

    if (ec) {
        LOG_ERROR(Common_Filesystem, "Failed to get the current path, ec_message={}", ec.message());
        return {};
    }

    return current_path;
}

bool SetCurrentDir(const fs::path& path) {
    std::error_code ec;

    fs::current_path(path, ec);

    if (ec) {
        LOG_ERROR(Common_Filesystem, "Failed to set the current path to path={}, ec_message={}",
                  PathToUTF8String(path), ec.message());
        return false;
    }

    return true;
}

fs::file_type GetEntryType(const fs::path& path) {
    std::error_code ec;

    const auto file_status = fs::status(ToSafePlatformPath(path), ec);

    if (ec) {
        LOG_ERROR(Common_Filesystem, "Failed to retrieve the entry type of path={}, ec_message={}",
                  PathToUTF8String(path), ec.message());
        return fs::file_type::not_found;
    }

    return file_status.type();
}

u64 GetSize(const fs::path& path) {
#ifdef __ANDROID__
    const std::string android_path = DecodeAndroidFileUri(path.string());
    if (Android::IsContentUri(android_path)) {
        return Android::GetSize(android_path);
    }
    std::error_code ec_and;
    const auto sz_and = fs::file_size(android_path, ec_and);
    return ec_and ? 0 : sz_and;
#else

    std::error_code ec;

    const auto file_size = fs::file_size(ToSafePlatformPath(path), ec);

    if (ec) {
        LOG_ERROR(Common_Filesystem, "Failed to retrieve the file size of path={}, ec_message={}",
                  PathToUTF8String(path), ec.message());
        return 0;
    }

    return file_size;
#endif
}

u64 GetFreeSpaceSize(const fs::path& path) {
    std::error_code ec;

    const auto space_info = fs::space(path, ec);

    if (ec) {
        LOG_ERROR(Common_Filesystem,
                  "Failed to retrieve the available free space of path={}, ec_message={}",
                  PathToUTF8String(path), ec.message());
        return 0;
    }

    return space_info.free;
}

u64 GetTotalSpaceSize(const fs::path& path) {
    std::error_code ec;

    const auto space_info = fs::space(path, ec);

    if (ec) {
        LOG_ERROR(Common_Filesystem,
                  "Failed to retrieve the total capacity of path={}, ec_message={}",
                  PathToUTF8String(path), ec.message());
        return 0;
    }

    return space_info.capacity;
}

} // namespace Common::FS
