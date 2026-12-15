// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <cstring>
#include <condition_variable>
#include <limits>
#include <mutex>
#include <optional>

#include <fmt/format.h>
#include <nx_disk_source.hpp>
#include <nx_session.hpp>
#include <zstd.h>

#include "common/fs/fs.h"
#include "common/fs/fs_util.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/file_sys/common_funcs.h"
#include "core/file_sys/control_metadata.h"
#include "core/file_sys/nup_container.h"
#include "core/file_sys/nx_content.h"
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/program_metadata.h"
#include "core/file_sys/registered_cache.h"
#include "core/file_sys/romfs.h"
#include "core/file_sys/romfs_factory.h"
#include "core/file_sys/vfs/vfs.h"
#include "core/file_sys/vfs/vfs_vector.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/loader/deconstructed_rom_directory.h"
#include "core/loader/nsp.h"
#include "core/loader/nx.h"

namespace FileSys {

constexpr bool SameTitleOnAnyPlatform(u64 lhs, u64 rhs) noexcept {
    if (lhs == rhs) {
        return true;
    }
    const u8 lp = static_cast<u8>(lhs >> 56);
    const u8 rp = static_cast<u8>(rhs >> 56);
    return (lp == 0x01 || lp == 0x04) && (rp == 0x01 || rp == 0x04) &&
           (lhs & 0x00FFFFFFFFFFFFFFULL) == (rhs & 0x00FFFFFFFFFFFFFFULL);
}

namespace {

constexpr std::size_t MaxBlockBytes = 1024 * 1024;

// Decoder contexts belong to the mounted archive, not to the calling threads.
class DecoderPool {
    struct Slot {
        ZSTD_DCtx* context = nullptr;
        bool busy = false;
    };

public:
    explicit DecoderPool(std::size_t limit) : slots(limit) {}
    ~DecoderPool() {
        for (auto& slot : slots) {
            ZSTD_freeDCtx(slot.context);
        }
    }

    class Lease {
    public:
        explicit Lease(DecoderPool& pool_) : pool{pool_} {
            std::unique_lock lock{pool.mutex};
            pool.available.wait(lock, [&] {
                for (auto& candidate : pool.slots) {
                    if (!candidate.busy) {
                        slot = &candidate;
                        return true;
                    }
                }
                return false;
            });
            slot->busy = true;
        }
        ~Lease() {
            {
                std::scoped_lock lock{pool.mutex};
                slot->busy = false;
            }
            pool.available.notify_one();
        }
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;

        ZSTD_DCtx* Context() {
            if (slot->context == nullptr) {
                slot->context = ZSTD_createDCtx();
                if (slot->context != nullptr &&
                    ZSTD_isError(ZSTD_DCtx_setParameter(slot->context, ZSTD_d_windowLogMax, 20))) {
                    ZSTD_freeDCtx(slot->context);
                    slot->context = nullptr;
                }
            }
            return slot->context;
        }

    private:
        DecoderPool& pool;
        Slot* slot = nullptr;
    };

private:
    std::vector<Slot> slots;
    std::mutex mutex;
    std::condition_variable available;
};

// Decodes one block: a single Zstandard frame without dictionary, at most 1 MiB.
bool Decode(void* opaque, const u8* frame, std::size_t size, u8* output, std::size_t capacity,
            std::size_t* written, std::size_t* consumed) {
    if (size < 6 || capacity > MaxBlockBytes || std::memcmp(frame, "\x28\xb5\x2f\xfd", 4) != 0 ||
        ZSTD_getFrameContentSize(frame, size) != capacity ||
        ZSTD_getDictID_fromFrame(frame, size) != 0 ||
        ZSTD_findFrameCompressedSize(frame, size) != size) {
        return false;
    }
    const unsigned descriptor = frame[4];
    if ((descriptor & 0x1bu) != 0) {
        return false;
    }
    if ((descriptor & 0x20u) == 0) {
        const u64 base = u64{1} << (10 + (frame[5] >> 3));
        if (base + (base >> 3) * (frame[5] & 7u) > MaxBlockBytes) {
            return false;
        }
    }
    DecoderPool::Lease decoder{*static_cast<DecoderPool*>(opaque)};
    const auto context = decoder.Context();
    if (context == nullptr) {
        return false;
    }
    const auto result = ZSTD_decompressDCtx(context, output, capacity, frame, size);
    if (ZSTD_isError(result) || result != capacity) {
        return false;
    }
    *written = result;
    *consumed = size;
    return true;
}

class CodecSource final : public nx::RandomAccessSource {
public:
    CodecSource(std::shared_ptr<nx::RandomAccessSource> source_, std::size_t limit)
        : source{std::move(source_)}, decoder{limit} {}
    u64 size() const noexcept override {
        return source->size();
    }
    bool read_at(u64 offset, u8* output, std::size_t length) override {
        return source->read_at(offset, output, length);
    }

    std::shared_ptr<nx::RandomAccessSource> source;
    DecoderPool decoder;
};

// Reads through the VFS, for files without a host path (Android content URIs, memory).
class VfsSource final : public nx::RandomAccessSource {
public:
    explicit VfsSource(VirtualFile file_) : file{std::move(file_)}, file_size{file->GetSize()} {}
    u64 size() const noexcept override {
        return file_size;
    }
    bool read_at(u64 offset, u8* output, std::size_t length) override {
        if (offset > file_size || length > file_size - offset) {
            return false;
        }
        std::scoped_lock lock{mutex};
        return file->Read(output, length, static_cast<std::size_t>(offset)) == length;
    }

private:
    VirtualFile file;
    u64 file_size;
    std::mutex mutex;
};

class NxFile final : public VfsFile {
public:
    NxFile(std::shared_ptr<nx::Session> session_, nx::FileInfo info_, std::string name_,
           VirtualDir parent_)
        : session{std::move(session_)}, info{info_}, name{std::move(name_)},
          parent{std::move(parent_)}, cursor{std::make_shared<nx::ReadCursor>()} {}

    std::string GetName() const override {
        return name;
    }
    std::size_t GetSize() const override {
        return static_cast<std::size_t>(info.size);
    }
    bool Resize(std::size_t) override {
        return false;
    }
    VirtualDir GetContainingDirectory() const override {
        return parent;
    }
    bool IsWritable() const override {
        return false;
    }
    bool IsReadable() const override {
        return true;
    }
    std::size_t Read(u8* output, std::size_t length, std::size_t offset) const override {
        if (offset > info.size || (length != 0 && output == nullptr)) {
            return 0;
        }
        length = static_cast<std::size_t>(std::min<u64>(length, info.size - offset));
        const u64 chunk_size = u64{1} << info.chunk_log2;
        std::size_t done = 0;
        while (done < length) {
            // One block per call: a read spanning blocks is first staged in a buffer of its
            // whole length, then copied again.
            const u64 position = offset + done;
            const auto part = static_cast<std::size_t>(std::min<u64>(
                {length - done, chunk_size - position % chunk_size, session->max_read_bytes()}));
            if (part == 0 || !session->read(info.id, position, part, output + done, part, cursor)) {
                break;
            }
            done += part;
        }
        return done;
    }
    std::size_t Write(const u8*, std::size_t, std::size_t) override {
        return 0;
    }
    bool Rename(std::string_view) override {
        return false;
    }

private:
    std::shared_ptr<nx::Session> session;
    nx::FileInfo info;
    std::string name;
    VirtualDir parent;
    std::shared_ptr<nx::ReadCursor> cursor;
};

class NxDirectory final : public ReadOnlyVfsDirectory,
                          public std::enable_shared_from_this<NxDirectory> {
public:
    NxDirectory(std::shared_ptr<nx::Session> session_, nx::DirectoryHandle handle_,
                std::string name_, VirtualDir parent_ = {})
        : session{std::move(session_)}, handle{handle_}, name{std::move(name_)},
          parent{std::move(parent_)} {}

    VirtualFile GetFile(std::string_view file_name) const override {
        VirtualFile result;
        session->archive().enumerate(handle, [&](const nx::DirectoryEntryView& entry) {
            if (entry.type != nx::EntryType::file || entry.name != file_name) {
                return true;
            }
            result = MakeFile(entry);
            return false;
        });
        return result;
    }
    VirtualDir GetSubdirectory(std::string_view dir_name) const override {
        VirtualDir result;
        session->archive().enumerate(handle, [&](const nx::DirectoryEntryView& entry) {
            if (entry.type != nx::EntryType::directory || entry.name != dir_name) {
                return true;
            }
            result = MakeDirectory(entry);
            return false;
        });
        return result;
    }
    std::vector<VirtualFile> GetFiles() const override {
        std::vector<VirtualFile> result;
        session->archive().enumerate(handle, [&](const nx::DirectoryEntryView& entry) {
            if (entry.type == nx::EntryType::file) {
                if (auto file = MakeFile(entry)) {
                    result.push_back(std::move(file));
                }
            }
            return true;
        });
        return result;
    }
    std::vector<VirtualDir> GetSubdirectories() const override {
        std::vector<VirtualDir> result;
        session->archive().enumerate(handle, [&](const nx::DirectoryEntryView& entry) {
            if (entry.type == nx::EntryType::directory) {
                result.push_back(MakeDirectory(entry));
            }
            return true;
        });
        return result;
    }
    std::string GetName() const override {
        return name;
    }
    VirtualDir GetParentDirectory() const override {
        return parent;
    }

private:
    VirtualDir Self() const {
        return std::const_pointer_cast<NxDirectory>(shared_from_this());
    }
    VirtualFile MakeFile(const nx::DirectoryEntryView& entry) const {
        const auto info = session->archive().file_info(entry.file);
        if (!info || info.value->size > std::numeric_limits<std::size_t>::max()) {
            return nullptr;
        }
        return std::make_shared<NxFile>(session, *info.value, std::string(entry.name), Self());
    }
    VirtualDir MakeDirectory(const nx::DirectoryEntryView& entry) const {
        return std::make_shared<NxDirectory>(session, entry.directory, std::string(entry.name),
                                             Self());
    }

    std::shared_ptr<nx::Session> session;
    nx::DirectoryHandle handle;
    std::string name;
    VirtualDir parent;
};


// Opens a mounted NX archive. A host path, when given, is read through a pinned read-only
// handle; otherwise reads go through the VFS file.
nx::Result<std::shared_ptr<nx::Session>> OpenNxSession(VirtualFile file,
                                                        std::string_view host_path,
                                                        nx::SessionOptions options = {}) {
    using SessionResult = nx::Result<std::shared_ptr<nx::Session>>;
    if (options.parallel_reads == 0 || options.parallel_reads > 64) {
        return SessionResult::failure(nx::ErrorCode::invalid_argument,
                                      "invalid NX parallel-read bound");
    }
    if (file == nullptr) {
        return SessionResult::failure(nx::ErrorCode::invalid_argument, "no NX file");
    }
    try {
        std::shared_ptr<nx::RandomAccessSource> source;
        if (!host_path.empty() && !host_path.starts_with("content://")) {
            auto pinned = nx::DiskSource::open(
                std::filesystem::path(Common::FS::ToU8String(host_path)));
            if (!pinned) {
                return SessionResult::failure(pinned.error.code, pinned.error.message);
            }
            source = std::move(*pinned.value);
        } else {
            source = std::make_shared<VfsSource>(std::move(file));
        }
        auto codec = std::make_shared<CodecSource>(std::move(source), options.parallel_reads);
        options.reader.zstd = &Decode;
        options.reader.zstd_context = &codec->decoder;
        return nx::Session::open(std::move(codec), options);
    } catch (const std::bad_alloc&) {
        return SessionResult::failure(nx::ErrorCode::resource_limit,
                                      "NX source allocation failed");
    } catch (const std::filesystem::filesystem_error& error) {
        return SessionResult::failure(nx::ErrorCode::io, error.what());
    }
}

// The header and Catalog only: no Manifest mount and no prefetch thread, enough to list a game.
struct NxCatalog {
    std::shared_ptr<nx::RandomAccessSource> source;
    nx::Archive archive;
};

std::optional<NxCatalog> OpenNxCatalog(VirtualFile file) try {
    if (file == nullptr) {
        return std::nullopt;
    }
    NxCatalog catalog{std::make_shared<VfsSource>(std::move(file)), {}};
    auto opened = nx::Archive::open(*catalog.source);
    if (!opened) {
        return std::nullopt;
    }
    catalog.archive = std::move(*opened.value);
    return catalog;
} catch (const std::bad_alloc&) {
    LOG_ERROR(Loader, "NX catalog source allocation failed");
    return std::nullopt;
}

// Read-only view of one snapshot. Every file and directory keeps the session alive.
VirtualDir NxSnapshotDirectory(std::shared_ptr<nx::Session> session, u32 snapshot) {
    auto root = session->archive().root_directory(snapshot);
    if (!root) {
        return nullptr;
    }
    return std::make_shared<NxDirectory>(std::move(session), *root.value, "nx");
}

} // namespace

} // namespace FileSys

namespace Loader {

namespace {

constexpr u32 Absent = 0xffffffffu;

// A standalone update (as added from an update folder) depends on no base snapshot.
enum SnapshotType : u8 { Base = 0, Update = 1, AddOn = 2, StandaloneUpdate = 3 };

bool IsUpdate(u8 type) {
    return type == Update || type == StandaloneUpdate;
}

// The Catalog language tag for the configured system language.
std::string_view PreferredLanguageTag() {
    switch (Settings::values.language_index.GetValue()) {
    case Settings::Language::EnglishBritish:
        return "en-gb";
    case Settings::Language::Japanese:
        return "ja";
    case Settings::Language::French:
        return "fr";
    case Settings::Language::FrenchCanadian:
        return "fr-ca";
    case Settings::Language::German:
        return "de";
    case Settings::Language::Spanish:
        return "es";
    case Settings::Language::SpanishLatin:
        return "es-419";
    case Settings::Language::Italian:
        return "it";
    case Settings::Language::Dutch:
        return "nl";
    case Settings::Language::Portuguese:
        return "pt";
    case Settings::Language::PortugueseBrazilian:
        return "pt-br";
    case Settings::Language::Russian:
        return "ru";
    case Settings::Language::Korean:
        return "ko";
    case Settings::Language::Chinese:
    case Settings::Language::ChineseSimplified:
        return "zh-hans";
    case Settings::Language::ChineseTraditional:
    case Settings::Language::Taiwanese:
        return "zh-hant";
    case Settings::Language::Polish:
        return "pl";
    case Settings::Language::Thai:
        return "th";
    default:
        return "en-us";
    }
}

bool IsAddonDisabledLocal(u64 program_id, std::string_view name) {
    const auto disabled = Settings::GetDisabledAddons(program_id);
    return std::ranges::find(disabled, name) != disabled.end();
}

bool UpdateDisabled(u64 program_id, u32) {
    return IsAddonDisabledLocal(program_id, "Update") ||
           IsAddonDisabledLocal(program_id, "EmbeddedUpdate");
}

std::string HostPath(const FileSys::VirtualFile& file) {
    if (file == nullptr) {
        return {};
    }
    auto path = file->GetFullPath();
    if (path.starts_with("content://")) {
        return path;
    }
    return Common::FS::IsFile(Common::FS::ToU8String(path)) ? path : std::string{};
}

void CopyText(std::span<char> out, std::string_view text) {
    const auto length = std::min(text.size(), out.size() - 1);
    text.copy(out.data(), length);
    out[length] = '\0';
}

} // namespace

struct AppLoader_NX::Impl {
    Core::System* system = nullptr;
    ResultStatus status = ResultStatus::ErrorBadPFSHeader;
    std::shared_ptr<nx::Session> session;
    u32 app = Absent;
    u32 selected = Absent;
    u32 selected_program = Absent;
    u64 program_id = 0;
    std::vector<u64> program_ids;

    // An extracted-tree snapshot (exefs/ and romfs/ at its root).
    bool tree = false;
    FileSys::VirtualDir tree_romfs_dir;
    FileSys::VirtualFile tree_romfs;
    std::once_flag tree_romfs_once;
    std::unique_ptr<AppLoader_DeconstructedRomDirectory> tree_executable;
    std::unique_ptr<FileSys::NACP> nacp;

    // Native NCA content: the base snapshot seen as an NSP; updates and add-ons are given to
    // the content provider, as separate update files would be.
    std::unique_ptr<AppLoader_NSP> native;
    std::vector<FileSys::VirtualFile> native_extras;

    const nx::Archive& Archive() const {
        return session->archive();
    }

    bool IsTree(u32 si) const {
        static constexpr std::array<u8, 16> none{};
        const auto& s = Archive().snapshots()[si];
        if (s.content_id != none || (s.flags & 2) != 0 || s.type == AddOn) {
            return false;
        }
        const auto root = FileSys::NxSnapshotDirectory(session, si);
        return root != nullptr && root->GetSubdirectory("exefs") != nullptr;
    }

    // The snapshot the program starts from: its newest enabled update, else its base.
    u32 Latest(u32 pi) const {
        u32 found = Absent;
        const auto id = Archive().programs()[pi].id;
        const auto& snapshots = Archive().snapshots();
        for (u32 i = 0; i < snapshots.size(); ++i) {
            const auto& s = snapshots[i];
            if (s.program_index != pi || s.type == AddOn) {
                continue;
            }
            if (IsUpdate(s.type) && UpdateDisabled(id, s.numeric_version)) {
                continue;
            }
            if (found == Absent || s.numeric_version > snapshots[found].numeric_version ||
                (s.numeric_version == snapshots[found].numeric_version &&
                 s.type > snapshots[found].type)) {
                found = i;
            }
        }
        return found;
    }

    // The base snapshot an update depends on.
    u32 BaseOf(u32 si) const {
        if (Archive().snapshots()[si].type == Base) {
            return si;
        }
        u32 result = Absent;
        Archive().dependencies(si, [&](const nx::Dependency& d) {
            if (d.kind != 1) {
                return true;
            }
            const auto& snapshots = Archive().snapshots();
            for (u32 i = 0; i < snapshots.size(); ++i) {
                if (snapshots[i].identity == d.target_identity) {
                    result = i;
                }
            }
            return true;
        });
        return result;
    }

    // The display version of a snapshot. An update added from a bare folder records none:
    // its version number is shown instead.
    std::string DisplayVersion(u32 si) const {
        std::string version{Archive().snapshot_display_version(si)};
        const auto& s = Archive().snapshots()[si];
        if (version.empty() && IsUpdate(s.type)) {
            version = fmt::format("v{}", s.numeric_version);
        }
        return version;
    }

    void LoadNacp(u32 si) {
        for (const u32 index :
             {Archive().snapshots()[si].nacp_index, Archive().applications()[app].nacp_index}) {
            if (index == Absent) {
                continue;
            }
            auto bytes = session->media(index);
            if (!bytes || bytes.value->size() < sizeof(FileSys::RawNACP)) {
                continue;
            }
            nacp = std::make_unique<FileSys::NACP>(
                std::make_shared<FileSys::VectorVfsFile>(std::move(*bytes.value), "control.nacp"));
            return;
        }
        // No native NACP: describe the title from the Catalog, as the NUP loader does.
        nacp = std::make_unique<FileSys::NACP>();
        auto& raw = nacp->raw;
        CopyText(raw.language_entries.language_entries[0].application_name, Archive().title(app));
        CopyText(raw.language_entries.language_entries[0].developer_name,
                 Archive().publisher(app));
        CopyText(raw.version_string, DisplayVersion(si));
        raw.save_data_owner_id = Archive().applications()[app].id;
        nacp->language_entries.assign(raw.language_entries.language_entries.begin(),
                                      raw.language_entries.language_entries.end());
    }

    void OpenTree(u32 pi) {
        const auto& s = Archive().snapshots()[selected];
        const auto root = FileSys::NxSnapshotDirectory(session, selected);
        const auto exefs = root != nullptr ? root->GetSubdirectory("exefs") : nullptr;
        if (exefs == nullptr) {
            return;
        }
        program_id = Archive().programs()[pi].id;

        const auto main = exefs->GetFile("main");
        std::array<u8, 96> nso{};
        if (main == nullptr || main->Read(nso.data(), nso.size()) != nso.size() ||
            std::memcmp(nso.data(), "NSO0", 4) != 0) {
            status = ResultStatus::ErrorLoadingNSO;
            return;
        }
        static constexpr std::array<u8, 32> no_build_id{};
        if (s.build_id != no_build_id &&
            !std::equal(s.build_id.begin(), s.build_id.end(), nso.begin() + 64)) {
            status = ResultStatus::ErrorLoadingNSO;
            return;
        }
        FileSys::ProgramMetadata metadata;
        const auto npdm = exefs->GetFile("main.npdm");
        if (npdm == nullptr || metadata.Load(npdm) != ResultStatus::Success ||
            metadata.GetTitleID() != program_id) {
            status = ResultStatus::ErrorBadNPDMHeader;
            return;
        }
        // Built on first use: listing the game needs only its metadata.
        tree_romfs_dir = root->GetSubdirectory("romfs");
        LoadNacp(selected);
        tree_executable = std::make_unique<AppLoader_DeconstructedRomDirectory>(exefs, true);
        tree = true;
        status = ResultStatus::Success;
    }

    FileSys::VirtualFile SnapshotPackage(u32 si, u32 patch = Absent) const {
        const auto root = FileSys::NxSnapshotDirectory(session, si);
        if (root == nullptr) {
            return nullptr;
        }
        // Native snapshots hold decrypted NCAs: their tickets and certificates are left out so
        // no title key is imported.
        auto files = root->GetFiles();
        if (patch != Absent && patch != si) {
            const auto update = FileSys::NxSnapshotDirectory(session, patch);
            if (!update)
                return nullptr;
            for (const auto& update_file : update->GetFiles()) {
                if (std::ranges::find(files, update_file->GetName(), &FileSys::VfsFile::GetName) ==
                    files.end())
                    files.push_back(update_file);
            }
        }
        std::erase_if(files, [](const FileSys::VirtualFile& entry) {
            const auto name = entry->GetName();
            return name.ends_with(".tik") || name.ends_with(".cert");
        });
        return FileSys::BuildPartitionFile(fmt::format("snapshot{}.nsp", si), std::move(files));
    }

    void OpenNative(u32 pi, u64 wanted) {
        const auto base = BaseOf(selected);
        if (base == Absent) {
            status = ResultStatus::ErrorNSPMissingProgramNCA;
            return;
        }
        program_id = wanted;
        auto package = SnapshotPackage(base, selected);
        if (package == nullptr) {
            return;
        }
        native =
            std::make_unique<AppLoader_NSP>(std::move(package), system->GetFileSystemController(),
                                            system->GetContentProvider(), wanted, 0);
        u64 child_id{};
        if (native->ReadProgramId(child_id) == ResultStatus::Success) {
            program_id = child_id;
        }
        const auto& owner = Archive().applications()[app];
        for (u32 si = owner.first_snapshot; si < owner.first_snapshot + owner.snapshot_count;
             ++si) {
            const auto type = Archive().snapshots()[si].type;
            if (((type == Update && si == selected) || type == AddOn) &&
                !Archive().snapshots()[si].addon_title_id()) {
                if (auto extra = SnapshotPackage(si)) {
                    native_extras.push_back(std::move(extra));
                }
            }
        }
        LoadNacp(selected);
        status = ResultStatus::Success;
    }

    void Open(FileSys::VirtualFile nx_file, u64 requested, std::size_t program_index) {
        auto opened = FileSys::OpenNxSession(nx_file, HostPath(nx_file));
        if (!opened) {
            LOG_ERROR(Loader, "Cannot open NX archive {}: {}", nx_file->GetName(),
                      opened.error.message);
            return;
        }
        session = std::move(*opened.value);
        const auto& a = Archive();
        using Matcher = bool (*)(u64, u64);
        static constexpr std::array<Matcher, 3> matchers{
            [](u64 id, u64 wanted) { return id == wanted; },
            [](u64 id, u64 wanted) { return FileSys::SameTitleOnAnyPlatform(id, wanted); },
            [](u64 id, u64 wanted) {
                return FileSys::SameTitleOnAnyPlatform(FileSys::GetBaseTitleID(id),
                                                       FileSys::GetBaseTitleID(wanted));
            },
        };
        for (const auto matches : matchers) {
            for (u32 i = 0; i < a.applications().size() && app == Absent; ++i) {
                const auto& owner = a.applications()[i];
                if (owner.platform != 1 && owner.platform != 2) {
                    continue;
                }
                bool found = requested == 0 || matches(owner.id, requested);
                for (u32 p = owner.first_program;
                     p != Absent && p < owner.first_program + owner.program_count; ++p) {
                    found |= matches(a.programs()[p].id, requested);
                }
                if (found) {
                    app = i;
                }
            }
        }
        if (app == Absent) {
            status = ResultStatus::ErrorNSPMissingProgramNCA;
            return;
        }
        const auto& owner = a.applications()[app];
        const auto find_program = [&](u64 wanted) {
            for (const auto matches : {matchers[0], matchers[1]}) {
                for (u32 p = owner.first_program;
                     p != Absent && p < owner.first_program + owner.program_count; ++p) {
                    if (matches(a.programs()[p].id, wanted)) {
                        return p;
                    }
                }
            }
            return Absent;
        };
        u32 main_program = Absent;
        for (u32 p = owner.first_program;
             p != Absent && p < owner.first_program + owner.program_count; ++p) {
            program_ids.push_back(a.programs()[p].id);
            if (a.programs()[p].kind == 0 && main_program == Absent) {
                main_program = p;
            }
        }
        u32 pi = main_program;
        if (requested != 0) {
            pi = find_program(requested);
        }
        u64 wanted = requested;
        if (pi != Absent) {
            wanted = a.programs()[pi].id;
        }
        wanted += program_index;
        const u32 target = find_program(wanted);
        if (target != Absent) {
            wanted = a.programs()[target].id;
        }
        pi = main_program;
        if (target != Absent && Latest(target) != Absent) {
            pi = target;
        }
        if (pi == Absent) {
            status = ResultStatus::ErrorNSPMissingProgramNCA;
            return;
        }
        selected_program = pi;
        program_id = a.programs()[pi].id;
        selected = Latest(pi);
        if (selected == Absent) {
            status = ResultStatus::ErrorNSPMissingProgramNCA;
            return;
        }
        if (IsTree(selected)) {
            if (wanted != program_id) {
                status = ResultStatus::ErrorNSPMissingProgramNCA;
                return;
            }
            OpenTree(pi);
        } else {
            OpenNative(pi, wanted);
        }
    }
};

AppLoader_NX::AppLoader_NX(Core::System& system, FileSys::VirtualFile file_, u64 program_id,
                           std::size_t program_index)
    : AppLoader(file_), impl{std::make_unique<Impl>()} {
    impl->system = &system;
    impl->Open(std::move(file_), program_id, program_index);
}



AppLoader_NX::~AppLoader_NX() = default;

FileType AppLoader_NX::IdentifyType(const FileSys::VirtualFile& nx_file) {
    // Two 4 KiB header slots; the reader recovers an archive whose first slot is damaged.
    constexpr std::size_t PageSize = 4096;
    if (nx_file == nullptr || nx_file->GetSize() < 2 * PageSize) {
        return FileType::Error;
    }
    for (const std::size_t page : {std::size_t{0}, PageSize}) {
        std::array<u8, 4> magic{};
        if (nx_file->Read(magic.data(), magic.size(), page) == magic.size() &&
            std::memcmp(magic.data(), "NXAR", 4) == 0) {
            return FileType::NX;
        }
    }
    return FileType::Error;
}

bool AppLoader_NX::IsBootable(const FileSys::VirtualFile& nx_file) {
    if (IdentifyType(nx_file) != FileType::NX) {
        return false;
    }
    const auto catalog = FileSys::OpenNxCatalog(nx_file);
    if (!catalog) {
        return false;
    }
    const auto& a = catalog->archive;
    return std::any_of(a.snapshots().begin(), a.snapshots().end(), [&](const nx::Snapshot& s) {
        return s.type != AddOn && s.program_index < a.programs().size() &&
               a.programs()[s.program_index].kind == 0 &&
               (a.applications()[a.programs()[s.program_index].application_index].platform == 1 ||
                a.applications()[a.programs()[s.program_index].application_index].platform == 2);
    });
}

u8 AppLoader_NX::ReadPlatform(const FileSys::VirtualFile& nx_file, u64 program_id) {
    if (IdentifyType(nx_file) != FileType::NX) {
        return 0;
    }
    const auto catalog = FileSys::OpenNxCatalog(nx_file);
    if (!catalog) {
        return 0;
    }
    const auto& a = catalog->archive;
    for (const auto& program : a.programs()) {
        const auto& owner = a.applications()[program.application_index];
        if (program_id == 0 || program.id == program_id || owner.id == program_id) {
            return owner.platform;
        }
    }
    return 0;
}

bool AppLoader_NX::IsSwitch2Program() {
    FileSys::ProgramMetadata metadata;
    if (ReadProgramMetadata(metadata) == ResultStatus::Success)
        return metadata.IsSwitch2();
    return impl->app != Absent && impl->Archive().applications()[impl->app].platform == 2;
}

ResultStatus AppLoader_NX::ReadProgramMetadata(FileSys::ProgramMetadata& out) {
    if (impl->status != ResultStatus::Success) {
        return impl->status;
    }
    if (impl->tree) {
        const auto root = FileSys::NxSnapshotDirectory(impl->session, impl->selected);
        const auto exefs = root != nullptr ? root->GetSubdirectory("exefs") : nullptr;
        const auto npdm = exefs != nullptr ? exefs->GetFile("main.npdm") : nullptr;
        return npdm != nullptr ? out.Load(npdm) : ResultStatus::ErrorBadNPDMHeader;
    }
    return ResultStatus::ErrorNotImplemented;
}

void AppLoader_NX::RegisterContent(FileSys::ManualContentProvider& provider) const {
    if (impl->status != ResultStatus::Success) {
        return;
    }
    for (const auto& extra : impl->native_extras) {
        provider.AddEntriesFromContainer(extra, false, impl->program_id);
    }
}

AppLoader::LoadResult AppLoader_NX::Load(Kernel::KProcess& process, Core::System& system) {
    if (is_loaded) {
        return {ResultStatus::ErrorAlreadyLoaded, {}};
    }
    if (impl->status != ResultStatus::Success) {
        return {impl->status, {}};
    }
    // The frontend owns this provider; the game list fills it the same way.
    if (const auto* slot = system.GetContentProviderUnion().GetSlotProvider(
            FileSys::ContentProviderUnionSlot::FrontendManual); publish_native_extras && slot) {
        RegisterContent(*const_cast<FileSys::ManualContentProvider*>(
            static_cast<const FileSys::ManualContentProvider*>(slot)));
    }
    // Set Switch 2 state before loading so KProcess::LoadFromMetadata sees accurate properties.
    Settings::SetCurrentProgramIsSwitch2(IsSwitch2Program());
    const auto result = impl->tree ? impl->tree_executable->Load(process, system)
                                   : impl->native->Load(process, system);
    if (result.first != ResultStatus::Success) {
        return result;
    }
    if (impl->tree) {
        auto& fs = system.GetFileSystemController();
        if (fs.RegisterProcess(process.GetProcessId(), impl->program_id,
                std::make_shared<FileSys::RomFSFactory>(*this, system.GetContentProvider(), fs))
                .IsError()) {
            return {ResultStatus::ErrorNotInitialized, {}};
        }
    }
    Settings::values.current_program_id.SetValue(impl->program_id);
    is_loaded = true;
    return result;
}

ResultStatus AppLoader_NX::VerifyIntegrity(std::function<bool(size_t, size_t)> progress_callback) {
    if (impl->session == nullptr) {
        return impl->status;
    }
    if (progress_callback && !progress_callback(0, 1)) {
        return ResultStatus::ErrorIntegrityVerificationFailed;
    }
    if (!impl->session->verify_all()) {
        return ResultStatus::ErrorIntegrityVerificationFailed;
    }
    if (progress_callback) {
        progress_callback(1, 1);
    }
    return ResultStatus::Success;
}

ResultStatus AppLoader_NX::ReadRomFS(FileSys::VirtualFile& out_file) {
    if (impl->status != ResultStatus::Success) {
        return impl->status;
    }
    if (!impl->tree) {
        return impl->native->ReadRomFS(out_file);
    }
    std::call_once(impl->tree_romfs_once, [this] {
        if (impl->tree_romfs_dir != nullptr) {
            impl->tree_romfs = FileSys::CreateRomFS(impl->tree_romfs_dir);
        }
    });
    out_file = impl->tree_romfs;
    return out_file != nullptr ? ResultStatus::Success : ResultStatus::ErrorNoRomFS;
}

ResultStatus AppLoader_NX::ReadUpdateRaw(FileSys::VirtualFile& out_file) {
    if (impl->status != ResultStatus::Success || impl->tree) {
        return ResultStatus::ErrorNoPackedUpdate;
    }
    return impl->native->ReadUpdateRaw(out_file);
}

bool AppLoader_NX::IsRomFSUpdatable() const {
    // A tree snapshot is already the complete updated view.
    return !impl->tree;
}

ResultStatus AppLoader_NX::ReadProgramId(u64& out_program_id) {
    if (impl->status != ResultStatus::Success) {
        return impl->status;
    }
    out_program_id = impl->program_id;
    return ResultStatus::Success;
}

ResultStatus AppLoader_NX::ReadProgramIds(std::vector<u64>& out_program_ids) {
    if (impl->status != ResultStatus::Success) {
        return impl->status;
    }
    out_program_ids.insert(out_program_ids.end(), impl->program_ids.begin(),
                           impl->program_ids.end());
    return ResultStatus::Success;
}

ResultStatus AppLoader_NX::ReadIcon(std::vector<u8>& buffer) {
    if (impl->status != ResultStatus::Success) {
        return impl->status;
    }
    const auto& a = impl->Archive();
    const auto& owner = a.applications()[impl->app];
    u32 icon = Absent;
    for (const auto tag : {PreferredLanguageTag(), std::string_view{"en-us"}}) {
        for (u32 i = owner.first_localized; i < owner.first_localized + owner.localized_count;
             ++i) {
            if (icon == Absent && a.localized_language(i) == tag) {
                icon = a.localized_entries()[i].icon_index;
            }
        }
    }
    if (icon == Absent) {
        icon = owner.icon_index;
    }
    if (icon == Absent) {
        return ResultStatus::ErrorNoIcon;
    }
    auto bytes = impl->session->media(icon);
    if (!bytes) {
        return ResultStatus::ErrorNoIcon;
    }
    buffer = std::move(*bytes.value);
    return ResultStatus::Success;
}

ResultStatus AppLoader_NX::ReadTitle(std::string& title) {
    if (impl->status != ResultStatus::Success) {
        return impl->status;
    }
    const auto& a = impl->Archive();
    const auto& owner = a.applications()[impl->app];
    for (u32 i = owner.first_localized; i < owner.first_localized + owner.localized_count; ++i) {
        if (a.localized_language(i) == PreferredLanguageTag() && !a.localized_title(i).empty()) {
            title = a.localized_title(i);
            return ResultStatus::Success;
        }
    }
    title = a.title(impl->app);
    return title.empty() ? ResultStatus::ErrorNoControl : ResultStatus::Success;
}

ResultStatus AppLoader_NX::ReadControlData(FileSys::NACP& control) {
    if (impl->status != ResultStatus::Success) {
        return impl->status;
    }
    if (impl->nacp == nullptr) {
        return ResultStatus::ErrorNoControl;
    }
    control = *impl->nacp;
    return ResultStatus::Success;
}

ResultStatus AppLoader_NX::ReadDisplayVersion(std::string& version) {
    if (impl->status != ResultStatus::Success) {
        return impl->status;
    }
    version = impl->DisplayVersion(impl->selected);
    return version.empty() ? AppLoader::ReadDisplayVersion(version) : ResultStatus::Success;
}

ResultStatus AppLoader_NX::ReadNSOModules(Modules& modules) {
    if (impl->status != ResultStatus::Success) {
        return impl->status;
    }
    return impl->tree ? impl->tree_executable->ReadNSOModules(modules)
                      : impl->native->ReadNSOModules(modules);
}

} // namespace Loader
