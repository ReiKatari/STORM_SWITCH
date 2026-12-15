// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <random>
#include <regex>
#include <thread>
#include <openssl/evp.h>
#include "common/assert.h"
#include "common/cityhash.h"
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/hex_util.h"
#include "common/logging.h"
#include "common/random.h"
#include "common/string_util.h"
#include "core/crypto/key_manager.h"
#include "core/file_sys/card_image.h"
#include "core/file_sys/common_funcs.h"
#include "core/file_sys/content_archive.h"
#include "core/file_sys/control_metadata.h"
#include "core/file_sys/nca_metadata.h"
#include "core/file_sys/registered_cache.h"
#include "core/file_sys/romfs.h"
#include "core/file_sys/submission_package.h"
#include "core/file_sys/vfs/vfs_concat.h"
#include "core/loader/loader.h"

namespace FileSys {

// The size of blocks to use when vfs raw copying into nand.
constexpr size_t VFS_RC_LARGE_COPY_BLOCK = 0x400000;

std::string ContentProviderEntry::DebugInfo() const {
    return fmt::format("title_id={:016X}, content_type={:02X}", title_id, static_cast<u8>(type));
}

bool operator<(const ContentProviderEntry& lhs, const ContentProviderEntry& rhs) {
    return (lhs.title_id < rhs.title_id) || (lhs.title_id == rhs.title_id && lhs.type < rhs.type);
}

bool operator==(const ContentProviderEntry& lhs, const ContentProviderEntry& rhs) {
    return std::tie(lhs.title_id, lhs.type) == std::tie(rhs.title_id, rhs.type);
}

bool operator!=(const ContentProviderEntry& lhs, const ContentProviderEntry& rhs) {
    return !operator==(lhs, rhs);
}

static bool IsAsciiHex(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static bool FollowsTwoDigitDirFormat(std::string_view name) {
    return name.size() == 8 && name.starts_with("000000") && IsAsciiHex(name[6]) &&
           IsAsciiHex(name[7]);
}

static bool FollowsNcaIdFormat(std::string_view name) {
    const size_t size = name.size();
    if (size == 36) {
        if (!name.ends_with(".nca")) {
            return false;
        }
    } else if (size == 41) {
        if (!name.ends_with(".cnmt.nca")) {
            return false;
        }
    } else {
        return false;
    }
    for (size_t i = 0; i < 32; ++i) {
        if (!IsAsciiHex(name[i])) {
            return false;
        }
    }
    return true;
}

static std::string GetRelativePathFromNcaID(const std::array<u8, 16>& nca_id, bool second_hex_upper,
                                            bool within_two_digit, bool cnmt_suffix) {
    const auto nca_str = Common::HexToString(nca_id, second_hex_upper);

    if (!within_two_digit) {
        const auto format_str = fmt::runtime(cnmt_suffix ? "{}.cnmt.nca" : "/{}.nca");
        return fmt::format(format_str, nca_str);
    }

    Core::Crypto::SHA256Hash hash{};
    u32 hash_len = 0;
    EVP_Digest(nca_id.data(), nca_id.size(), hash.data(), &hash_len, EVP_sha256(), nullptr);

    const auto format_str =
        fmt::runtime(cnmt_suffix ? "/000000{:02X}/{}.cnmt.nca" : "/000000{:02X}/{}.nca");

    LOG_DEBUG(Loader, "Decoded {} bytes, nca id {}", hash_len, nca_str);

    return fmt::format(format_str, hash[0], nca_str);
}

static std::string GetCNMTName(TitleType type, u64 title_id) {
    static constexpr std::array<const char*, 9> TITLE_TYPE_NAMES{
        "SystemProgram",
        "SystemData",
        "SystemUpdate",
        "BootImagePackage",
        "BootImagePackageSafe",
        "Application",
        "Patch",
        "AddOnContent",
        "" ///< Currently unknown 'DeltaTitle'
    };

    auto index = static_cast<std::size_t>(type);
    // If the index is after the jump in TitleType, subtract it out.
    if (index >= static_cast<std::size_t>(TitleType::Application)) {
        index -= static_cast<std::size_t>(TitleType::Application) -
                 static_cast<std::size_t>(TitleType::FirmwarePackageB);
    }
    return fmt::format("{}_{:016x}.cnmt", TITLE_TYPE_NAMES[index], title_id);
}

static std::shared_ptr<NSP> OpenContainerAsNsp(const VirtualFile& file, Loader::FileType type) {
    if (!file) {
        return nullptr;
    }

    if (type == Loader::FileType::Unknown || type == Loader::FileType::Error) {
        type = Loader::IdentifyFile(file);
        if (type == Loader::FileType::Unknown) {
            type = Loader::GuessFromFilename(file->GetName());
        }
    }

    if (type == Loader::FileType::NSP) {
        auto nsp = std::make_shared<NSP>(file);
        return nsp->GetStatus() == Loader::ResultStatus::Success ? nsp : nullptr;
    }

    if (type == Loader::FileType::XCI) {
        XCI xci(file);
        if (xci.GetStatus() != Loader::ResultStatus::Success) {
            return nullptr;
        }

        auto secure_partition = xci.GetSecurePartitionNSP();
        if (secure_partition == nullptr) {
            return nullptr;
        }

        return secure_partition;
    }

    // SAF-backed files can occasionally fail type-guessing despite being valid NSP/XCI.
    // As a last resort, probe both container parsers directly.
    {
        auto nsp = std::make_shared<NSP>(file);
        if (nsp->GetStatus() == Loader::ResultStatus::Success) {
            return nsp;
        }
    }
    {
        XCI xci(file);
        if (xci.GetStatus() == Loader::ResultStatus::Success) {
            auto secure_partition = xci.GetSecurePartitionNSP();
            if (secure_partition != nullptr) {
                return secure_partition;
            }
        }
    }

    return nullptr;
}

template <typename Callback>
bool ForEachContainerEntry(const std::shared_ptr<NSP>& nsp, bool only_content,
                           std::optional<u64> base_program_id, Callback&& on_entry,
                           bool skip_updates = false) {
    if (!nsp) {
        return false;
    }

    const auto& ncas = nsp->GetNCAs();
    if (ncas.empty()) {
        return false;
    }

    std::map<u64, u32> versions;
    std::map<u64, std::string> version_strings;

    if (!skip_updates) {
        for (const auto& [title_id, nca_map] : ncas) {
            if (base_program_id.has_value() && GetBaseTitleID(title_id) != *base_program_id) {
                continue;
            }

            for (const auto& [type_pair, nca] : nca_map) {
                if (!nca) {
                    continue;
                }

                const auto& [title_type, content_type] = type_pair;
                if (title_type != TitleType::Update) {
                    continue;
                }

                if (content_type == ContentRecordType::Meta) {
                    const auto subdirs = nca->GetSubdirectories();
                    if (!subdirs.empty()) {
                        for (const auto& inner_file : subdirs[0]->GetFiles()) {
                            if (inner_file->GetExtension() == "cnmt") {
                                const CNMT cnmt(inner_file);
                                versions[cnmt.GetTitleID()] = cnmt.GetTitleVersion();
                                break;
                            }
                        }
                    }
                } else if (content_type == ContentRecordType::Control) {
                    const auto romfs = nca->GetRomFS();
                    if (!romfs) {
                        continue;
                    }

                    const auto extracted = ExtractRomFS(romfs);
                    if (!extracted) {
                        continue;
                    }

                    auto nacp_file = extracted->GetFile("control.nacp");
                    if (!nacp_file) {
                        nacp_file = extracted->GetFile("Control.nacp");
                    }
                    if (!nacp_file) {
                        continue;
                    }

                    const NACP nacp(nacp_file);
                    auto version_string = nacp.GetVersionString();
                    if (!version_string.empty()) {
                        version_strings[title_id] = std::move(version_string);
                    }
                }
            }
        }
    }

    bool added_entries = false;
    for (const auto& [title_id, nca_map] : ncas) {
        if (base_program_id.has_value() && GetBaseTitleID(title_id) != *base_program_id) {
            continue;
        }

        for (const auto& [type_pair, nca] : nca_map) {
            const auto& [title_type, content_type] = type_pair;
            if (only_content && title_type != TitleType::Update && title_type != TitleType::AOC) {
                continue;
            }
            if (skip_updates && title_type == TitleType::Update) {
                continue;
            }

            auto entry_file = nca ? nca->GetBaseFile() : nullptr;
            if (!entry_file) {
                continue;
            }

            u32 version = 0;
            std::string version_string;

            if (title_type == TitleType::Update) {
                if (const auto version_it = versions.find(title_id); version_it != versions.end()) {
                    version = version_it->second;
                }

                if (const auto version_str_it = version_strings.find(title_id);
                    version_str_it != version_strings.end()) {
                    version_string = version_str_it->second;
                }
            }

            on_entry(title_type, content_type, title_id, entry_file, version, version_string);
            added_entries = true;
        }
    }

    return added_entries;
}

static void UpsertExternalVersionEntry(std::vector<ExternalUpdateEntry>& multi_version_entries,
                                       u64 title_id, u32 version,
                                       const std::string& version_string,
                                       ContentRecordType content_type, const VirtualFile& file) {
    auto it = std::find_if(multi_version_entries.begin(), multi_version_entries.end(),
                           [title_id, version](const ExternalUpdateEntry& entry) {
                               return entry.title_id == title_id && entry.version == version;
                           });

    if (it == multi_version_entries.end()) {
        ExternalUpdateEntry update_entry;
        update_entry.title_id = title_id;
        update_entry.version = version;
        update_entry.version_string = version_string;
        update_entry.files[static_cast<std::size_t>(content_type)] = file;
        multi_version_entries.push_back(std::move(update_entry));
        return;
    }

    it->files[static_cast<std::size_t>(content_type)] = file;
    if (it->version_string.empty() && !version_string.empty()) {
        it->version_string = version_string;
    }
}

template <typename EntryMap, typename VersionMap>
static bool AddExternalEntriesFromContainer(const std::shared_ptr<NSP>& nsp, EntryMap& entries,
                                            VersionMap& versions,
                                            std::vector<ExternalUpdateEntry>& multi_version_entries) {
    if (!nsp) {
        return false;
    }
    bool has_base_program = false;
    for (const auto& [tid, nca_map] : nsp->GetNCAs()) {
        if ((tid & 0xFFFULL) == 0 &&
            nca_map.contains({TitleType::Application, ContentRecordType::Program})) {
            has_base_program = true;
            break;
        }
    }
    return ForEachContainerEntry(
        nsp, true, std::nullopt,
        [&entries, &versions, &multi_version_entries, has_base_program](
            TitleType title_type, ContentRecordType content_type, u64 title_id,
            const VirtualFile& file, u32 version, const std::string& version_string) {
            if (has_base_program && title_type == TitleType::Update) {
                return;
            }
            entries[{title_id, content_type, title_type}] = file;

            if (title_type == TitleType::Update) {
                versions[title_id] = version;
                UpsertExternalVersionEntry(multi_version_entries, title_id, version, version_string,
                                           content_type, file);
            }
        },
        has_base_program);
}

ContentRecordType GetCRTypeFromNCAType(NCAContentType type) {
    switch (type) {
    case NCAContentType::Program:
        // TODO(DarkLordZach): Differentiate between Program and Patch
        return ContentRecordType::Program;
    case NCAContentType::Meta:
        return ContentRecordType::Meta;
    case NCAContentType::Control:
        return ContentRecordType::Control;
    case NCAContentType::Data:
    case NCAContentType::PublicData:
        return ContentRecordType::Data;
    case NCAContentType::Manual:
        // TODO(DarkLordZach): Peek at NCA contents to differentiate Manual and Legal.
        return ContentRecordType::HtmlDocument;
    default:
        LOG_WARNING(Loader, "Extended or unknown NCAContentType={:02X}, falling back to Data", static_cast<u32>(type));
        return ContentRecordType::Data;
    }
}

ContentProvider::~ContentProvider() = default;

bool ContentProvider::HasEntry(ContentProviderEntry entry) const {
    return HasEntry(entry.title_id, entry.type);
}

VirtualFile ContentProvider::GetEntryUnparsed(ContentProviderEntry entry) const {
    return GetEntryUnparsed(entry.title_id, entry.type);
}

VirtualFile ContentProvider::GetEntryRaw(ContentProviderEntry entry) const {
    return GetEntryRaw(entry.title_id, entry.type);
}

std::unique_ptr<NCA> ContentProvider::GetEntry(ContentProviderEntry entry) const {
    return GetEntry(entry.title_id, entry.type);
}

std::vector<ContentProviderEntry> ContentProvider::ListEntries() const {
    return ListEntriesFilter(std::nullopt, std::nullopt, std::nullopt);
}

PlaceholderCache::PlaceholderCache(VirtualDir dir_) : dir(std::move(dir_)) {}

bool PlaceholderCache::Create(const NcaID& id, u64 size) const {
    const auto path = GetRelativePathFromNcaID(id, false, true, false);

    if (dir->GetFileRelative(path) != nullptr) {
        return false;
    }

    Core::Crypto::SHA256Hash hash{};
    u32 hash_len = 0;
    EVP_Digest(id.data(), id.size(), hash.data(), &hash_len, EVP_sha256(), nullptr);

    LOG_DEBUG(Loader, "Decoded {} bytes, nca id {}", hash_len, id);

    const auto dirname = fmt::format("000000{:02X}", hash[0]);

    const auto dir2 = GetOrCreateDirectoryRelative(dir, dirname);

    if (dir2 == nullptr)
        return false;

    const auto file = dir2->CreateFile(fmt::format("{}.nca", Common::HexToString(id, false)));

    if (file == nullptr)
        return false;

    return file->Resize(size);
}

bool PlaceholderCache::Delete(const NcaID& id) const {
    const auto path = GetRelativePathFromNcaID(id, false, true, false);

    if (dir->GetFileRelative(path) == nullptr) {
        return false;
    }

    Core::Crypto::SHA256Hash hash{};
    u32 hash_len = 0;
    EVP_Digest(id.data(), id.size(), hash.data(), &hash_len, EVP_sha256(), nullptr);

    LOG_DEBUG(Loader, "Decoded {} bytes, nca id {}", hash_len, id);

    const auto dirname = fmt::format("000000{:02X}", hash[0]);

    const auto dir2 = GetOrCreateDirectoryRelative(dir, dirname);

    const auto res = dir2->DeleteFile(fmt::format("{}.nca", Common::HexToString(id, false)));

    return res;
}

bool PlaceholderCache::Exists(const NcaID& id) const {
    const auto path = GetRelativePathFromNcaID(id, false, true, false);

    return dir->GetFileRelative(path) != nullptr;
}

bool PlaceholderCache::Write(const NcaID& id, u64 offset, const std::vector<u8>& data) const {
    const auto path = GetRelativePathFromNcaID(id, false, true, false);
    const auto file = dir->GetFileRelative(path);

    if (file == nullptr)
        return false;

    return file->WriteBytes(data, offset) == data.size();
}

bool PlaceholderCache::Register(RegisteredCache* cache, const NcaID& placeholder,
                                const NcaID& install) const {
    const auto path = GetRelativePathFromNcaID(placeholder, false, true, false);
    const auto file = dir->GetFileRelative(path);

    if (file == nullptr)
        return false;

    const auto res = cache->RawInstallNCA(NCA{file}, &VfsRawCopy, false, install);

    if (res != InstallResult::Success)
        return false;

    return Delete(placeholder);
}

bool PlaceholderCache::CleanAll() const {
    return dir->GetParentDirectory()->CleanSubdirectoryRecursive(dir->GetName());
}

std::optional<std::array<u8, 0x10>> PlaceholderCache::GetRightsID(const NcaID& id) const {
    const auto path = GetRelativePathFromNcaID(id, false, true, false);
    const auto file = dir->GetFileRelative(path);

    if (file == nullptr)
        return std::nullopt;

    NCA nca{file};

    if (nca.GetStatus() != Loader::ResultStatus::Success &&
        nca.GetStatus() != Loader::ResultStatus::ErrorMissingBKTRBaseRomFS) {
        return std::nullopt;
    }

    const auto rights_id = nca.GetRightsId();
    if (rights_id == NcaID{})
        return std::nullopt;

    return rights_id;
}

u64 PlaceholderCache::Size(const NcaID& id) const {
    const auto path = GetRelativePathFromNcaID(id, false, true, false);
    const auto file = dir->GetFileRelative(path);

    if (file == nullptr)
        return 0;

    return file->GetSize();
}

bool PlaceholderCache::SetSize(const NcaID& id, u64 new_size) const {
    const auto path = GetRelativePathFromNcaID(id, false, true, false);
    const auto file = dir->GetFileRelative(path);

    if (file == nullptr)
        return false;

    return file->Resize(new_size);
}

std::vector<NcaID> PlaceholderCache::List() const {
    std::vector<NcaID> out;
    for (const auto& sdir : dir->GetSubdirectories()) {
        for (const auto& file : sdir->GetFiles()) {
            const auto name = file->GetName();
            if (name.length() == 36 && name.ends_with(".nca")) {
                out.push_back(Common::HexStringToArray<0x10>(name.substr(0, 32)));
            }
        }
    }
    return out;
}

NcaID PlaceholderCache::Generate() {
    auto gen = Common::Random::GetMT19937();
    std::uniform_int_distribution<u64> distribution(1, (std::numeric_limits<u64>::max)());
    NcaID out{};
    const auto v1 = distribution(gen);
    const auto v2 = distribution(gen);
    std::memcpy(out.data(), &v1, sizeof(u64));
    std::memcpy(out.data() + sizeof(u64), &v2, sizeof(u64));
    return out;
}

static VirtualFile ResolveSplitNcaDir(const VirtualDir& nca_dir) {
    if (nca_dir == nullptr) {
        return nullptr;
    }
    const auto files = nca_dir->GetFiles();
    if (files.size() == 1 && files[0]->GetName() == "00") {
        return files[0];
    }
    std::vector<VirtualFile> concat;
    for (std::size_t i = 0; i < 0x100; ++i) {
        auto next = nca_dir->GetFile(fmt::format("{:02X}", i));
        if (next == nullptr) {
            next = nca_dir->GetFile(fmt::format("{:02x}", i));
        }
        if (next == nullptr) {
            break;
        }
        concat.push_back(std::move(next));
    }
    if (concat.empty()) {
        return nullptr;
    }
    auto name = concat.front()->GetName();
    return ConcatenatedVfsFile::MakeConcatenatedFile(std::move(name), std::move(concat));
}

VirtualFile RegisteredCache::OpenFileOrDirectoryConcat(const VirtualDir& open_dir,
                                                       std::string_view path) const {
    if (open_dir == nullptr) {
        return nullptr;
    }
    if (const auto file = open_dir->GetFileRelative(path); file != nullptr) {
        return file;
    }
    return ResolveSplitNcaDir(open_dir->GetDirectoryRelative(path));
}

VirtualFile RegisteredCache::GetFileAtID(NcaID id) const {
    VirtualFile file;
    // Try all five relevant modes of file storage:
    // (bit 2 = uppercase/lower, bit 1 = within a two-digit dir, bit 0 = .cnmt suffix)
    // 000: /000000**/{:032X}.nca
    // 010: /{:032X}.nca
    // 100: /000000**/{:032x}.nca
    // 110: /{:032x}.nca
    // 111: /{:032x}.cnmt.nca
    for (u8 i = 0; i < 8; ++i) {
        if ((i % 2) == 1 && i != 7)
            continue;
        const auto path =
            GetRelativePathFromNcaID(id, (i & 0b100) == 0, (i & 0b010) == 0, (i & 0b001) == 0b001);
        file = OpenFileOrDirectoryConcat(dir, path);
        if (file != nullptr)
            return file;
    }
    return file;
}

static std::optional<NcaID> CheckMapForContentRecord(const ankerl::unordered_dense::map<u64, CNMT>& map, u64 title_id, ContentRecordType type) {
    const auto cmnt_iter = map.find(title_id);
    if (cmnt_iter == map.cend()) {
        return std::nullopt;
    }

    const auto& cnmt = cmnt_iter->second;
    const auto& content_records = cnmt.GetContentRecords();
    const auto iter = std::find_if(content_records.cbegin(), content_records.cend(),
                                   [type](const ContentRecord& rec) { return rec.type == type; });
    if (iter == content_records.cend()) {
        return std::nullopt;
    }

    return std::make_optional(iter->nca_id);
}

std::optional<NcaID> RegisteredCache::GetNcaIDFromMetadata(u64 title_id,
                                                           ContentRecordType type) const {
    if (type == ContentRecordType::Meta && meta_id.find(title_id) != meta_id.end())
        return meta_id.at(title_id);

    const auto res1 = CheckMapForContentRecord(yuzu_meta, title_id, type);
    if (res1)
        return res1;
    return CheckMapForContentRecord(meta, title_id, type);
}

namespace {

constexpr u32 CNMT_CACHE_MAGIC = 0x434E4D54; // 'CNMT'
constexpr u32 CNMT_CACHE_VERSION = 1;

struct CachedCnmtFixed {
    u64 file_size = 0;
    u64 mtime = 0;
    u64 nca_title_id = 0;
    NcaID nca_id{};
    CNMTHeader header{};
    OptionalHeader opt_header{};
    u32 crecs = 0;
    u32 mrecs = 0;
    u16 klen = 0;
    u8 is_meta = 0;
};

struct CachedCnmtEntry {
    CachedCnmtFixed fixed{};
    std::vector<ContentRecord> content_records;
    std::vector<MetaRecord> meta_records;
};

template <typename T>
void AppendBytes(std::vector<u8>& out, const T* ptr, std::size_t count = 1) {
    const auto* p = reinterpret_cast<const u8*>(ptr);
    out.insert(out.end(), p, p + sizeof(T) * count);
}

template <typename T>
bool ReadBytes(const std::vector<u8>& buf, std::size_t& pos, T* ptr, std::size_t count = 1) {
    const std::size_t n = sizeof(T) * count;
    if (pos + n > buf.size()) return false;
    if (n > 0) std::memcpy(ptr, buf.data() + pos, n);
    pos += n;
    return true;
}

ankerl::unordered_dense::map<std::string, CachedCnmtEntry> LoadCnmtDiskCache(const std::filesystem::path& path) {
    ankerl::unordered_dense::map<std::string, CachedCnmtEntry> out;
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) return out;
    const auto sz = ifs.tellg();
    if (sz < 12 || sz > 64 * 1024 * 1024) return out;
    std::vector<u8> buf(static_cast<std::size_t>(sz));
    ifs.seekg(0);
    if (!ifs.read(reinterpret_cast<char*>(buf.data()), sz)) return out;
    std::size_t pos = 0;
    std::array<u32, 3> hdr{};
    if (!ReadBytes(buf, pos, hdr.data(), 3) || hdr[0] != CNMT_CACHE_MAGIC || hdr[1] != CNMT_CACHE_VERSION || hdr[2] > 200000) return out;
    out.reserve(hdr[2]);
    for (u32 i = 0; i < hdr[2]; ++i) {
        CachedCnmtEntry e;
        if (!ReadBytes(buf, pos, &e.fixed) || pos + e.fixed.klen > buf.size() || e.fixed.crecs > 65535 || e.fixed.mrecs > 65535) return {};
        std::string key(reinterpret_cast<const char*>(buf.data() + pos), e.fixed.klen);
        pos += e.fixed.klen;
        if (e.fixed.is_meta) {
            e.content_records.resize(e.fixed.crecs);
            e.meta_records.resize(e.fixed.mrecs);
            if (!ReadBytes(buf, pos, e.content_records.data(), e.fixed.crecs) ||
                !ReadBytes(buf, pos, e.meta_records.data(), e.fixed.mrecs)) return {};
        }
        out.emplace(std::move(key), std::move(e));
    }
    return out;
}

void SaveCnmtDiskCache(const std::filesystem::path& path, const std::vector<std::pair<std::string, CachedCnmtEntry>>& entries) {
    std::vector<u8> buf;
    buf.reserve(entries.size() * (sizeof(CachedCnmtFixed) + 48) + 12);
    const std::array<u32, 3> hdr{CNMT_CACHE_MAGIC, CNMT_CACHE_VERSION, static_cast<u32>(entries.size())};
    AppendBytes(buf, hdr.data(), 3);
    for (const auto& [key, src] : entries) {
        CachedCnmtFixed f = src.fixed;
        f.klen = static_cast<u16>((std::min<std::size_t>)(key.size(), 65535));
        f.crecs = f.is_meta ? static_cast<u32>(src.content_records.size()) : 0;
        f.mrecs = f.is_meta ? static_cast<u32>(src.meta_records.size()) : 0;
        AppendBytes(buf, &f);
        AppendBytes(buf, key.data(), f.klen);
        if (f.is_meta) {
            AppendBytes(buf, src.content_records.data(), f.crecs);
            AppendBytes(buf, src.meta_records.data(), f.mrecs);
        }
    }
    void(Common::FS::CreateParentDirs(path));
    auto tmp = path;
    tmp += ".tmp";
    if (std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
        !ofs.is_open() || !ofs.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()))) return;
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::remove(path, ec);
        ec.clear();
        std::filesystem::rename(tmp, path, ec);
        if (ec) std::filesystem::remove(tmp, ec);
    }
}

} // namespace

void RegisteredCache::AccumulateYuzuMeta() {
    const auto meta_dir = dir->GetSubdirectory("yuzu_meta");
    if (meta_dir == nullptr) return;
    for (const auto& file : meta_dir->GetFiles()) {
        if (file->GetExtension() == "cnmt") {
            CNMT cnmt(file);
            yuzu_meta.insert_or_assign(cnmt.GetTitleID(), std::move(cnmt));
        }
    }
}

void RegisteredCache::Refresh() {
    if (dir == nullptr) return;
    meta.clear();
    meta_id.clear();
    yuzu_meta.clear();

    struct DirectEntry {
        NcaID id{};
        VirtualFile file;
        std::string cache_key;
        u64 file_size = 0;
        u64 mtime = 0;
    };
    auto get_mtime = [](const std::string& p) -> u64 {
        if (p.empty()) return 0;
        std::error_code ec;
        const auto lwt = std::filesystem::last_write_time(Common::FS::ToU8String(p), ec);
        return ec ? 0 : static_cast<u64>(lwt.time_since_epoch().count());
    };
    std::vector<DirectEntry> direct_entries;
    auto push_file = [&](const std::string& prefix, const std::string& name, const VirtualFile& f, const std::string& sp) {
        if (f != nullptr) direct_entries.push_back({Common::HexStringToArray<0x10, true>(name.substr(0, 0x20)), f, prefix + name, f->GetSize(), get_mtime(sp)});
    };
    auto push_dir = [&](const std::string& prefix, const VirtualDir& nca_dir) {
        if (nca_dir == nullptr || !FollowsNcaIdFormat(nca_dir->GetName())) return;
        const auto f = ResolveSplitNcaDir(nca_dir);
        if (f == nullptr) return;
        std::string sp = f->GetFullPath();
        if (sp.empty()) { if (const auto p0 = nca_dir->GetFile("00")) sp = p0->GetFullPath(); }
        push_file(prefix, nca_dir->GetName(), f, sp);
    };

    for (const auto& d2 : dir->GetSubdirectories()) {
        const auto name = d2->GetName();
        if (FollowsNcaIdFormat(name)) { push_dir({}, d2); continue; }
        if (!FollowsTwoDigitDirFormat(name)) continue;
        const std::string prefix = name + "/";
        for (const auto& sub : d2->GetSubdirectories()) push_dir(prefix, sub);
        for (const auto& f : d2->GetFiles()) if (f && FollowsNcaIdFormat(f->GetName())) push_file(prefix, f->GetName(), f, f->GetFullPath());
    }
    for (const auto& f : dir->GetFiles()) if (f && FollowsNcaIdFormat(f->GetName())) push_file({}, f->GetName(), f, f->GetFullPath());

    const std::string dir_path = dir->GetFullPath();
    const bool use_cache = !dir_path.empty() && Common::FS::Exists(dir_path);
    const std::filesystem::path cache_path = use_cache
        ? Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / fmt::format("cnmt_cache_{:016X}.bin", Common::CityHash64(dir_path.data(), dir_path.size()))
        : std::filesystem::path{};
    auto disk_cache = use_cache ? LoadCnmtDiskCache(cache_path) : ankerl::unordered_dense::map<std::string, CachedCnmtEntry>{};

    std::vector<CachedCnmtEntry> results(direct_entries.size());
    std::vector<std::size_t> uncached;
    uncached.reserve(direct_entries.size());
    std::size_t cache_hits = 0;
    for (std::size_t i = 0; i < direct_entries.size(); ++i) {
        const auto& e = direct_entries[i];
        if (use_cache && e.mtime != 0) {
            if (const auto it = disk_cache.find(e.cache_key); it != disk_cache.end() && it->second.fixed.file_size == e.file_size && it->second.fixed.mtime == e.mtime) {
                results[i] = it->second;
                ++cache_hits;
                continue;
            }
        }
        uncached.push_back(i);
    }

    std::mutex parser_mutex;
    auto parse_entry = [&](std::size_t idx) {
        const auto& e = direct_entries[idx];
        CachedCnmtEntry out;
        out.fixed.file_size = e.file_size;
        out.fixed.mtime = e.mtime;
        out.fixed.nca_id = e.id;
        VirtualFile parsed_file;
        { std::scoped_lock lk(parser_mutex); parsed_file = parser(e.file, e.id); }
        if (parsed_file == nullptr) { results[idx] = std::move(out); return; }
        const auto nca = std::make_shared<NCA>(std::move(parsed_file));
        if (nca->GetStatus() != Loader::ResultStatus::Success || nca->GetType() != NCAContentType::Meta || nca->GetSubdirectories().empty()) {
            results[idx] = std::move(out);
            return;
        }
        for (const auto& s0_file : nca->GetSubdirectories()[0]->GetFiles()) {
            if (s0_file->GetExtension() != "cnmt") continue;
            const CNMT cnmt(s0_file);
            out.fixed.is_meta = 1;
            out.fixed.nca_title_id = nca->GetTitleId();
            out.fixed.header = cnmt.GetHeader();
            if (out.fixed.header.type >= TitleType::Application && out.fixed.header.type <= TitleType::AOC) {
                s0_file->ReadObject(&out.fixed.opt_header, sizeof(CNMTHeader));
            }
            out.content_records = cnmt.GetContentRecords();
            out.meta_records = cnmt.GetMetaRecords();
            break;
        }
        results[idx] = std::move(out);
    };

    if (uncached.size() >= 4) {
        const std::size_t n_threads = std::min<std::size_t>({4, uncached.size(), std::max<std::size_t>(2, std::thread::hardware_concurrency())});
        std::atomic<std::size_t> next_pos{0};
        std::vector<std::thread> workers;
        workers.reserve(n_threads);
        for (std::size_t t = 0; t < n_threads; ++t) {
            workers.emplace_back([&]() {
                for (std::size_t pos = next_pos.fetch_add(1, std::memory_order_relaxed); pos < uncached.size(); pos = next_pos.fetch_add(1, std::memory_order_relaxed)) {
                    parse_entry(uncached[pos]);
                }
            });
        }
        for (auto& w : workers) if (w.joinable()) w.join();
    } else {
        for (const std::size_t idx : uncached) parse_entry(idx);
    }

    for (std::size_t i = 0; i < direct_entries.size(); ++i) {
        const auto& r = results[i];
        if (!r.fixed.is_meta) continue;
        meta.insert_or_assign(r.fixed.nca_title_id, CNMT(r.fixed.header, r.fixed.opt_header, r.content_records, r.meta_records));
        meta_id.insert_or_assign(r.fixed.nca_title_id, r.fixed.nca_id);
    }
    if (use_cache && (!uncached.empty() || cache_hits != disk_cache.size())) {
        std::vector<std::pair<std::string, CachedCnmtEntry>> to_save;
        to_save.reserve(direct_entries.size());
        for (std::size_t i = 0; i < direct_entries.size(); ++i) {
            if (direct_entries[i].mtime != 0) to_save.emplace_back(direct_entries[i].cache_key, results[i]);
        }
        SaveCnmtDiskCache(cache_path, to_save);
    }
    AccumulateYuzuMeta();
}

RegisteredCache::RegisteredCache(VirtualDir dir_, ContentProviderParsingFunction parsing_function)
    : dir(std::move(dir_)), parser(std::move(parsing_function)) {
    Refresh();
}

RegisteredCache::~RegisteredCache() = default;

bool RegisteredCache::HasEntry(u64 title_id, ContentRecordType type) const {
    return GetEntryRaw(title_id, type) != nullptr;
}

VirtualFile RegisteredCache::GetEntryUnparsed(u64 title_id, ContentRecordType type) const {
    const auto id = GetNcaIDFromMetadata(title_id, type);
    return id ? GetFileAtID(*id) : nullptr;
}

std::optional<u32> RegisteredCache::GetEntryVersion(u64 title_id) const {
    const auto meta_iter = meta.find(title_id);
    if (meta_iter != meta.cend()) {
        return meta_iter->second.GetTitleVersion();
    }

    const auto yuzu_meta_iter = yuzu_meta.find(title_id);
    if (yuzu_meta_iter != yuzu_meta.cend()) {
        return yuzu_meta_iter->second.GetTitleVersion();
    }

    return std::nullopt;
}

VirtualFile RegisteredCache::GetEntryRaw(u64 title_id, ContentRecordType type) const {
    const auto id = GetNcaIDFromMetadata(title_id, type);
    return id ? parser(GetFileAtID(*id), *id) : nullptr;
}

std::unique_ptr<NCA> RegisteredCache::GetEntry(u64 title_id, ContentRecordType type) const {
    const auto raw = GetEntryRaw(title_id, type);
    if (raw == nullptr)
        return nullptr;
    return std::make_unique<NCA>(raw);
}

template <typename T>
void RegisteredCache::IterateAllMetadata(
    std::vector<T>& out, std::function<T(const CNMT&, const ContentRecord&)> proc,
    std::function<bool(const CNMT&, const ContentRecord&)> filter) const {
    for (const auto& kv : meta) {
        const auto& cnmt = kv.second;
        if (filter(cnmt, EMPTY_META_CONTENT_RECORD))
            out.push_back(proc(cnmt, EMPTY_META_CONTENT_RECORD));
        for (const auto& rec : cnmt.GetContentRecords()) {
            if (GetFileAtID(rec.nca_id) != nullptr && filter(cnmt, rec)) {
                out.push_back(proc(cnmt, rec));
            }
        }
    }
    for (const auto& kv : yuzu_meta) {
        const auto& cnmt = kv.second;
        for (const auto& rec : cnmt.GetContentRecords()) {
            if (GetFileAtID(rec.nca_id) != nullptr && filter(cnmt, rec)) {
                out.push_back(proc(cnmt, rec));
            }
        }
    }
}

std::vector<ContentProviderEntry> RegisteredCache::ListEntriesFilter(
    std::optional<TitleType> title_type, std::optional<ContentRecordType> record_type,
    std::optional<u64> title_id) const {
    std::vector<ContentProviderEntry> out;
    IterateAllMetadata<ContentProviderEntry>(
        out,
        [](const CNMT& c, const ContentRecord& r) {
            return ContentProviderEntry{c.GetTitleID(), r.type};
        },
        [&title_type, &record_type, &title_id](const CNMT& c, const ContentRecord& r) {
            if (title_type && *title_type != c.GetType())
                return false;
            if (record_type && *record_type != r.type)
                return false;
            if (title_id && *title_id != c.GetTitleID())
                return false;
            return true;
        });
    return out;
}

static std::shared_ptr<NCA> GetNCAFromNSPForID(const NSP& nsp, const NcaID& id) {
    const auto hex = Common::HexToString(id, false);
    for (const char* ext : {".nca", ".ncz", ".NCA", ".NCZ"}) {
        if (auto file = nsp.GetFile(hex + ext)) {
            return std::make_shared<NCA>(std::move(file));
        }
    }
    return nullptr;
}

InstallResult RegisteredCache::InstallEntry(const XCI& xci, bool overwrite_if_exists,
                                            const VfsCopyFunction& copy) {
    return InstallEntry(*xci.GetSecurePartitionNSP(), overwrite_if_exists, copy);
}

InstallResult RegisteredCache::InstallEntry(const NSP& nsp, bool overwrite_if_exists,
                                            const VfsCopyFunction& copy) {
    const auto ncas = nsp.GetNCAsCollapsed();
    const auto meta_iter = std::find_if(ncas.begin(), ncas.end(), [](const auto& nca) {
        return nca->GetType() == NCAContentType::Meta;
    });

    if (meta_iter == ncas.end()) {
        LOG_ERROR(Loader, "The file you are attempting to install does not have a metadata NCA and "
                          "is therefore malformed. Check your encryption keys.");
        return InstallResult::ErrorMetaFailed;
    }

    const auto meta_id_raw = (*meta_iter)->GetName().substr(0, 32);
    const auto meta_id_data = Common::HexStringToArray<16>(meta_id_raw);

    if ((*meta_iter)->GetSubdirectories().empty()) {
        LOG_ERROR(Loader,
                  "The file you are attempting to install does not contain a section0 within the "
                  "metadata NCA and is therefore malformed. Verify that the file is valid.");
        return InstallResult::ErrorMetaFailed;
    }

    const auto section0 = (*meta_iter)->GetSubdirectories()[0];

    if (section0->GetFiles().empty()) {
        LOG_ERROR(Loader,
                  "The file you are attempting to install does not contain a CNMT within the "
                  "metadata NCA and is therefore malformed. Verify that the file is valid.");
        return InstallResult::ErrorMetaFailed;
    }

    const auto cnmt_file = section0->GetFiles()[0];
    const CNMT cnmt(cnmt_file);

    const auto title_id = cnmt.GetTitleID();
    const auto version = cnmt.GetTitleVersion();

    if (title_id == GetBaseTitleID(title_id) && version == 0) {
        return InstallResult::ErrorBaseInstall;
    }

    const auto result = RemoveExistingEntry(title_id);

    // Install Metadata File
    const auto meta_result = RawInstallNCA(**meta_iter, copy, overwrite_if_exists, meta_id_data);
    if (meta_result != InstallResult::Success) {
        return meta_result;
    }

    // Install all the other NCAs
    for (const auto& record : cnmt.GetContentRecords()) {
        // Ignore DeltaFragments, they are not useful to us
        if (record.type == ContentRecordType::DeltaFragment) {
            continue;
        }
        const auto nca = GetNCAFromNSPForID(nsp, record.nca_id);
        if (nca == nullptr) {
            return InstallResult::ErrorCopyFailed;
        }
        if (nca->GetStatus() == Loader::ResultStatus::ErrorMissingBKTRBaseRomFS &&
            nca->GetTitleId() != title_id) {
            // Create fake cnmt for patch to multiprogram application
            const auto sub_nca_result =
                InstallEntry(*nca, cnmt.GetHeader(), record, overwrite_if_exists, copy);
            if (sub_nca_result != InstallResult::Success) {
                return sub_nca_result;
            }
            continue;
        }
        const auto nca_result = RawInstallNCA(*nca, copy, overwrite_if_exists, record.nca_id);
        if (nca_result != InstallResult::Success) {
            return nca_result;
        }
    }

    Refresh();
    if (result) {
        return InstallResult::OverwriteExisting;
    }
    return InstallResult::Success;
}

InstallResult RegisteredCache::InstallEntry(const NCA& nca, TitleType type,
                                            bool overwrite_if_exists, const VfsCopyFunction& copy) {
    const CNMTHeader header{nca.GetTitleId(), 0, type, {}, 0x10, 1, 0, 0, {}, 0, 0, {}};
    const OptionalHeader opt_header{0, 0};
    ContentRecord c_rec{{}, {}, {}, GetCRTypeFromNCAType(nca.GetType()), {}};
    const auto& data = nca.GetBaseFile()->ReadBytes(0x100000);

    u32 hash_len = 0;
    EVP_Digest(data.data(), data.size(), c_rec.hash.data(), &hash_len, EVP_sha256(), nullptr);

    LOG_DEBUG(Loader, "Decoded {} bytes, nca {}", hash_len, nca.GetName());

    std::memcpy(&c_rec.nca_id, &c_rec.hash, 16);
    const CNMT new_cnmt(header, opt_header, {c_rec}, {});
    if (!RawInstallYuzuMeta(new_cnmt)) {
        return InstallResult::ErrorMetaFailed;
    }
    return RawInstallNCA(nca, copy, overwrite_if_exists, c_rec.nca_id);
}

InstallResult RegisteredCache::InstallEntry(const NCA& nca, const CNMTHeader& base_header,
                                            const ContentRecord& base_record,
                                            bool overwrite_if_exists, const VfsCopyFunction& copy) {
    const CNMTHeader header{nca.GetTitleId(), base_header.title_version, base_header.type, {},
                            0x10, 1, 0, 0, {}, 0, 0, {}};
    const OptionalHeader opt_header{0, 0};
    const CNMT new_cnmt(header, opt_header, {base_record}, {});
    if (!RawInstallYuzuMeta(new_cnmt)) {
        return InstallResult::ErrorMetaFailed;
    }
    return RawInstallNCA(nca, copy, overwrite_if_exists, base_record.nca_id);
}

bool RegisteredCache::RemoveExistingEntry(u64 title_id) const {
    bool removed_data = false;

    const auto delete_nca = [this](const NcaID& id) {
        const auto path = GetRelativePathFromNcaID(id, false, true, false);
        if (dir->GetFileRelative(path) != nullptr) return dir->DeleteFile(path);
        if (dir->GetDirectoryRelative(path) != nullptr) return dir->DeleteSubdirectoryRecursive(path);
        return false;
    };

    if (HasEntry(title_id, ContentRecordType::Meta)) {
        LOG_INFO(Loader,
                 "Previously installed entry (v{}) for title_id={:016X} detected! "
                 "Attempting to remove...",
                 GetEntryVersion(title_id).value_or(0), title_id);

        std::array<NcaID, 6> ids{};
        constexpr std::array<ContentRecordType, 6> types{
            ContentRecordType::Meta,         ContentRecordType::Program,
            ContentRecordType::Data,         ContentRecordType::Control,
            ContentRecordType::HtmlDocument, ContentRecordType::LegalInformation};
        for (std::size_t i = 0; i < types.size(); ++i) {
            ids[i] = GetNcaIDFromMetadata(title_id, types[i]).value_or(NcaID{});
        }
        for (const auto& id : ids) {
            removed_data |= delete_nca(id);
        }
    }

    // If patch entries for any program exist in yuzu meta, remove them
    for (u8 i = 0; i < 0x10; i++) {
        const auto meta_dir = dir->CreateDirectoryRelative("yuzu_meta");
        const auto filename = GetCNMTName(TitleType::Update, title_id + i);
        if (meta_dir->GetFile(filename)) {
            removed_data |= meta_dir->DeleteFile(filename);
        }
    }

    return removed_data;
}

bool RegisteredCache::Delete(const NcaID& id) const {
    const auto path = GetRelativePathFromNcaID(id, false, true, false);

    const bool is_file = dir->GetFileRelative(path) != nullptr;
    const bool is_dir = dir->GetDirectoryRelative(path) != nullptr;

    if (is_file) {
        return dir->DeleteFile(path);
    }
    if (is_dir) {
        return dir->DeleteSubdirectoryRecursive(path);
    }

    return true;
}

InstallResult RegisteredCache::RawInstallNCA(const NCA& nca, const VfsCopyFunction& copy,
                                             bool overwrite_if_exists,
                                             std::optional<NcaID> override_id) {
    const auto in = nca.GetBaseFile();
    Core::Crypto::SHA256Hash hash{};

    // Calculate NcaID
    // NOTE: Because computing the SHA256 of an entire NCA is quite expensive (especially if the
    // game is massive), we're going to cheat and only hash the first MB of the NCA.
    // Also, for XCIs the NcaID matters, so if the override id isn't none, use that.
    NcaID id{};
    if (override_id) {
        id = *override_id;
    } else {
        const auto& data = in->ReadBytes(0x100000);

        u32 hash_len = 0;
        EVP_Digest(data.data(), data.size(), hash.data(), &hash_len, EVP_sha256(), nullptr);

        LOG_DEBUG(Loader, "Decoded {} bytes, nca {}", hash_len, nca.GetName());

        memcpy(id.data(), hash.data(), 16);
    }

    std::string path = GetRelativePathFromNcaID(id, false, true, false);

    if (GetFileAtID(id) != nullptr && !overwrite_if_exists) {
        LOG_WARNING(Loader, "Attempting to overwrite existing NCA. Skipping...");
        return InstallResult::ErrorAlreadyExists;
    }

    if (GetFileAtID(id) != nullptr) {
        LOG_WARNING(Loader, "Overwriting existing NCA...");
        VirtualDir c_dir;
        { c_dir = dir->GetFileRelative(path)->GetContainingDirectory(); }
        c_dir->DeleteFile(Common::FS::GetFilename(path));
    }

    auto out = dir->CreateFileRelative(path);
    if (out == nullptr) {
        return InstallResult::ErrorCopyFailed;
    }
    return copy(in, out, VFS_RC_LARGE_COPY_BLOCK) ? InstallResult::Success
                                                  : InstallResult::ErrorCopyFailed;
}

bool RegisteredCache::RawInstallYuzuMeta(const CNMT& cnmt) {
    // Reasoning behind this method can be found in the comment for InstallEntry, NCA overload.
    const auto meta_dir = dir->CreateDirectoryRelative("yuzu_meta");
    const auto filename = GetCNMTName(cnmt.GetType(), cnmt.GetTitleID());
    if (meta_dir->GetFile(filename) == nullptr) {
        auto out = meta_dir->CreateFile(filename);
        const auto buffer = cnmt.Serialize();
        out->Resize(buffer.size());
        out->WriteBytes(buffer);
    } else {
        auto out = meta_dir->GetFile(filename);
        CNMT old_cnmt(out);
        // Returns true on change
        if (old_cnmt.UnionRecords(cnmt)) {
            out->Resize(0);
            const auto buffer = old_cnmt.Serialize();
            out->Resize(buffer.size());
            out->WriteBytes(buffer);
        }
    }
    Refresh();
    return std::find_if(yuzu_meta.begin(), yuzu_meta.end(), [&cnmt](const std::pair<u64, CNMT>& kv) {
        return kv.second.GetType() == cnmt.GetType() && kv.second.GetTitleID() == cnmt.GetTitleID();
    }) != yuzu_meta.end();
}

ContentProviderUnion::~ContentProviderUnion() = default;

void ContentProviderUnion::SetSlot(ContentProviderUnionSlot slot, ContentProvider* provider) {
    providers[size_t(slot)] = provider;
}

void ContentProviderUnion::Refresh() {
    for (auto e : providers) if (e != nullptr) e->Refresh();
}

bool ContentProviderUnion::HasEntry(u64 title_id, ContentRecordType type) const {
    for (auto const e : providers) if (e && e->HasEntry(title_id, type)) return true;
    return false;
}

std::optional<u32> ContentProviderUnion::GetEntryVersion(u64 title_id) const {
    for (auto const e : providers) {
        if (e != nullptr) if (auto const res = e->GetEntryVersion(title_id)) return res;
    }
    return std::nullopt;
}

VirtualFile ContentProviderUnion::GetEntryUnparsed(u64 title_id, ContentRecordType type) const {
    for (auto const e : providers) {
        if (e != nullptr) if (auto const res = e->GetEntryUnparsed(title_id, type)) return res;
    }
    return nullptr;
}

VirtualFile ContentProviderUnion::GetEntryRaw(u64 title_id, ContentRecordType type) const {
    for (auto const e : providers) {
        if (e != nullptr) if (auto const res = e->GetEntryRaw(title_id, type)) return res;
    }
    return nullptr;
}

std::unique_ptr<NCA> ContentProviderUnion::GetEntry(u64 title_id, ContentRecordType type) const {
    for (auto const e : providers) {
        if (e != nullptr) if (auto res = e->GetEntry(title_id, type)) return res;
    }
    return nullptr;
}

std::vector<ContentProviderEntry> ContentProviderUnion::ListEntriesFilter(std::optional<TitleType> title_type, std::optional<ContentRecordType> record_type, std::optional<u64> title_id) const {
    std::vector<ContentProviderEntry> out;
    for (auto const& e : providers) {
        if (e != nullptr) {
            auto const vec = e->ListEntriesFilter(title_type, record_type, title_id);
            std::copy(vec.begin(), vec.end(), std::back_inserter(out));
        }
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::vector<std::pair<ContentProviderUnionSlot, ContentProviderEntry>> ContentProviderUnion::ListEntriesFilterOrigin(std::optional<ContentProviderUnionSlot> origin, std::optional<TitleType> title_type, std::optional<ContentRecordType> record_type, std::optional<u64> title_id) const {
    std::vector<std::pair<ContentProviderUnionSlot, ContentProviderEntry>> out;

    for (size_t i = 0; i < providers.size(); ++i) {
        auto const& e = providers[i];
        if (e == nullptr)
            continue;
        if (origin.has_value() && *origin != ContentProviderUnionSlot(i))
            continue;
        auto const vec = e->ListEntriesFilter(title_type, record_type, title_id);
        std::transform(vec.begin(), vec.end(), std::back_inserter(out), [i](const ContentProviderEntry& entry) {
            return std::make_pair(ContentProviderUnionSlot(i), entry);
        });
    }

    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::optional<ContentProviderUnionSlot> ContentProviderUnion::GetSlotForEntry(u64 title_id, ContentRecordType type) const {
    for (size_t i = 0; i < providers.size(); ++i) {
        auto const& e = providers[i];
        if (e != nullptr && e->HasEntry(title_id, type))
            return {ContentProviderUnionSlot(i)};
    }
    return std::nullopt;
}

const ExternalContentProvider* ContentProviderUnion::GetExternalProvider() const {
    return static_cast<const ExternalContentProvider*>(providers[size_t(ContentProviderUnionSlot::External)]);
}

ManualContentProvider::~ManualContentProvider() = default;

void ManualContentProvider::AddEntry(TitleType title_type, ContentRecordType content_type, u64 title_id, VirtualFile file) {
    if (!file) {
        return;
    }
    std::scoped_lock lock(entries_mutex);
    auto existing = entries.find({title_type, content_type, title_id});
    if (existing != entries.end() && existing->second != nullptr) {
        if (file->GetSize() == 0 && existing->second->GetSize() > 0) {
            return;
        }
    }
    entries.insert_or_assign({title_type, content_type, title_id}, file);
}

void ManualContentProvider::AddEntryWithVersion(TitleType title_type, ContentRecordType content_type,
                                                u64 title_id, u32 version,
                                                const std::string& version_string, VirtualFile file) {
    if (!file) {
        return;
    }
    std::scoped_lock lock(entries_mutex);
    if (title_type == TitleType::Update) {
        auto it = std::find_if(multi_version_entries.begin(), multi_version_entries.end(), [title_id, version](const ExternalUpdateEntry& entry) {
            return entry.title_id == title_id && entry.version == version;
        });

        if (it != multi_version_entries.end()) {
            // Update existing entry
            if (file->GetSize() > 0 || !it->files[size_t(content_type)]) {
                it->files[size_t(content_type)] = file;
            }
            if (!version_string.empty()) {
                it->version_string = version_string;
            }
        } else {
            // Add new entry
            ExternalUpdateEntry new_entry;
            new_entry.title_id = title_id;
            new_entry.version = version;
            new_entry.version_string = version_string;
            new_entry.files[size_t(content_type)] = file;
            multi_version_entries.push_back(new_entry);
        }

        auto existing = entries.find({title_type, content_type, title_id});
        if (existing == entries.end()) {
            entries.insert_or_assign({title_type, content_type, title_id}, file);
        } else {
            // Check if this version is higher
            for (const auto& entry : multi_version_entries) {
                if (entry.title_id == title_id && entry.version > version) {
                    return; // Don't replace with lower version
                }
            }
            if (file->GetSize() > 0 || existing->second == nullptr || existing->second->GetSize() == 0) {
                entries.insert_or_assign({title_type, content_type, title_id}, file);
            }
        }
    } else {
        auto existing = entries.find({title_type, content_type, title_id});
        if (existing != entries.end() && existing->second != nullptr) {
            if (file->GetSize() == 0 && existing->second->GetSize() > 0) {
                return;
            }
        }
        entries.insert_or_assign({title_type, content_type, title_id}, file);
    }
}

bool ManualContentProvider::AddEntriesFromNSP(const std::shared_ptr<NSP>& nsp, bool only_content,
                                              std::optional<u64> base_program_id) {
    if (!nsp) {
        return false;
    }

    return ForEachContainerEntry(
        nsp, only_content, base_program_id,
        [this](TitleType title_type, ContentRecordType content_type, u64 title_id,
               const VirtualFile& entry_file, u32 version, const std::string& version_string) {
            if (title_type == TitleType::Update) {
                AddEntryWithVersion(title_type, content_type, title_id, version, version_string,
                                    entry_file);
            } else {
                AddEntry(title_type, content_type, title_id, entry_file);
            }
        });
}

bool ManualContentProvider::AddEntriesFromContainer(VirtualFile file, bool only_content,
                                                    std::optional<u64> base_program_id) {
    return AddEntriesFromNSP(OpenContainerAsNsp(file, Loader::FileType::Unknown), only_content,
                             base_program_id);
}

void ManualContentProvider::ClearAllEntries() {
    std::scoped_lock lock(entries_mutex);
    entries.clear();
    multi_version_entries.clear();
}

void ManualContentProvider::Refresh() {}

bool ManualContentProvider::HasEntry(u64 title_id, ContentRecordType type) const {
    return GetEntryRaw(title_id, type) != nullptr;
}

std::optional<u32> ManualContentProvider::GetEntryVersion(u64 title_id) const {
    std::scoped_lock lock(entries_mutex);
    std::optional<u32> max_version;
    for (const auto& entry : multi_version_entries) {
        if (entry.title_id == title_id) {
            if (!max_version || entry.version > *max_version) {
                max_version = entry.version;
            }
        }
    }
    return max_version;
}

VirtualFile ManualContentProvider::GetEntryUnparsed(u64 title_id, ContentRecordType type) const {
    return GetEntryRaw(title_id, type);
}

VirtualFile ManualContentProvider::GetEntryRaw(u64 title_id, ContentRecordType type) const {
    std::scoped_lock lock(entries_mutex);
    const bool is_update_tid = (title_id & 0x800) != 0;
    const auto target_type = is_update_tid ? TitleType::Update : TitleType::Application;

    // Prefer exact TitleType match
    auto it = entries.find({target_type, type, title_id});
    if (it != entries.end() && it->second != nullptr) {
        return it->second;
    }

    const auto iter =
        std::find_if(entries.begin(), entries.end(), [title_id, type](const auto& entry) {
            const auto content_type = std::get<1>(entry.first);
            const auto e_title_id = std::get<2>(entry.first);
            return content_type == type && e_title_id == title_id;
        });
    if (iter == entries.end())
        return nullptr;
    return iter->second;
}

std::unique_ptr<NCA> ManualContentProvider::GetEntry(u64 title_id, ContentRecordType type) const {
    const auto res = GetEntryRaw(title_id, type);
    if (res == nullptr)
        return nullptr;
    return std::make_unique<NCA>(res);
}

std::vector<ContentProviderEntry> ManualContentProvider::ListEntriesFilter(
    std::optional<TitleType> title_type, std::optional<ContentRecordType> record_type,
    std::optional<u64> title_id) const {
    std::scoped_lock lock(entries_mutex);
    std::vector<ContentProviderEntry> out;

    for (const auto& entry : entries) {
        const auto [e_title_type, e_content_type, e_title_id] = entry.first;
        if ((title_type == std::nullopt || e_title_type == *title_type) &&
            (record_type == std::nullopt || e_content_type == *record_type) &&
            (title_id == std::nullopt || e_title_id == *title_id)) {
            out.emplace_back(ContentProviderEntry{e_title_id, e_content_type});
        }
    }

    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::vector<ExternalUpdateEntry> ManualContentProvider::ListUpdateVersions(u64 title_id) const {
    std::scoped_lock lock(entries_mutex);
    std::vector<ExternalUpdateEntry> out;

    for (const auto& entry : multi_version_entries) {
        if (entry.title_id == title_id) {
            out.push_back(entry);
        }
    }

    std::sort(out.begin(), out.end(), [](const ExternalUpdateEntry& a, const ExternalUpdateEntry& b) {
        return a.version > b.version;
    });

    return out;
}

VirtualFile ManualContentProvider::GetEntryForVersion(u64 title_id, ContentRecordType type, u32 version) const {
    std::scoped_lock lock(entries_mutex);
    for (const auto& entry : multi_version_entries) {
        if (entry.title_id == title_id && entry.version == version) {
            if (auto const p = entry.files[size_t(type)])
                return p;
        }
    }
    return nullptr;
}

ExternalContentProvider::ExternalContentProvider(std::vector<VirtualDir> load_directories)
    : load_dirs(std::move(load_directories)) {
    ExternalContentProvider::Refresh();
}

ExternalContentProvider::~ExternalContentProvider() = default;

void ExternalContentProvider::AddDirectory(VirtualDir directory) {
    if (directory != nullptr) {
        load_dirs.push_back(std::move(directory));
        ScanDirectory(load_dirs.back());
    }
}

void ExternalContentProvider::ClearDirectories() {
    load_dirs.clear();
    entries.clear();
    versions.clear();
    multi_version_entries.clear();
}

void ExternalContentProvider::Refresh() {
    entries.clear();
    versions.clear();
    multi_version_entries.clear();
    for (const auto& dir : load_dirs) {
        if (dir != nullptr) {
            ScanDirectory(dir);
        }
    }
}

void ExternalContentProvider::ScanDirectory(const VirtualDir& dir) {
    if (dir == nullptr) {
        return;
    }

    for (const auto& file : dir->GetFiles()) {
        const auto filename = file->GetName();
        const auto dot_pos = filename.find_last_of('.');

        if (dot_pos == std::string::npos) {
            continue;
        }

        const auto extension = Common::ToLower(filename.substr(dot_pos + 1));

        if (extension == "nsp" || extension == "nsz") {
            ProcessNSP(file);
        } else if (extension == "xci" || extension == "xcz") {
            ProcessXCI(file);
        }
    }

    for (const auto& subdir : dir->GetSubdirectories()) {
        ScanDirectory(subdir);
    }
}

void ExternalContentProvider::ProcessNSP(const VirtualFile& file) {
    const auto nsp = OpenContainerAsNsp(file, Loader::FileType::NSP);
    if (!nsp) {
        return;
    }

    LOG_DEBUG(Service_FS, "Processing NSP file: {}", file->GetName());
    AddExternalEntriesFromContainer(nsp, entries, versions, multi_version_entries);
}

void ExternalContentProvider::ProcessXCI(const VirtualFile& file) {
    const auto nsp = OpenContainerAsNsp(file, Loader::FileType::XCI);
    if (!nsp) {
        return;
    }

    AddExternalEntriesFromContainer(nsp, entries, versions, multi_version_entries);
}

bool ExternalContentProvider::HasEntry(u64 title_id, ContentRecordType type) const {
    return GetEntryRaw(title_id, type) != nullptr;
}

std::optional<u32> ExternalContentProvider::GetEntryVersion(u64 title_id) const {
    const auto it = versions.find(title_id);
    if (it != versions.end()) {
        return it->second;
    }
    return std::nullopt;
}

VirtualFile ExternalContentProvider::GetEntryUnparsed(u64 title_id, ContentRecordType type) const {
    return GetEntryRaw(title_id, type);
}

VirtualFile ExternalContentProvider::GetEntryRaw(u64 title_id, ContentRecordType type) const {
    for (const auto ttype : {TitleType::AOC, TitleType::Update, TitleType::Application}) {
        if (const auto it = entries.find({title_id, type, ttype}); it != entries.end()) {
            return it->second;
        }
    }
    for (const auto& [key, vfile] : entries) {
        if (std::get<0>(key) == title_id && std::get<1>(key) == type) {
            return vfile;
        }
    }
    return nullptr;
}

std::unique_ptr<NCA> ExternalContentProvider::GetEntry(u64 title_id,
                                                        ContentRecordType type) const {
    const auto file = GetEntryRaw(title_id, type);
    if (file == nullptr) {
        return nullptr;
    }
    return std::make_unique<NCA>(file);
}

std::vector<ContentProviderEntry> ExternalContentProvider::ListEntriesFilter(
    std::optional<TitleType> title_type, std::optional<ContentRecordType> record_type,
    std::optional<u64> title_id) const {
    std::vector<ContentProviderEntry> out;

    for (const auto& [key, file] : entries) {
        const auto& [e_title_id, e_content_type, e_title_type] = key;

        if ((title_type == std::nullopt || e_title_type == *title_type) &&
            (record_type == std::nullopt || e_content_type == *record_type) &&
            (title_id == std::nullopt || e_title_id == *title_id)) {
            out.emplace_back(ContentProviderEntry{e_title_id, e_content_type});
        }
    }

    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::vector<ExternalUpdateEntry> ExternalContentProvider::ListUpdateVersions(u64 title_id) const {
    std::vector<ExternalUpdateEntry> out;

    for (const auto& entry : multi_version_entries) {
        if (entry.title_id == title_id) {
            out.push_back(entry);
        }
    }

    std::sort(out.begin(), out.end(), [](const ExternalUpdateEntry& a, const ExternalUpdateEntry& b) {
        return a.version > b.version;
    });

    return out;
}

VirtualFile ExternalContentProvider::GetEntryForVersion(u64 title_id, ContentRecordType type, u32 version) const {
    for (const auto& entry : multi_version_entries)
        if (entry.title_id == title_id && entry.version == version)
            if (auto const p = entry.files[size_t(type)])
                return p;
    return nullptr;
}

} // namespace FileSys
