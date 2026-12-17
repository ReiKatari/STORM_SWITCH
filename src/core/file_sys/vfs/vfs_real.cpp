// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <cstddef>
#include <iterator>
#include <utility>
#include "common/assert.h"
#include "common/fs/file.h"
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "core/file_sys/vfs/vfs.h"
#include "core/file_sys/vfs/vfs_real.h"

// For FileTimeStampRaw
#include <sys/stat.h>

#ifdef _MSC_VER
#define stat _stat64
#endif

#ifdef __ANDROID__
#include "common/fs/fs_android.h"
#endif

namespace FileSys {

namespace FS = Common::FS;

namespace {

constexpr size_t MaxOpenFiles = 8192;

bool IsWithinRoot(std::string_view root, std::string_view full_path) {
    if (root.empty())
        return true;

    if (full_path.size() < root.size() || full_path.substr(0, root.size()) != root)
        return false;

    return full_path.size() == root.size() || full_path[root.size()] == '/' || full_path[root.size()] == '\\';
}

constexpr FS::FileAccessMode ModeFlagsToFileAccessMode(OpenMode mode) {
    switch (mode) {
    case OpenMode::Read:
        return FS::FileAccessMode::Read;
    case OpenMode::Write:
    case OpenMode::ReadWrite:
    case OpenMode::AllowAppend:
    case OpenMode::All:
        return FS::FileAccessMode::ReadWrite;
    default:
        return {};
    }
}

} // Anonymous namespace

RealVfsFilesystem::RealVfsFilesystem() : VfsFilesystem(nullptr) {}
RealVfsFilesystem::~RealVfsFilesystem() {
    in_dtor = true;
    if (alive_token) {
        alive_token->store(false, std::memory_order_release);
        alive_token.reset();
    }
    std::scoped_lock lk{list_lock};
    open_references.clear();
    closed_references.clear();
    cache.clear();
}

std::string RealVfsFilesystem::GetName() const {
    return "Real";
}

bool RealVfsFilesystem::IsReadable() const {
    return true;
}

bool RealVfsFilesystem::IsWritable() const {
    return true;
}

VfsEntryType RealVfsFilesystem::GetEntryType(std::string_view path_) const {
    const auto path = FS::SanitizePath(path_, FS::DirectorySeparator::PlatformDefault);
    if (!FS::Exists(path)) {
        return VfsEntryType::None;
    }
    if (FS::IsDir(path)) {
        return VfsEntryType::Directory;
    }

    return VfsEntryType::File;
}

VirtualFile RealVfsFilesystem::OpenFileFromEntry(std::string_view path_, std::optional<u64> size,
                                                 std::optional<std::string> parent_path,
                                                 OpenMode perms) {
    const auto path = FS::SanitizePath(path_, FS::DirectorySeparator::PlatformDefault);
    std::scoped_lock lk{list_lock};

    if (auto it = cache.find(path); it != cache.end()) {
        if (auto file = it->second.lock(); file) {
            return file;
        }
    }

    if (!size && !FS::IsFile(path)) {
        return nullptr;
    }

    auto reference = std::make_unique<FileReference>();
    this->InsertReferenceIntoListLocked(*reference);

    auto file = std::shared_ptr<RealVfsFile>(
        new RealVfsFile(*this, std::move(reference), path, perms, size, std::move(parent_path)));
    cache[path] = file;

    return file;
}

VirtualFile RealVfsFilesystem::OpenFile(std::string_view path_, OpenMode perms) {
    return OpenFileFromEntry(path_, {}, {}, perms);
}

VirtualFile RealVfsFilesystem::CreateFile(std::string_view path_, OpenMode perms) {
    const auto path = FS::SanitizePath(path_, FS::DirectorySeparator::PlatformDefault);
    {
        std::scoped_lock lk{list_lock};
        cache.erase(path);
    }

    // Current usages of CreateFile expect to delete the contents of an existing file.
    if (FS::IsFile(path)) {
        FS::IOFile temp{path, FS::FileAccessMode::Write, FS::FileType::BinaryFile};

        if (!temp.IsOpen()) {
            return nullptr;
        }

        temp.Close();

        return OpenFile(path, perms);
    }

    if (!FS::NewFile(path)) {
        return nullptr;
    }

    return OpenFile(path, perms);
}

VirtualFile RealVfsFilesystem::CopyFile(std::string_view old_path_, std::string_view new_path_) {
    // Unused
    return nullptr;
}

VirtualFile RealVfsFilesystem::MoveFile(std::string_view old_path_, std::string_view new_path_) {
    const auto old_path = FS::SanitizePath(old_path_, FS::DirectorySeparator::PlatformDefault);
    const auto new_path = FS::SanitizePath(new_path_, FS::DirectorySeparator::PlatformDefault);
    {
        std::scoped_lock lk{list_lock};
        cache.erase(old_path);
        cache.erase(new_path);
    }
    if (!FS::RenameFile(old_path, new_path)) {
        return nullptr;
    }
    return OpenFile(new_path, OpenMode::ReadWrite);
}

bool RealVfsFilesystem::DeleteFile(std::string_view path_) {
    const auto path = FS::SanitizePath(path_, FS::DirectorySeparator::PlatformDefault);
    {
        std::scoped_lock lk{list_lock};
        cache.erase(path);
    }
    return FS::RemoveFile(path);
}

VirtualDir RealVfsFilesystem::OpenDirectory(std::string_view path_, OpenMode perms) {
    const auto path = FS::SanitizePath(path_, FS::DirectorySeparator::PlatformDefault);
    if (perms == OpenMode::Read) {
        std::string lower = path;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lower.ends_with(".nsp") || lower.ends_with(".nsz") || lower.ends_with(".xci") ||
            lower.ends_with(".xcz") || lower.ends_with(".nca") || lower.ends_with(".ncz") ||
            lower.ends_with(".nro") || lower.ends_with(".nso") || lower.ends_with(".kip") ||
            lower.ends_with(".nup")) {
            return nullptr;
        }
        if (FS::Exists(path) && !FS::IsDir(path)) {
            return nullptr;
        }
    }
    return std::shared_ptr<RealVfsDirectory>(new RealVfsDirectory(*this, path, perms));
}

VirtualDir RealVfsFilesystem::CreateDirectory(std::string_view path_, OpenMode perms) {
    const auto path = FS::SanitizePath(path_, FS::DirectorySeparator::PlatformDefault);
    if (!FS::CreateDirs(path)) {
        return nullptr;
    }
    return std::shared_ptr<RealVfsDirectory>(new RealVfsDirectory(*this, path, perms));
}

VirtualDir RealVfsFilesystem::CopyDirectory(std::string_view old_path_,
                                            std::string_view new_path_) {
    // Unused
    return nullptr;
}

VirtualDir RealVfsFilesystem::MoveDirectory(std::string_view old_path_,
                                            std::string_view new_path_) {
    const auto old_path = FS::SanitizePath(old_path_, FS::DirectorySeparator::PlatformDefault);
    const auto new_path = FS::SanitizePath(new_path_, FS::DirectorySeparator::PlatformDefault);

    if (!FS::RenameDir(old_path, new_path)) {
        return nullptr;
    }
    return OpenDirectory(new_path, OpenMode::ReadWrite);
}

bool RealVfsFilesystem::DeleteDirectory(std::string_view path_) {
    const auto path = FS::SanitizePath(path_, FS::DirectorySeparator::PlatformDefault);
    return FS::RemoveDirRecursively(path);
}

std::shared_ptr<Common::FS::IOFile> RealVfsFilesystem::RefreshReference(const std::string& path,
                                                                        OpenMode perms,
                                                                        FileReference& reference) {
    {
        std::scoped_lock lk{list_lock};
        if (reference.file) {
            this->RemoveReferenceFromListLocked(reference);
            this->InsertReferenceIntoListLocked(reference);
            return reference.file;
        }
        this->EvictSingleReferenceLocked();
    }

    // Open outside list_lock so slow storage opens never stall unrelated file operations.
    auto opened = FS::FileOpen(path, ModeFlagsToFileAccessMode(perms), FS::FileType::BinaryFile);

    std::scoped_lock lk{list_lock};
    this->RemoveReferenceFromListLocked(reference);
    if (opened) {
        reference.file = opened;
        num_open_files++;
    }
    this->InsertReferenceIntoListLocked(reference);
    return reference.file;
}

void RealVfsFilesystem::DropReference(std::unique_ptr<FileReference>&& reference) {
    if (in_dtor)
        return;

    std::scoped_lock lk{list_lock};

    // Remove from list.
    this->RemoveReferenceFromListLocked(*reference);

    // Close the file.
    if (reference->file) {
        reference->file.reset();
        num_open_files--;
    }
}

void RealVfsFilesystem::EvictSingleReferenceLocked() {
    if (num_open_files < MaxOpenFiles || open_references.empty()) {
        return;
    }

    // Get and remove from list.
    auto& reference = open_references.back();
    this->RemoveReferenceFromListLocked(reference);

    // Close the file.
    if (reference.file) {
        reference.file.reset();
        num_open_files--;
    }

    // Reinsert into closed list.
    this->InsertReferenceIntoListLocked(reference);
}

void RealVfsFilesystem::InsertReferenceIntoListLocked(FileReference& reference) {
    if (reference.file) {
        open_references.push_front(reference);
    } else {
        closed_references.push_front(reference);
    }
}

void RealVfsFilesystem::RemoveReferenceFromListLocked(FileReference& reference) {
    if (reference.file) {
        open_references.erase(open_references.iterator_to(reference));
    } else {
        closed_references.erase(closed_references.iterator_to(reference));
    }
}

void RealVfsFilesystem::InvalidateCache() {
    std::scoped_lock lk{list_lock};
    for (auto& ref : open_references) {
        if (ref.file) {
            ref.file.reset();
        }
    }
    num_open_files = 0;
    while (!open_references.empty()) {
        auto& ref = open_references.front();
        open_references.erase(open_references.begin());
        closed_references.push_front(ref);
    }
    cache.clear();
}

struct RealVfsFile::ReadCache {
    static constexpr std::size_t BLOCK_SIZE = 64 * 1024;
    static constexpr std::size_t NUM_SLOTS = 16;
    struct Slot {
        u64 block_offset = (std::numeric_limits<u64>::max)();
        std::size_t valid_bytes = 0;
        u64 tick = 0;
        std::array<u8, BLOCK_SIZE> data{};
    };
    std::array<Slot, NUM_SLOTS> slots{};
    u64 lru_tick = 0;
    void Clear() {
        for (auto& s : slots) {
            s.block_offset = (std::numeric_limits<u64>::max)();
            s.valid_bytes = 0;
        }
    }
};

void RealVfsFile::InvalidateReadCache() const {
    if (read_cache) {
        read_cache->Clear();
    }
}

RealVfsFile::RealVfsFile(RealVfsFilesystem& base_, std::unique_ptr<FileReference> reference_,
                         const std::string& path_, OpenMode perms_, std::optional<u64> size_,
                         std::optional<std::string> parent_path_)
    : base(base_), base_alive(base_.alive_token), reference(std::move(reference_)), path(path_),
      parent_path(parent_path_ ? std::move(*parent_path_) : FS::GetParentPath(path_)),
      path_components(FS::SplitPathComponentsCopy(path_)), size(size_), perms(perms_) {}

RealVfsFile::~RealVfsFile() {
    if (auto alive = base_alive.lock(); alive && alive->load(std::memory_order_acquire)) {
        if (dirty_write && reference && reference->file) {
            reference->file->Flush();
        }
        base.DropReference(std::move(reference));
    } else if (reference && reference->file) {
        if (dirty_write) {
            reference->file->Flush();
        }
        reference->file.reset();
    }
}

std::shared_ptr<Common::FS::IOFile> RealVfsFile::AcquireFileHandleLocked() const {
    auto alive = base_alive.lock();
    if (!alive || !alive->load(std::memory_order_acquire)) {
        return nullptr;
    }
    return base.RefreshReference(path, perms, *reference);
}

std::string RealVfsFile::GetName() const {
#ifdef __ANDROID__
    if (path[0] != '/') {
        return FS::Android::GetFilename(path);
    }
#endif
    return path_components.empty() ? "" : std::string(path_components.back());
}

std::size_t RealVfsFile::GetSize() const {
    std::lock_guard<std::mutex> lk_io(io_mutex);
    if (size) {
        return *size;
    }
    auto handle = AcquireFileHandleLocked();
    return handle ? handle->GetSize() : 0;
}

bool RealVfsFile::Resize(std::size_t new_size) {
    std::lock_guard<std::mutex> lk_io(io_mutex);
    size.reset();
    InvalidateReadCache();
    auto handle = AcquireFileHandleLocked();
    if (!handle) {
        return false;
    }
    handle->Flush();
    dirty_write = false;
    return handle->SetSize(new_size);
}

VirtualDir RealVfsFile::GetContainingDirectory() const {
    auto alive = base_alive.lock();
    if (!alive || !alive->load(std::memory_order_acquire)) {
        return nullptr;
    }
    return base.OpenDirectory(parent_path, perms);
}

bool RealVfsFile::IsWritable() const {
    return True(perms & OpenMode::Write);
}

bool RealVfsFile::IsReadable() const {
    return True(perms & OpenMode::Read);
}

std::size_t RealVfsFile::Read(u8* data, std::size_t length, std::size_t offset) const {
    if (length == 0) {
        return 0;
    }
    // S2-CORE-33: Execute large read-only positional ReadAt (OVERLAPPED / pread) outside io_mutex
    // so 6-8 Switch 2 CPU cores and asset streaming threads never serialize on a single ROM mutex.
    if (!IsWritable() && length > 32 * 1024) {
        std::shared_ptr<Common::FS::IOFile> ro_handle;
        {
            std::lock_guard<std::mutex> lk_io(io_mutex);
            ro_handle = AcquireFileHandleLocked();
        }
        return ro_handle ? ro_handle->ReadAt(data, length, offset) : 0;
    }
    std::lock_guard<std::mutex> lk_io(io_mutex);
    auto handle = AcquireFileHandleLocked();
    if (!handle) {
        return 0;
    }
    if (dirty_write) {
        handle->Flush();
        dirty_write = false;
    }
    if (!IsWritable() && length <= 32 * 1024) {
        if (!read_cache) {
            read_cache = std::make_unique<ReadCache>();
        }
        std::size_t total_read = 0;
        while (total_read < length) {
            const u64 cur_off = static_cast<u64>(offset + total_read);
            const u64 blk_base = (cur_off / ReadCache::BLOCK_SIZE) * ReadCache::BLOCK_SIZE;
            const std::size_t blk_off = static_cast<std::size_t>(cur_off - blk_base);
            ReadCache::Slot* hit = nullptr;
            ReadCache::Slot* lru = &read_cache->slots[0];
            for (auto& s : read_cache->slots) {
                if (s.block_offset == blk_base) {
                    hit = &s;
                    break;
                }
                if (s.tick < lru->tick) {
                    lru = &s;
                }
            }
            if (!hit) {
                hit = lru;
                hit->block_offset = blk_base;
                hit->valid_bytes = handle->ReadAt(hit->data.data(), ReadCache::BLOCK_SIZE, static_cast<size_t>(blk_base));
            }
            hit->tick = ++read_cache->lru_tick;
            if (blk_off >= hit->valid_bytes) {
                break;
            }
            const std::size_t avail = hit->valid_bytes - blk_off;
            const std::size_t to_copy = (std::min)(avail, length - total_read);
            std::memcpy(data + total_read, hit->data.data() + blk_off, to_copy);
            total_read += to_copy;
            if (total_read < length && hit->valid_bytes < ReadCache::BLOCK_SIZE) {
                break;
            }
        }
        return total_read;
    }
    return handle->ReadAt(data, length, offset);
}

std::size_t RealVfsFile::Write(const u8* data, std::size_t length, std::size_t offset) {
    std::lock_guard<std::mutex> lk_io(io_mutex);
    size.reset();
    InvalidateReadCache();
    auto handle = AcquireFileHandleLocked();
    if (!handle || !handle->Seek(static_cast<s64>(offset))) {
        return 0;
    }
    dirty_write = true;
    return handle->WriteSpan(std::span{data, length});
}

bool RealVfsFile::Rename(std::string_view name) {
    auto alive = base_alive.lock();
    if (!alive || !alive->load(std::memory_order_acquire)) {
        return false;
    }
    return base.MoveFile(path, parent_path + '/' + std::string(name)) != nullptr;
}

// TODO(DarkLordZach): MSVC would not let me combine the following two functions using 'if
// constexpr' because there is a compile error in the branch not used.

template <>
std::vector<VirtualFile> RealVfsDirectory::IterateEntries<RealVfsFile, VfsFile>() const {
    if (perms == OpenMode::AllowAppend) {
        return {};
    }

    std::vector<VirtualFile> out;

    const FS::DirEntryCallable callback = [this,
                                           &out](const std::filesystem::directory_entry& entry) {
        const auto full_path_string = FS::PathToUTF8String(entry.path());

        out.emplace_back(base.OpenFileFromEntry(full_path_string, entry.file_size(), path, perms));

        return true;
    };

    FS::IterateDirEntries(path, callback, FS::DirEntryFilter::File);

    return out;
}

template <>
std::vector<VirtualDir> RealVfsDirectory::IterateEntries<RealVfsDirectory, VfsDirectory>() const {
    if (perms == OpenMode::AllowAppend) {
        return {};
    }

    std::vector<VirtualDir> out;

    const FS::DirEntryCallable callback = [this,
                                           &out](const std::filesystem::directory_entry& entry) {
        const auto full_path_string = FS::PathToUTF8String(entry.path());

        out.emplace_back(base.OpenDirectory(full_path_string, perms));

        return true;
    };

    FS::IterateDirEntries(path, callback, FS::DirEntryFilter::Directory);

    return out;
}

static std::string NormalizeVfsDirPath(const std::string& p) {
#ifdef _WIN32
    if (p.size() == 2 && p[1] == ':') {
        return p + '/';
    }
    if (p.size() == 3 && p[1] == ':' && (p[2] == '/' || p[2] == '\\')) {
        return std::string{p[0], ':', '/'};
    }
#endif
    return std::string(FS::RemoveTrailingSlash(p));
}

RealVfsDirectory::RealVfsDirectory(RealVfsFilesystem& base_, const std::string& path_,
                                   OpenMode perms_)
    : base(base_), path(NormalizeVfsDirPath(path_)), parent_path(FS::GetParentPath(path)),
      path_components(FS::SplitPathComponentsCopy(path)), perms(perms_) {
    if (!FS::Exists(path) && True(perms & OpenMode::Write)) {
        void(FS::CreateDirs(path));
    }
}

RealVfsDirectory::~RealVfsDirectory() = default;

VirtualFile RealVfsDirectory::GetFileRelative(std::string_view relative_path) const {
    const auto full_path = FS::SanitizePath(path + '/' + std::string(relative_path));
    if (!FS::Exists(full_path) || FS::IsDir(full_path)
        || !IsWithinRoot(FS::SanitizePath(path), full_path)) {
        return nullptr;
    }
    return base.OpenFile(full_path, perms);
}

VirtualDir RealVfsDirectory::GetDirectoryRelative(std::string_view relative_path) const {
    const auto full_path = FS::SanitizePath(path + '/' + std::string(relative_path));
    if (!FS::Exists(full_path) || !FS::IsDir(full_path)
        || !IsWithinRoot(FS::SanitizePath(path), full_path)) {
        return nullptr;
    }
    return base.OpenDirectory(full_path, perms);
}

VirtualFile RealVfsDirectory::GetFile(std::string_view name) const {
    return GetFileRelative(name);
}

VirtualDir RealVfsDirectory::GetSubdirectory(std::string_view name) const {
    return GetDirectoryRelative(name);
}

VirtualFile RealVfsDirectory::CreateFileRelative(std::string_view relative_path) {
    const auto full_path = FS::SanitizePath(path + '/' + std::string(relative_path));
    if (!FS::CreateParentDirs(full_path) || !IsWithinRoot(FS::SanitizePath(path), full_path)) {
        return nullptr;
    }
    return base.CreateFile(full_path, perms);
}

VirtualDir RealVfsDirectory::CreateDirectoryRelative(std::string_view relative_path) {
    const auto full_path = FS::SanitizePath(path + '/' + std::string(relative_path));
    return base.CreateDirectory(full_path, perms);
}

bool RealVfsDirectory::DeleteSubdirectoryRecursive(std::string_view name) {
    const auto full_path = FS::SanitizePath(this->path + '/' + std::string(name));
    return FS::RemoveDirRecursively(full_path);
}

std::vector<VirtualFile> RealVfsDirectory::GetFiles() const {
    return IterateEntries<RealVfsFile, VfsFile>();
}

FileTimeStampRaw RealVfsDirectory::GetFileTimeStamp(std::string_view path_) const {
    const auto full_path = FS::SanitizePath(path + '/' + std::string(path_));
    const auto fs_path = std::filesystem::path{FS::ToU8String(full_path)};

#ifdef _WIN32
    struct _stat64 file_status;
    const auto stat_result = _wstat64(fs_path.c_str(), &file_status);
#else
    struct stat file_status;
    const auto stat_result = stat(fs_path.c_str(), &file_status);
#endif

    if (stat_result != 0) {
        return {};
    }

    return {
        .created{static_cast<u64>(file_status.st_ctime)},
        .accessed{static_cast<u64>(file_status.st_atime)},
        .modified{static_cast<u64>(file_status.st_mtime)},
    };
}

std::vector<VirtualDir> RealVfsDirectory::GetSubdirectories() const {
    return IterateEntries<RealVfsDirectory, VfsDirectory>();
}

bool RealVfsDirectory::IsWritable() const {
    return True(perms & OpenMode::Write);
}

bool RealVfsDirectory::IsReadable() const {
    return True(perms & OpenMode::Read);
}

std::string RealVfsDirectory::GetName() const {
    return path_components.empty() ? "" : std::string(path_components.back());
}

VirtualDir RealVfsDirectory::GetParentDirectory() const {
    if (path_components.size() <= 1) {
        return nullptr;
    }

    return base.OpenDirectory(parent_path, perms);
}

VirtualDir RealVfsDirectory::CreateSubdirectory(std::string_view name) {
    const std::string subdir_path = (path + '/').append(name);
    return base.CreateDirectory(subdir_path, perms);
}

VirtualFile RealVfsDirectory::CreateFile(std::string_view name) {
    const std::string file_path = (path + '/').append(name);
    return base.CreateFile(file_path, perms);
}

bool RealVfsDirectory::DeleteSubdirectory(std::string_view name) {
    const std::string subdir_path = (path + '/').append(name);
    return FS::RemoveDir(subdir_path);
}

bool RealVfsDirectory::DeleteFile(std::string_view name) {
    const std::string file_path = (path + '/').append(name);
    return base.DeleteFile(file_path);
}

bool RealVfsDirectory::Rename(std::string_view name) {
    const std::string new_name = (parent_path + '/').append(name);
    return base.MoveDirectory(path, new_name) != nullptr;
}

std::string RealVfsDirectory::GetFullPath() const {
    auto out = path;
    std::replace(out.begin(), out.end(), '\\', '/');
    return out;
}

std::map<std::string, VfsEntryType, std::less<>> RealVfsDirectory::GetEntries() const {
    if (perms == OpenMode::AllowAppend) {
        return {};
    }

    std::map<std::string, VfsEntryType, std::less<>> out;

    const FS::DirEntryCallable callback = [&out](const std::filesystem::directory_entry& entry) {
        const auto filename = FS::PathToUTF8String(entry.path().filename());
        out.insert_or_assign(filename,
                             entry.is_directory() ? VfsEntryType::Directory : VfsEntryType::File);
        return true;
    };

    FS::IterateDirEntries(path, callback);

    return out;
}

} // namespace FileSys
