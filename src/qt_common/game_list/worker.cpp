// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <thread>
#include <vector>

#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QSettings>

#include "common/cityhash.h"
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/scope_exit.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/file_sys/card_image.h"
#include "core/file_sys/common_funcs.h"
#include "core/file_sys/content_archive.h"
#include "core/file_sys/control_metadata.h"
#include "core/file_sys/fs_filesystem.h"
#include "core/file_sys/nca_metadata.h"
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/registered_cache.h"
#include "core/file_sys/submission_package.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/loader/loader.h"

#include "qt_common/config/uisettings.h"
#include "qt_common/qt_common.h"

#include "qt_common/game_list/game_list_p.h"
#include "qt_common/game_list/game_dir_diagnostics.h"
#include "qt_common/game_list/model.h"
#include "qt_common/game_list/worker.h"
#include "qt_common/titledb.h"

#include <regex>
#ifdef _WIN32
#include <windows.h>
#endif

namespace {
QString GetGameListCachedObject(const std::string& filename, const std::string& ext,
                                const std::function<QString()>& generator) {
    if (!UISettings::values.cache_game_list || filename == "0000000000000000") {
        return generator();
    }

    const auto path =
        Common::FS::PathToUTF8String(Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) /
                                     "game_list" / fmt::format("{}.{}", filename, ext));
    void(Common::FS::CreateParentDirs(path));
    if (!Common::FS::Exists(path)) {
        const auto str = generator();
        QFile file{QString::fromStdString(path)};
        if (file.open(QFile::WriteOnly)) {
            file.write(str.toUtf8());
        }

        return str;
    }

    QFile file{QString::fromStdString(path)};
    if (file.open(QFile::ReadOnly)) {
        return QString::fromUtf8(file.readAll());
    }

    return generator();
}

static std::mutex s_icon_cache_mutex;
static bool AtomicWriteBytes(const std::filesystem::path& dst_path, const char* data, size_t size) {
    if (data == nullptr) {
        return false;
    }
    void(Common::FS::CreateParentDirs(dst_path));
    auto tmp_path = dst_path;
    tmp_path += ".tmp";
    {
        QFile tmp_file(QString::fromStdString(Common::FS::PathToUTF8String(tmp_path)));
        if (!tmp_file.open(QFile::WriteOnly | QFile::Truncate)) {
            return false;
        }
        const qint64 written = tmp_file.write(data, static_cast<qint64>(size));
        if (written != static_cast<qint64>(size) || !tmp_file.flush()) {
            tmp_file.close();
            std::error_code rm_ec;
            std::filesystem::remove(tmp_path, rm_ec);
            return false;
        }
        tmp_file.close();
    }
    std::error_code ec;
    std::filesystem::rename(tmp_path, dst_path, ec);
    if (ec) {
        std::filesystem::remove(dst_path, ec);
        ec.clear();
        std::filesystem::rename(tmp_path, dst_path, ec);
        if (ec) {
            std::error_code rm_ec;
            std::filesystem::remove(tmp_path, rm_ec);
            return false;
        }
    }
    return true;
}

static void SaveCachedCoverAtomic(const std::filesystem::path& cache_dir_base,
                                  const std::string& hex_id, const std::vector<u8>& icon) {
    if (icon.empty() || hex_id.empty() || hex_id == "0000000000000000") {
        return;
    }
    std::scoped_lock lk(s_icon_cache_mutex);
    const auto jpeg_path = cache_dir_base / fmt::format("{}.jpeg", hex_id);
    bool jpeg_changed = true;
    {
        QFile existing(QString::fromStdString(Common::FS::PathToUTF8String(jpeg_path)));
        if (existing.exists() && static_cast<size_t>(existing.size()) == icon.size() &&
            existing.open(QFile::ReadOnly)) {
            const QByteArray cur = existing.readAll();
            if (static_cast<size_t>(cur.size()) == icon.size() &&
                std::memcmp(cur.constData(), icon.data(), icon.size()) == 0) {
                jpeg_changed = false;
            }
        }
    }
    if (jpeg_changed) {
        AtomicWriteBytes(jpeg_path, reinterpret_cast<const char*>(icon.data()), icon.size());
    }

    const auto thumb_path = cache_dir_base / "icons" / fmt::format("{}.png", hex_id);
    std::error_code sz_ec;
    const bool thumb_missing =
        !Common::FS::Exists(thumb_path) || std::filesystem::file_size(thumb_path, sz_ec) == 0 || sz_ec;
    if (jpeg_changed || thumb_missing) {
        QImage img;
        if (img.loadFromData(icon.data(), static_cast<u32>(icon.size()))) {
            img = img.scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            QByteArray png_bytes;
            QBuffer buf(&png_bytes);
            if (buf.open(QIODevice::WriteOnly) && img.save(&buf, "PNG", 90) &&
                !png_bytes.isEmpty()) {
                AtomicWriteBytes(thumb_path, png_bytes.constData(),
                                 static_cast<size_t>(png_bytes.size()));
            }
        }
    }
}

std::pair<std::vector<u8>, std::string> GetGameListCachedObject(
    const std::string& filename, const std::string& ext,
    const std::function<std::pair<std::vector<u8>, std::string>()>& generator) {
    if (!UISettings::values.cache_game_list || filename == "0000000000000000") {
        return generator();
    }

    const auto game_list_dir =
        Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "game_list";
    const auto jpeg_name = fmt::format("{}.jpeg", filename);
    const auto app_name = fmt::format("{}.appname.txt", filename);
    const auto path1 = Common::FS::PathToUTF8String(game_list_dir / jpeg_name);
    const auto path2 = Common::FS::PathToUTF8String(game_list_dir / app_name);

    void(Common::FS::CreateParentDirs(path1));

    bool cache_exists = false;
    {
        std::scoped_lock lk(s_icon_cache_mutex);
        cache_exists = Common::FS::Exists(path1) && Common::FS::Exists(path2);
    }

    if (!cache_exists) {
        const auto [icon, nacp] = generator();

        SaveCachedCoverAtomic(game_list_dir, filename, icon);

        {
            std::scoped_lock lk(s_icon_cache_mutex);
            AtomicWriteBytes(game_list_dir / app_name, nacp.data(), nacp.size());
        }

        return std::make_pair(icon, nacp);
    }

    std::scoped_lock lk(s_icon_cache_mutex);
    QFile file1(QString::fromStdString(path1));
    QFile file2(QString::fromStdString(path2));

    std::vector<u8> vec;
    if (file1.exists() && file1.open(QFile::ReadOnly)) {
        vec.resize(file1.size());
        if (file1.read(reinterpret_cast<char*>(vec.data()), vec.size()) !=
            static_cast<s64>(vec.size())) {
            vec.clear();
        }
    }

    std::string data_str;
    if (file2.exists() && file2.open(QFile::ReadOnly)) {
        data_str = file2.readAll().toStdString();
    }

    return std::make_pair(std::move(vec), std::move(data_str));
}

void GetMetadataFromControlNCA(const FileSys::PatchManager& patch_manager, const FileSys::NCA& nca,
                               std::vector<u8>& icon, std::string& name) {
    std::tie(icon, name) = GetGameListCachedObject(
        fmt::format("{:016X}", patch_manager.GetTitleID()), {}, [&patch_manager, &nca] {
            const auto [nacp, icon_f] = patch_manager.ParseControlNCA(nca);
            std::vector<u8> icon_bytes;
            if (icon_f != nullptr) {
                icon_bytes = icon_f->ReadAllBytes();
            }
            std::string app_name;
            if (nacp != nullptr) {
                app_name = nacp->GetApplicationName();
            }
            return std::make_pair(std::move(icon_bytes), std::move(app_name));
        });
}

// FormatGameName is defined inline in game_list_p.h

QString FormatPatchNameVersions(const FileSys::PatchManager& patch_manager,
                                Loader::AppLoader& loader, bool updatable = true) {
    QString out;
    FileSys::VirtualFile update_raw;
    loader.ReadUpdateRaw(update_raw);
    for (const auto& patch : patch_manager.GetPatches(update_raw)) {
        const bool is_update = patch.name == "Update";
        if (!updatable && is_update) {
            continue;
        }

        const QString type =
            QString::fromStdString(patch.enabled ? patch.name : "[D] " + patch.name);

        if (patch.version.empty()) {
            out.append(QStringLiteral("%1\n").arg(type));
        } else {
            auto ver = patch.version;

            // Display container name for packed updates
            if (is_update && ver == "PACKED") {
                ver = Loader::GetFileTypeString(loader.GetFileType());
            }

            out.append(QStringLiteral("%1 (%2)\n").arg(type, QString::fromStdString(ver)));
        }
    }

    out.chop(1);
    return out;
}

bool IsBaseVersion(const QString& ver) {
    QString v = ver.trimmed();
    while (v.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
        v.remove(0, 1);
    }
    v = v.trimmed();
    return v.isEmpty() || v == QStringLiteral("0") || v == QStringLiteral("1.0") ||
           v == QStringLiteral("1.0.0") || v == QStringLiteral("1.0.0.0");
}

QString FormatAddonsColumnText(const QString& patch_versions, const QString& base_version = QStringLiteral("1.0.0"), const std::string& path = {}) {
    QString version_num = base_version.trimmed();
    while (version_num.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
        version_num.remove(0, 1);
    }
    version_num = version_num.trimmed();
    if (version_num.isEmpty() || version_num == QStringLiteral("0")) {
        version_num = QStringLiteral("1.0.0");
    }

    int dlc_count = 0;
    const QStringList lines = patch_versions.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString& line : lines) {
        if (line.contains(QStringLiteral("DLC"), Qt::CaseInsensitive) ||
            line.contains(QStringLiteral("Дополнение"), Qt::CaseInsensitive)) {
            QString clean = line.trimmed();
            clean.replace(QStringLiteral("DLC "), QStringLiteral(""), Qt::CaseInsensitive);
            clean.replace(QStringLiteral("DLC"), QStringLiteral(""), Qt::CaseInsensitive);
            clean.replace(QStringLiteral("Дополнение "), QStringLiteral(""), Qt::CaseInsensitive);
            clean.replace(QStringLiteral("Дополнение"), QStringLiteral(""), Qt::CaseInsensitive);
            clean.remove(QLatin1Char('['));
            clean.remove(QLatin1Char(']'));
            clean.remove(QLatin1Char('D'));
            clean.remove(QLatin1Char('d'));
            clean.remove(QLatin1Char('('));
            clean.remove(QLatin1Char(')'));
            clean = clean.trimmed();
            if (!clean.isEmpty()) {
                const auto parts = clean.split(QLatin1Char(','), Qt::SkipEmptyParts);
                dlc_count += parts.isEmpty() ? 1 : parts.size();
            } else {
                dlc_count += 1;
            }
        }
    }

    // Check stitched game filename tags like (1G+3D) or +3D or +3DLC if no DLC detected from patches
    if (dlc_count == 0 && !path.empty()) {
        static const QRegularExpression fn_dlc_tag{QStringLiteral(R"((?:\+|\b)([0-9]+)D(?:LC)?(?:\b|\)))"), QRegularExpression::CaseInsensitiveOption};
        const auto dm = fn_dlc_tag.match(QString::fromStdString(path));
        if (dm.hasMatch() && dm.hasCaptured(1)) {
            dlc_count = dm.captured(1).toInt();
        }
    }

    QString result = QObject::tr("Версия: %1").arg(version_num);
    if (dlc_count > 0) {
        const QString addons_word = dlc_count == 1 ? QObject::tr("Дополнение") : QObject::tr("Дополнения");
        result.append(QStringLiteral("\n%1: %2").arg(addons_word, QString::number(dlc_count)));
    }
    return result;
}

QString ResolveFileVersion(const FileSys::PatchManager& patch, Loader::AppLoader& loader,
                           const std::string& path, const QString& patch_versions) {
    QString ver_result;

    // 1. Try parsing update version from already resolved patch_versions (zero overhead)
    static const QRegularExpression update_ver_regex{QStringLiteral(R"(Update\s*\(([^)]+)\))")};
    const auto um = update_ver_regex.match(patch_versions);
    if (um.hasMatch() && !um.captured(1).isEmpty()) {
        const auto uv = um.captured(1).trimmed();
        if (uv != QStringLiteral("PACKED") && uv != QStringLiteral("NSP") &&
            uv != QStringLiteral("XCI") && !uv.isEmpty()) {
            ver_result = uv;
        }
    }

    // 2. Try highest priority Update patch from PatchManager / ContentProvider if still needed
    if (IsBaseVersion(ver_result)) {
        FileSys::VirtualFile update_raw_file;
        loader.ReadUpdateRaw(update_raw_file);
        const auto all_patches = patch.GetPatches(update_raw_file);
        for (const auto& p : all_patches) {
            if (p.type == FileSys::PatchType::Update && p.enabled && !p.version.empty() &&
                p.version != "PACKED") {
                ver_result = QString::fromStdString(p.version);
                break;
            }
        }
    }

    // Priority Check: If filename explicitly encodes an update container with internal_version > 0
    // (e.g. "(1.0.6 - 65536 - 0100811027E58000) (1G+1U)"), extract that version directly,
    // as embedded base NACP in multi-content packages only reports base game initial version (e.g. 1.0.1).
    const QString qpath = QString::fromStdString(path);
    static const QRegularExpression fn_pair_update_regex{
        QStringLiteral(R"(\(([0-9]+\.[0-9]+(?:\.[0-9]+)*)\s*-\s*([0-9]+))")};
    const auto pum = fn_pair_update_regex.match(qpath);
    if (pum.hasMatch() && !pum.captured(1).isEmpty()) {
        const u64 int_ver = pum.captured(2).toULongLong();
        if (int_ver > 0) {
            if (!IsBaseVersion(pum.captured(1))) {
                ver_result = pum.captured(1);
            } else if (IsBaseVersion(ver_result) && (int_ver % 65536ULL) == 0 &&
                       (int_ver / 65536ULL) <= 200) {
                ver_result = QStringLiteral("1.0.%1").arg(int_ver / 65536ULL);
            }
        }
    }

    // 3. Try reading control data directly from loader (fastest, zero PatchRomFS overhead)
    if (IsBaseVersion(ver_result)) {
        FileSys::NACP file_nacp;
        if (loader.ReadControlData(file_nacp) == Loader::ResultStatus::Success) {
            auto ver = file_nacp.GetVersionString();
            if (!ver.empty() && ver != "0") {
                ver_result = QString::fromStdString(ver);
            }
        }
    }

    // 4. Fallback to PatchManager control metadata (NACP)
    if (IsBaseVersion(ver_result)) {
        if (const auto nacp = patch.GetControlMetadata().first; nacp != nullptr) {
            const auto ver = nacp->GetVersionString();
            if (!ver.empty() && ver != "0") {
                ver_result = QString::fromStdString(ver);
            }
        }
    }

    // 5. Try extracting paired version from filename (e.g. "(1.0.10 - 655360 - ...)")
    if (IsBaseVersion(ver_result)) {
        if (pum.hasMatch() && !pum.captured(1).isEmpty()) {
            ver_result = pum.captured(1);
        } else {
            static const QRegularExpression fn_ver_regex{QStringLiteral(
                R"((?:[\(\[\s_]v?|\b)([0-9]+\.[0-9]+(?:\.[0-9]+)*)(?!\s*(?:GB|MB|KB|TB|ГБ|МБ|КБ|Б|B)\b))")};
            const auto m = fn_ver_regex.match(qpath);
            if (m.hasMatch() && m.hasCaptured(1)) {
                const QString parsed_ver = m.captured(1);
                if (!parsed_ver.isEmpty() && !IsBaseVersion(parsed_ver)) {
                    ver_result = parsed_ver;
                }
            }
        }
    }

    // 6. Try [v12345] style numeric version in filename if still base version
    if (IsBaseVersion(ver_result)) {
        static const QRegularExpression fn_vnum_regex{QStringLiteral(R"(\[v([0-9]+)\])")};
        const auto vm = fn_vnum_regex.match(qpath);
        if (vm.hasMatch()) {
            const u32 vnum = vm.captured(1).toUInt();
            if (vnum > 0) {
                ver_result = QString::number(vnum);
            }
        }
    }

    // Clean leading 'v' or whitespace
    while (ver_result.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
        ver_result.remove(0, 1);
    }
    ver_result = ver_result.trimmed();

    if (ver_result.isEmpty() || ver_result == QStringLiteral("0")) {
        ver_result = QStringLiteral("1.0.0");
    }

    return ver_result;
}

// MakeCachedGameListEntry is defined inline in game_list_p.h

QList<QStandardItem*> MakeGameListEntry(const std::string& path, const std::string& name,
                                        const std::size_t size, const std::vector<u8>& icon,
                                        Loader::AppLoader& loader, u64 program_id,
                                        const PlayTime::PlayTimeManager& play_time_manager,
                                        const FileSys::PatchManager& patch,
                                        QString* out_file_type = nullptr,
                                        QString* out_patch_versions = nullptr,
                                        QString* out_file_version = nullptr,
                                        QString* out_addons_text = nullptr,
                                        u8 platform_flags = 0,
                                        bool defer_heavy_patch_probe = false) {
    auto const file_type = loader.GetFileType();
    QString file_type_string = QString::fromStdString(Loader::GetFileTypeString(file_type));
    const auto ext = Common::ToLower(std::string(Common::FS::GetExtensionFromFilename(path)));
    if (ext == "nsz") {
        file_type_string = QStringLiteral("NSZ");
    } else if (ext == "xcz") {
        file_type_string = QStringLiteral("XCZ");
    } else if (ext == "nup") {
        file_type_string = QStringLiteral("NSP");
    } else if (ext == "nx") {
        file_type_string = QStringLiteral("NX");
    }

    const u64 file_path_hash = Common::CityHash64(path.data(), path.size());
    const std::string cache_key = fmt::format("{:016X}_{:016X}", program_id, file_path_hash);
    QString patch_versions;
    QString file_version;
    QString addons_text;
    if (defer_heavy_patch_probe) {
        FileSys::NACP nacp;
        if (loader.ReadControlData(nacp) == Loader::ResultStatus::Success && !nacp.GetVersionString().empty()) {
            file_version = QString::fromStdString(nacp.GetVersionString());
        } else {
            file_version = QStringLiteral("1.0.0");
        }
    } else {
        patch_versions = GetGameListCachedObject(
            cache_key, "pv.txt", [&patch, &loader] {
                return FormatPatchNameVersions(patch, loader, loader.IsRomFSUpdatable());
            });
        file_version = GetGameListCachedObject(
            cache_key, "fv.txt", [&patch, &loader, &path, &patch_versions]() {
                return ResolveFileVersion(patch, loader, path, patch_versions);
            });
        addons_text = GetGameListCachedObject(
            cache_key, "addons.txt", [&patch_versions, &file_version, &path]() {
                return FormatAddonsColumnText(patch_versions, file_version, path);
            });
    }

    if (out_file_type) {
        *out_file_type = file_type_string;
    }
    if (out_patch_versions) {
        *out_patch_versions = patch_versions;
    }
    if (out_file_version) {
        *out_file_version = file_version;
    }
    if (out_addons_text) {
        *out_addons_text = addons_text;
    }

    return MakeCachedGameListEntry(path, name, size, icon, file_type_string, program_id,
                                   play_time_manager, patch_versions, file_version, addons_text,
                                   platform_flags);
}
} // Anonymous namespace

GameListWorker::GameListWorker(FileSys::VirtualFilesystem vfs_,
                               FileSys::ManualContentProvider* provider_,
                               QVector<UISettings::GameDir>& game_dirs_,
                               const PlayTime::PlayTimeManager& play_time_manager_,
                               Core::System& system_,
                               bool refresh_factories_)
    : vfs{std::move(vfs_)}, provider{provider_}, game_dirs{game_dirs_},
      play_time_manager{play_time_manager_},
      refresh_factories{refresh_factories_},
      system{system_} {
    // We want the game list to manage our lifetime.
    setAutoDelete(false);
}

GameListWorker::~GameListWorker() {
    this->disconnect();
    stop_requested.store(true);
    processing_completed.Wait();
}

struct CachedGameEntry {
    GameListWorker::CachedGameMetadata meta;
    std::vector<u8> icon;
};

static std::mutex s_mem_cache_mutex;
static std::unordered_map<std::string, CachedGameEntry> s_mem_cache;

static std::mutex s_json_cache_mutex;
static QJsonObject s_cached_json_root;
static qint64 s_cached_json_size = -1;
static qint64 s_cached_json_mtime_ms = -1;
static std::unordered_map<std::string, GameListWorker::CachedGameMetadata> s_cached_bin_entries;
static qint64 s_cached_bin_size = -1;
static qint64 s_cached_bin_mtime_ms = -1;

namespace {
constexpr u32 META_BIN_MAGIC = 0x434D4753; // 'SGMC'
constexpr u32 META_BIN_VERSION = 2;

struct MetaBinFixed {
    u64 file_size = 0;
    u64 mtime = 0;
    u64 program_id = 0;
    u8 is_bootable = 0;
    u8 platform_flags = 0;
};

void AppendMetaStr(std::vector<u8>& out, const std::string& s) {
    const u32 n = static_cast<u32>((std::min<std::size_t>)(s.size(), 65535));
    const auto* np = reinterpret_cast<const u8*>(&n);
    out.insert(out.end(), np, np + sizeof(n));
    if (n > 0) out.insert(out.end(), s.data(), s.data() + n);
}

bool ReadMetaStr(const char* d, std::size_t sz, std::size_t& pos, std::string& out) {
    u32 n = 0;
    if (pos + sizeof(n) > sz) return false;
    std::memcpy(&n, d + pos, sizeof(n));
    pos += sizeof(n);
    if (n > 65535 || pos + n > sz) return false;
    out.assign(d + pos, n);
    pos += n;
    return true;
}

bool WriteBinaryMetadataCache(const std::filesystem::path& bin_path,
                              const std::unordered_map<std::string, GameListWorker::CachedGameMetadata>& entries) {
    std::vector<u8> buf;
    buf.reserve(entries.size() * 160 + 12);
    const std::array<u32, 3> hdr{META_BIN_MAGIC, META_BIN_VERSION, static_cast<u32>(entries.size())};
    const auto* hp = reinterpret_cast<const u8*>(hdr.data());
    buf.insert(buf.end(), hp, hp + sizeof(hdr));
    for (const auto& [path, m] : entries) {
        AppendMetaStr(buf, path);
        const MetaBinFixed fx{m.file_size, m.mtime, m.program_id, static_cast<u8>(m.is_bootable ? 1 : 0), m.platform_flags};
        const auto* fp = reinterpret_cast<const u8*>(&fx);
        buf.insert(buf.end(), fp, fp + sizeof(fx));
        for (const auto* s : {&m.name, &m.file_type_string, &m.patch_versions, &m.file_version, &m.addons_text}) {
            AppendMetaStr(buf, *s);
        }
    }
    if (!AtomicWriteBytes(bin_path, reinterpret_cast<const char*>(buf.data()), buf.size())) return false;
    const QFileInfo fi(QString::fromStdString(Common::FS::PathToUTF8String(bin_path)));
    std::scoped_lock lk(s_json_cache_mutex);
    s_cached_bin_entries = entries;
    s_cached_bin_size = fi.size();
    s_cached_bin_mtime_ms = fi.lastModified().toMSecsSinceEpoch();
    return true;
}

bool ReadBinaryMetadataCache(const std::filesystem::path& bin_path,
                             std::unordered_map<std::string, GameListWorker::CachedGameMetadata>& out_entries) {
    const QString qpath = QString::fromStdString(Common::FS::PathToUTF8String(bin_path));
    const QFileInfo fi(qpath);
    if (!fi.exists() || !fi.isFile()) return false;
    const qint64 cur_size = fi.size(), cur_mtime_ms = fi.lastModified().toMSecsSinceEpoch();
    {
        std::scoped_lock lk(s_json_cache_mutex);
        if (s_cached_bin_size == cur_size && s_cached_bin_mtime_ms == cur_mtime_ms && !s_cached_bin_entries.empty()) {
            out_entries = s_cached_bin_entries;
            return true;
        }
    }
    QFile f(qpath);
    if (!f.open(QFile::ReadOnly)) return false;
    const QByteArray bytes = f.readAll();
    const char* data = bytes.constData();
    const std::size_t size = static_cast<std::size_t>(bytes.size());
    std::array<u32, 3> hdr{};
    if (size < sizeof(hdr)) return false;
    std::memcpy(hdr.data(), data, sizeof(hdr));
    if (hdr[0] != META_BIN_MAGIC || hdr[1] != META_BIN_VERSION || hdr[2] > 200000) return false;
    std::size_t pos = sizeof(hdr);
    std::unordered_map<std::string, GameListWorker::CachedGameMetadata> parsed;
    parsed.reserve(hdr[2]);
    for (u32 i = 0; i < hdr[2]; ++i) {
        std::string key;
        MetaBinFixed fx{};
        if (!ReadMetaStr(data, size, pos, key) || pos + sizeof(fx) > size) return false;
        std::memcpy(&fx, data + pos, sizeof(fx));
        pos += sizeof(fx);
        GameListWorker::CachedGameMetadata m{fx.file_size, fx.mtime, fx.program_id, {}, {}, {}, {}, {}, fx.is_bootable != 0, fx.platform_flags};
        for (auto* s : {&m.name, &m.file_type_string, &m.patch_versions, &m.file_version, &m.addons_text}) {
            if (!ReadMetaStr(data, size, pos, *s)) return false;
        }
        parsed.emplace(std::move(key), std::move(m));
    }
    {
        std::scoped_lock lk(s_json_cache_mutex);
        s_cached_bin_entries = parsed;
        s_cached_bin_size = cur_size;
        s_cached_bin_mtime_ms = cur_mtime_ms;
    }
    out_entries = std::move(parsed);
    return true;
}
} // namespace

void GameListWorker::ClearMemoryCache() {
    {
        std::scoped_lock lk(s_mem_cache_mutex);
        s_mem_cache.clear();
    }
    {
        std::scoped_lock lk(s_json_cache_mutex);
        s_cached_json_root = QJsonObject{};
        s_cached_json_size = -1;
        s_cached_json_mtime_ms = -1;
        s_cached_bin_entries.clear();
        s_cached_bin_size = -1;
        s_cached_bin_mtime_ms = -1;
    }
}

void GameListWorker::InvalidateTitleCache(u64 program_id) {
    if (program_id == 0) {
        return;
    }

    {
        std::scoped_lock lk(s_mem_cache_mutex);
        for (auto it = s_mem_cache.begin(); it != s_mem_cache.end();) {
            if (it->second.meta.program_id == program_id) {
                it = s_mem_cache.erase(it);
            } else {
                ++it;
            }
        }
    }

    {
        std::scoped_lock lk(s_json_cache_mutex);
        s_cached_json_root = QJsonObject{};
        s_cached_json_size = -1;
        s_cached_json_mtime_ms = -1;
        s_cached_bin_entries.clear();
        s_cached_bin_size = -1;
        s_cached_bin_mtime_ms = -1;
    }

    const auto cache_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "game_list";
    const std::string prefix = fmt::format("{:016X}_", program_id);
    std::error_code ec;
    if (!std::filesystem::exists(cache_dir, ec) || ec) {
        return;
    }
    for (const auto& entry : std::filesystem::directory_iterator(
             cache_dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
        if (ec) {
            break;
        }
        std::error_code fec;
        if (!entry.is_regular_file(fec) || fec) {
            continue;
        }
        const std::string fname = Common::FS::PathToUTF8String(entry.path().filename());
        if (fname.starts_with(prefix) &&
            (fname.ends_with(".pv.txt") || fname.ends_with(".fv.txt") ||
             fname.ends_with(".addons.txt"))) {
            std::error_code rm_ec;
            std::filesystem::remove(entry.path(), rm_ec);
        }
    }
}

bool GameListWorker::ComputeTitleMetadata(Core::System& core_system,
                                          const std::shared_ptr<FileSys::VfsFilesystem>& vfs_fs,
                                          u64 program_id, const std::string& full_path,
                                          QString& out_patch_versions, QString& out_file_version,
                                          QString& out_addons_text) {
    if (program_id == 0 || full_path.empty() || !vfs_fs) {
        return false;
    }

    const auto vfile = Core::GetGameFileFromPath(vfs_fs, full_path);
    if (!vfile) {
        return false;
    }

    const auto loader = Loader::GetLoader(core_system, vfile);
    if (!loader) {
        return false;
    }

    const FileSys::PatchManager patch{program_id, core_system.GetFileSystemController(),
                                      core_system.GetContentProvider()};
    out_patch_versions = FormatPatchNameVersions(patch, *loader, loader->IsRomFSUpdatable());
    out_file_version = ResolveFileVersion(patch, *loader, full_path, out_patch_versions);
    out_addons_text = FormatAddonsColumnText(out_patch_versions, out_file_version, full_path);

    if (UISettings::values.cache_game_list) {
        const auto cache_dir =
            Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "game_list";
        const u64 file_path_hash = Common::CityHash64(full_path.data(), full_path.size());
        const std::string cache_key = fmt::format("{:016X}_{:016X}", program_id, file_path_hash);

        const QByteArray pv_bytes = out_patch_versions.toUtf8();
        const QByteArray fv_bytes = out_file_version.toUtf8();
        const QByteArray addons_bytes = out_addons_text.toUtf8();
        AtomicWriteBytes(cache_dir / fmt::format("{}.pv.txt", cache_key), pv_bytes.constData(),
                         static_cast<size_t>(pv_bytes.size()));
        AtomicWriteBytes(cache_dir / fmt::format("{}.fv.txt", cache_key), fv_bytes.constData(),
                         static_cast<size_t>(fv_bytes.size()));
        AtomicWriteBytes(cache_dir / fmt::format("{}.addons.txt", cache_key),
                         addons_bytes.constData(), static_cast<size_t>(addons_bytes.size()));

        const auto bin_path = cache_dir / "file_metadata_cache.bin";
        std::unordered_map<std::string, CachedGameMetadata> bin_entries;
        if (ReadBinaryMetadataCache(bin_path, bin_entries)) {
            if (auto bit = bin_entries.find(full_path); bit != bin_entries.end()) {
                bit->second.patch_versions = out_patch_versions.toStdString();
                bit->second.file_version = out_file_version.toStdString();
                bit->second.addons_text = out_addons_text.toStdString();
                WriteBinaryMetadataCache(bin_path, bin_entries);
            }
        }

        const QString qpath = QString::fromStdString(full_path);
        QJsonObject root = ReadCachedMetadataRoot();
        if (!root.isEmpty() && root.contains(qpath)) {
            QJsonObject obj = root.value(qpath).toObject();
            obj.insert(QStringLiteral("patches"), out_patch_versions);
            obj.insert(QStringLiteral("version"), out_file_version);
            obj.insert(QStringLiteral("addons"), out_addons_text);
            root.insert(qpath, obj);

            const auto json_path = cache_dir / "file_metadata_cache.json";
            const QByteArray json_bytes = QJsonDocument(root).toJson(QJsonDocument::Compact);
            if (AtomicWriteBytes(json_path, json_bytes.constData(),
                                 static_cast<size_t>(json_bytes.size()))) {
                const QFileInfo fi(QString::fromStdString(Common::FS::PathToUTF8String(json_path)));
                std::scoped_lock lk(s_json_cache_mutex);
                s_cached_json_root = root;
                s_cached_json_size = fi.size();
                s_cached_json_mtime_ms = fi.lastModified().toMSecsSinceEpoch();
            }
        }
    }

    {
        std::scoped_lock lk(s_mem_cache_mutex);
        auto it = s_mem_cache.find(full_path);
        if (it != s_mem_cache.end()) {
            it->second.meta.patch_versions = out_patch_versions.toStdString();
            it->second.meta.file_version = out_file_version.toStdString();
            it->second.meta.addons_text = out_addons_text.toStdString();
        }
    }

    return true;
}

QJsonObject GameListWorker::ReadCachedMetadataRoot() {
    if (!UISettings::values.cache_game_list) {
        return {};
    }
    const auto cache_path = Common::FS::PathToUTF8String(
        Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "game_list" / "file_metadata_cache.json");
    const QString qpath = QString::fromStdString(cache_path);
    const QFileInfo fi(qpath);
    if (!fi.exists() || !fi.isFile()) {
        return {};
    }
    const qint64 cur_size = fi.size();
    const qint64 cur_mtime_ms = fi.lastModified().toMSecsSinceEpoch();
    {
        std::scoped_lock lk(s_json_cache_mutex);
        if (s_cached_json_size == cur_size && s_cached_json_mtime_ms == cur_mtime_ms &&
            !s_cached_json_root.isEmpty()) {
            return s_cached_json_root;
        }
    }

    QFile file(qpath);
    if (!file.open(QFile::ReadOnly)) {
        return {};
    }
    QJsonParseError parse_err{};
    const auto doc = QJsonDocument::fromJson(file.readAll(), &parse_err);
    if (parse_err.error != QJsonParseError::NoError || !doc.isObject()) {
        LOG_WARNING(Frontend, "Game list cache corrupted ({}), falling back to full scan",
                    parse_err.errorString().toStdString());
        return {};
    }
    const QJsonObject root = doc.object();
    {
        std::scoped_lock lk(s_json_cache_mutex);
        s_cached_json_root = root;
        s_cached_json_size = cur_size;
        s_cached_json_mtime_ms = cur_mtime_ms;
    }
    return root;
}

bool GameListWorker::ReadCachedMetadataEntries(
    std::unordered_map<std::string, CachedGameMetadata>& out_entries) {
    out_entries.clear();
    if (!UISettings::values.cache_game_list) {
        return false;
    }
    const auto bin_path =
        Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "game_list" / "file_metadata_cache.bin";
    if (ReadBinaryMetadataCache(bin_path, out_entries)) {
        return true;
    }
    const auto root = ReadCachedMetadataRoot();
    if (root.isEmpty()) {
        return false;
    }
    out_entries.reserve(static_cast<std::size_t>(root.size()));
    for (auto it = root.begin(); it != root.end(); ++it) {
        const auto obj = it.value().toObject();
        CachedGameMetadata meta;
        meta.file_size = static_cast<u64>(obj.value(QStringLiteral("size")).toVariant().toULongLong());
        meta.mtime = static_cast<u64>(obj.value(QStringLiteral("mtime")).toVariant().toULongLong());
        meta.program_id = obj.value(QStringLiteral("id")).toString().toULongLong(nullptr, 16);
        meta.name = obj.value(QStringLiteral("name")).toString().toStdString();
        meta.file_type_string = obj.value(QStringLiteral("type")).toString().toStdString();
        meta.patch_versions = obj.value(QStringLiteral("patches")).toString().toStdString();
        meta.file_version = obj.value(QStringLiteral("version")).toString().toStdString();
        meta.addons_text = obj.value(QStringLiteral("addons")).toString().toStdString();
        meta.is_bootable = obj.value(QStringLiteral("bootable")).toBool(true);
        meta.platform_flags = static_cast<u8>(obj.value(QStringLiteral("platform_flags")).toInt(0));
        out_entries.emplace(it.key().toStdString(), std::move(meta));
    }
    return !out_entries.empty();
}

void GameListWorker::LoadMetadataCache() {
    metadata_cache.clear();
    emitted_entries.clear();
    metadata_cache_dirty = false;
    if (!UISettings::values.cache_game_list) {
        return;
    }
    const auto bin_path =
        Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "game_list" / "file_metadata_cache.bin";
    if (ReadBinaryMetadataCache(bin_path, metadata_cache)) {
        return;
    }
    if (ReadCachedMetadataEntries(metadata_cache)) {
        metadata_cache_dirty = true; // Migrate legacy JSON cache to compact binary format
    }
}

void GameListWorker::SaveMetadataCache() {
    if (!UISettings::values.cache_game_list || !metadata_cache_dirty) {
        return;
    }
    const auto bin_path =
        Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "game_list" / "file_metadata_cache.bin";
    if (WriteBinaryMetadataCache(bin_path, metadata_cache)) {
        metadata_cache_dirty = false;
    }
}

void GameListWorker::ProcessEvents(GameListModel* model) {
    while (true) {
        std::function<void(GameListModel*)> func;
        {
            // Lock queue to protect concurrent modification.
            std::scoped_lock lk(lock);

            // If we can't pop a function, return.
            if (queued_events.empty()) {
                return;
            }

            // Pop a function.
            func = std::move(queued_events.back());
            queued_events.pop_back();
        }

        // Run the function.
        func(model);
    }
}

template <typename F>
void GameListWorker::RecordEvent(F&& func) {
    {
        // Lock queue to protect concurrent modification.
        std::scoped_lock lk(lock);

        // Add the function into the front of the queue.
        queued_events.emplace_front(std::move(func));
    }

    // Data now available.
    emit DataAvailable();
}

void GameListWorker::AddTitlesToGameList(GameListDir* parent_dir) {
    using namespace FileSys;

    const auto& cache = system.GetContentProviderUnion();
    auto slot_filter = std::optional<ContentProviderUnionSlot>{};
    if (parent_dir->type() == static_cast<int>(GameListItemType::SdmcDir)) {
        slot_filter = ContentProviderUnionSlot::SDMC;
    } else if (parent_dir->type() == static_cast<int>(GameListItemType::UserNandDir)) {
        slot_filter = ContentProviderUnionSlot::UserNAND;
    } else if (parent_dir->type() == static_cast<int>(GameListItemType::SysNandDir)) {
        slot_filter = ContentProviderUnionSlot::SysNAND;
    }
    const auto installed_games =
        cache.ListEntriesFilterOrigin(slot_filter, TitleType::Application, ContentRecordType::Program);

    std::vector<QList<QStandardItem*>> installed_batch;
    installed_batch.reserve(installed_games.size());

    auto store_neg = [&](const std::string& path, u64 sz, u64 mt) {
        CachedGameMetadata meta;
        meta.file_size = sz;
        meta.mtime = mt;
        meta.is_bootable = false;
        metadata_cache[path] = meta;
        metadata_cache_dirty = true;
        std::scoped_lock lk(s_mem_cache_mutex);
        s_mem_cache[path] = CachedGameEntry{std::move(meta), {}};
    };

    for (const auto& [slot, game] : installed_games) {
        if (slot == ContentProviderUnionSlot::FrontendManual || stop_requested) {
            continue;
        }
        const auto file = cache.GetEntryUnparsed(game.title_id, game.type);
        if (!file) {
            continue;
        }
        const std::string full_path = file->GetFullPath();
        const u64 file_sz = file->GetSize();
        std::error_code ec;
        const auto lwt = std::filesystem::last_write_time(Common::FS::ToU8String(full_path), ec);
        const u64 mtime_val = ec ? 0 : static_cast<u64>(lwt.time_since_epoch().count());

        // 1. In-memory cache hit
        bool handled_installed = false;
        if (UISettings::values.cache_game_list) {
            std::scoped_lock lk(s_mem_cache_mutex);
            if (const auto it = s_mem_cache.find(full_path); it != s_mem_cache.end()) {
                const auto& me = it->second;
                const auto& m = me.meta;
                if (!m.is_bootable) {
                    handled_installed = true;
                } else if (m.program_id != 0 && (m.program_id & 0xFFF) == 0) {
                    const std::string dedup_key =
                        BuildGameListDedupKey(m.program_id, m.file_type_string, full_path, m.file_version);
                    if (!emitted_entries.contains(full_path) && !emitted_entries.contains(dedup_key)) {
                        installed_batch.push_back(MakeCachedGameListEntry(
                            full_path, m.name, file_sz, me.icon,
                            QString::fromStdString(m.file_type_string), m.program_id, play_time_manager,
                            QString::fromStdString(m.patch_versions), QString::fromStdString(m.file_version),
                            QString::fromStdString(m.addons_text), m.platform_flags));
                        emitted_entries.insert(full_path);
                        emitted_entries.insert(dedup_key);
                    }
                    if (!metadata_cache.contains(full_path)) {
                        metadata_cache[full_path] = m;
                        metadata_cache_dirty = true;
                    }
                    handled_installed = true;
                }
            }
        }
        if (handled_installed) {
            continue;
        }

        // 2. Persistent metadata cache hit (zero per-file cover/mods disk stats on startup)
        const auto cache_it = metadata_cache.find(full_path);
        if (cache_it != metadata_cache.end() && cache_it->second.file_size == file_sz &&
            (mtime_val == 0 || cache_it->second.mtime == mtime_val)) {
            const auto& cached = cache_it->second;
            if (!cached.is_bootable) {
                std::scoped_lock lk(s_mem_cache_mutex);
                s_mem_cache[full_path] = CachedGameEntry{cached, {}};
                continue;
            }
            const std::string dedup_key = BuildGameListDedupKey(
                cached.program_id, cached.file_type_string, full_path, cached.file_version);
            if (!emitted_entries.contains(full_path) && !emitted_entries.contains(dedup_key) &&
                cached.program_id != 0 && (cached.program_id & 0xFFF) == 0) {
                installed_batch.push_back(MakeCachedGameListEntry(
                    full_path, cached.name, cached.file_size, {},
                    QString::fromStdString(cached.file_type_string), cached.program_id,
                    play_time_manager, QString::fromStdString(cached.patch_versions),
                    QString::fromStdString(cached.file_version),
                    QString::fromStdString(cached.addons_text), cached.platform_flags));
                emitted_entries.insert(full_path);
                emitted_entries.insert(dedup_key);
                std::scoped_lock lk(s_mem_cache_mutex);
                s_mem_cache[full_path] = CachedGameEntry{cached, {}};
            }
            continue;
        }

        // 3. Fallback: Parse loader and PatchManager for new/uncached NCAs
        std::unique_ptr<Loader::AppLoader> loader = Loader::GetLoader(system, file);
        if (!loader) {
            store_neg(full_path, file_sz, mtime_val);
            continue;
        }

        std::vector<u8> icon;
        std::string name;
        u64 program_id = 0;
        const auto result = loader->ReadProgramId(program_id);
        if (result != Loader::ResultStatus::Success || program_id == 0 || (program_id & 0xFFF) != 0) {
            store_neg(full_path, file_sz, mtime_val);
            continue;
        }

        const PatchManager patch{program_id, system.GetFileSystemController(),
                                 system.GetContentProvider()};
        LOG_INFO(Frontend, "PatchManager initiated for id {:X}", program_id);
        if (const auto control = cache.GetEntry(game.title_id, ContentRecordType::Control)) {
            GetMetadataFromControlNCA(patch, *control, icon, name);
        }

        u8 pflags = Common::IsSwitch2TitleId(program_id) ? Common::PLATFORM_FLAG_NATIVE_SWITCH2 : Common::PLATFORM_FLAG_NONE;
        if (loader->IsSwitch2ProgramCached().value_or(false)) pflags |= Common::PLATFORM_FLAG_NATIVE_SWITCH2;
        QString ftype, pvers, fvers, atext;
        auto entry = MakeGameListEntry(full_path, name, file_sz, icon, *loader, program_id,
                                       play_time_manager, patch, &ftype, &pvers, &fvers, &atext, pflags);

        CachedGameMetadata meta{file_sz, mtime_val, program_id, name, ftype.toStdString(),
                                pvers.toStdString(), fvers.toStdString(), atext.toStdString(), true, pflags};
        metadata_cache[full_path] = meta;
        metadata_cache_dirty = true;
        {
            std::scoped_lock lk(s_mem_cache_mutex);
            s_mem_cache[full_path] = CachedGameEntry{meta, icon};
        }

        const std::string canon_path = GameListItemPath::NormalizeCanonicalPath(
            QString::fromStdString(full_path)).toStdString();
        const std::string dedup_key =
            BuildGameListDedupKey(program_id, ftype.toStdString(), full_path, fvers.toStdString());
        if (!emitted_entries.contains(canon_path) && !emitted_entries.contains(dedup_key)) {
            installed_batch.push_back(std::move(entry));
            emitted_entries.insert(canon_path);
            emitted_entries.insert(dedup_key);
        }
    }

    if (!installed_batch.empty()) {
        RecordEvent([batch = std::move(installed_batch), parent_dir](GameListModel* model) mutable {
            for (auto& entry : batch) {
                model->AddEntry(entry, parent_dir);
            }
            emit model->ShowList(true);
        });
    }
}

namespace {
struct ParsedContainer {
    FileSys::VirtualFile file;
    Loader::FileType file_type = Loader::FileType::Unknown;
    std::shared_ptr<FileSys::NSP> nsp;
    std::shared_ptr<FileSys::XCI> xci;
};

ParsedContainer ParseContainerOnce(const FileSys::VirtualFile& file, const std::string& path) {
    ParsedContainer pc;
    if (!file || file->GetSize() == 0) {
        return pc;
    }
    pc.file = file;
    pc.file_type = Loader::IdentifyFile(file);
    if (pc.file_type == Loader::FileType::Unknown || pc.file_type == Loader::FileType::Error) {
        pc.file_type = Loader::GuessFromFilename(path);
    }
    if (pc.file_type == Loader::FileType::NSP || pc.file_type == Loader::FileType::NSZ) {
        auto nsp = std::make_shared<FileSys::NSP>(file);
        if (nsp->GetStatus() == Loader::ResultStatus::Success) {
            pc.nsp = std::move(nsp);
        }
    } else if (pc.file_type == Loader::FileType::XCI || pc.file_type == Loader::FileType::XCZ) {
        auto xci = std::make_shared<FileSys::XCI>(file);
        auto sec = xci->GetSecurePartitionNSP();
        if (xci->GetStatus() == Loader::ResultStatus::Success ||
            (sec && (sec->GetStatus() == Loader::ResultStatus::Success || !sec->GetNCAsCollapsed().empty()))) {
            pc.nsp = std::move(sec);
            pc.xci = std::move(xci);
        }
    }
    return pc;
}

bool IsBootableNspContainer(const std::shared_ptr<FileSys::NSP>& nsp) {
    if (!nsp) return false;
    if (nsp->IsExtractedType()) return true;
    for (const auto& [tid, nca_map] : nsp->GetNCAs()) {
        if (tid == 0 || (tid & 0xFFFULL) != 0) continue;
        if (const auto it = nca_map.find({FileSys::TitleType::Application, FileSys::ContentRecordType::Program});
            it != nca_map.end() && it->second != nullptr) {
            return true;
        }
    }
    return false;
}

class ContainerMetaLoader final : public Loader::AppLoader {
public:
    ContainerMetaLoader(Core::System& sys, const ParsedContainer& pc, u64 target_pid)
        : AppLoader(pc.file), file_type(pc.file_type), nsp(pc.nsp), xci(pc.xci),
          explicit_pid(target_pid) {
        u64 base_tid = explicit_pid != 0 ? FileSys::GetBaseTitleID(explicit_pid) : 0;
        if (base_tid == 0) {
            u64 pid = 0;
            ReadProgramId(pid);
            base_tid = FileSys::GetBaseTitleID(pid);
        }
        std::shared_ptr<FileSys::NCA> ctrl;
        if (xci && explicit_pid == 0) {
            ctrl = xci->GetNCAByType(FileSys::NCAContentType::Control);
        }
        if ((!ctrl || ctrl->GetStatus() != Loader::ResultStatus::Success) && nsp) {
            if (base_tid != 0) {
                ctrl = nsp->GetNCA(FileSys::GetUpdateTitleID(base_tid), FileSys::ContentRecordType::Control);
                if (!ctrl || ctrl->GetStatus() != Loader::ResultStatus::Success) {
                    ctrl = nsp->GetNCA(base_tid, FileSys::ContentRecordType::Control);
                }
            }
            if (!ctrl || ctrl->GetStatus() != Loader::ResultStatus::Success) {
                for (const auto& item : nsp->GetNCAsCollapsed()) {
                    if (!item || item->GetType() != FileSys::NCAContentType::Control ||
                        item->GetStatus() != Loader::ResultStatus::Success) {
                        continue;
                    }
                    if (explicit_pid != 0 && FileSys::GetBaseTitleID(item->GetTitleId()) != base_tid) {
                        continue;
                    }
                    ctrl = item;
                    if ((item->GetTitleId() & 0x800) != 0) break;
                }
            }
        }
        if (ctrl && ctrl->GetStatus() == Loader::ResultStatus::Success) {
            const u64 pm_tid = base_tid != 0 ? base_tid : FileSys::GetBaseTitleID(ctrl->GetTitleId());
            const FileSys::PatchManager pm{pm_tid, sys.GetFileSystemController(), sys.GetContentProvider()};
            std::tie(nacp_file, icon_file) = pm.ParseControlNCA(*ctrl);
        }
    }

    Loader::FileType GetFileType() const override { return file_type; }
    LoadResult Load(Kernel::KProcess&, Core::System&) override {
        return {Loader::ResultStatus::ErrorNotImplemented, {}};
    }
    Loader::ResultStatus ReadProgramId(u64& out_pid) override {
        if (explicit_pid != 0) { out_pid = explicit_pid; return Loader::ResultStatus::Success; }
        out_pid = xci ? xci->GetProgramTitleID() : (nsp ? nsp->GetProgramTitleID() : 0);
        if (out_pid == 0 && nsp) {
            for (const auto& item : nsp->GetNCAsCollapsed()) {
                if (item && item->GetTitleId() != 0 && (item->GetTitleId() & 0xFFF) == 0 &&
                    item->GetType() == FileSys::NCAContentType::Program) {
                    out_pid = item->GetTitleId();
                    return Loader::ResultStatus::Success;
                }
            }
            for (const auto& item : nsp->GetNCAsCollapsed()) {
                if (item && item->GetTitleId() != 0) {
                    out_pid = xci ? FileSys::GetBaseTitleID(item->GetTitleId()) : item->GetTitleId();
                    return Loader::ResultStatus::Success;
                }
            }
        }
        return out_pid != 0 ? Loader::ResultStatus::Success : Loader::ResultStatus::ErrorNotInitialized;
    }
    Loader::ResultStatus ReadProgramIds(std::vector<u64>& out_pids) override {
        out_pids = xci ? xci->GetProgramTitleIDs() : (nsp ? nsp->GetProgramTitleIDs() : std::vector<u64>{});
        if (out_pids.empty() && nsp) {
            for (const auto& item : nsp->GetNCAsCollapsed()) {
                if (item && item->GetTitleId() != 0) out_pids.push_back(item->GetTitleId());
            }
        }
        return Loader::ResultStatus::Success;
    }
    Loader::ResultStatus ReadIcon(std::vector<u8>& buf) override {
        if (!icon_file) return Loader::ResultStatus::ErrorNoControl;
        buf = icon_file->ReadAllBytes();
        return buf.empty() ? Loader::ResultStatus::ErrorNoControl : Loader::ResultStatus::Success;
    }
    Loader::ResultStatus ReadTitle(std::string& title) override {
        if (!nacp_file) return Loader::ResultStatus::ErrorNoControl;
        title = nacp_file->GetApplicationName();
        return title.empty() ? Loader::ResultStatus::ErrorNoControl : Loader::ResultStatus::Success;
    }
    Loader::ResultStatus ReadControlData(FileSys::NACP& ctrl) override {
        if (!nacp_file) return Loader::ResultStatus::ErrorNoControl;
        ctrl = *nacp_file;
        return Loader::ResultStatus::Success;
    }
    Loader::ResultStatus ReadUpdateRaw(FileSys::VirtualFile& out_file) override {
        if (!nsp || nsp->IsExtractedType()) return Loader::ResultStatus::ErrorNoPackedUpdate;
        u64 pid = 0;
        ReadProgramId(pid);
        if (pid != 0) {
            if (const auto raw = nsp->GetNCAFile(FileSys::GetUpdateTitleID(pid), FileSys::ContentRecordType::Program)) {
                const FileSys::NCA nca_test(raw);
                if (nca_test.GetStatus() == Loader::ResultStatus::Success ||
                    nca_test.GetStatus() == Loader::ResultStatus::ErrorMissingBKTRBaseRomFS) {
                    out_file = raw;
                    return Loader::ResultStatus::Success;
                }
            }
        }
        for (const auto& item : nsp->GetNCAsCollapsed()) {
            if (item && item->GetType() == FileSys::NCAContentType::Program &&
                ((item->GetTitleId() & 0x800) != 0 ||
                 item->GetStatus() == Loader::ResultStatus::ErrorMissingBKTRBaseRomFS)) {
                out_file = item->GetBaseFile();
                return Loader::ResultStatus::Success;
            }
        }
        return Loader::ResultStatus::ErrorNoPackedUpdate;
    }

private:
    Loader::FileType file_type;
    std::shared_ptr<FileSys::NSP> nsp;
    std::shared_ptr<FileSys::XCI> xci;
    u64 explicit_pid = 0;
    FileSys::VirtualFile icon_file;
    std::unique_ptr<FileSys::NACP> nacp_file;
};
} // namespace

void GameListWorker::ScanDirectory(const std::string& dir_path, bool deep_scan,
                                   GameListDir* parent_dir) {
    std::string norm_root = dir_path;
    while (!norm_root.empty() && (norm_root.back() == '/' || norm_root.back() == '\\')) {
        norm_root.pop_back();
    }
    const std::string lower_root = Common::ToLower(norm_root);
    if (lower_root.ends_with("/cheats") || lower_root.ends_with("\\cheats") || lower_root.ends_with("cheats")) {
        return;
    }

    struct FoundFileInfo {
        std::string physical_name;
        std::string canonical_path;
        u64 file_sz = 0;
        u64 mtime_val = 0;
    };

    std::vector<FoundFileInfo> found_files;
    found_files.reserve(128);

    const std::filesystem::path root_fs_path = GameListDirUtil::ToLongFsPath(dir_path);

    auto try_collect_file = [&](const std::filesystem::directory_entry& de) {
        std::error_code type_ec;
        if (!de.is_regular_file(type_ec) || type_ec) return;
        const auto physical_name = GameListDirUtil::CleanUtf8Path(de.path());
        diagnostics.ObservePath(physical_name);
        if (!GameListDirUtil::IsSupportedRomFileFast(de.path()) || GameListDirUtil::IsIncompleteDownloadFilename(physical_name)) return;
        std::error_code last_ec, sz_ec;
        const auto last_write = de.last_write_time(last_ec);
        const u64 mtime_val = last_ec ? 0 : static_cast<u64>(last_write.time_since_epoch().count());
        const u64 file_sz = de.file_size(sz_ec);
        if (!sz_ec && file_sz > 0) {
            std::string canon = GameListItemPath::NormalizeCanonicalPath(
                QString::fromStdString(physical_name)).toStdString();
            rom_snapshot.push_back(GameListDirUtil::RomSnapshotEntry{canon, file_sz, mtime_val});
            found_files.push_back(FoundFileInfo{physical_name, std::move(canon), file_sz, mtime_val});
        }
    };

    std::error_code ec;
    if (deep_scan) {
        std::filesystem::recursive_directory_iterator it(root_fs_path, std::filesystem::directory_options::skip_permission_denied, ec);
        for (const std::filesystem::recursive_directory_iterator end; !ec && it != end && !stop_requested;) {
            std::error_code type_ec;
            if (it->is_directory(type_ec) && !type_ec) {
                if (GameListDirUtil::ShouldPruneDirectory(it->path())) {
                    it.disable_recursion_pending();
                } else if (watch_list.size() < 64) {
                    const QString sub_q = QString::fromStdString(GameListDirUtil::CleanUtf8Path(it->path()));
                    if (!GameListDirUtil::IsInternalEmulatorPath(sub_q)) {
                        watch_list.append(sub_q);
                    }
                }
            } else {
                try_collect_file(*it);
            }
            it.increment(ec);
            if (ec) {
                ec.clear();
                std::error_code pop_ec;
                if (it.depth() > 0) { it.pop(pop_ec); if (pop_ec) break; } else break;
            }
        }
    } else {
        std::filesystem::directory_iterator it(root_fs_path, std::filesystem::directory_options::skip_permission_denied, ec);
        for (const std::filesystem::directory_iterator end; !ec && it != end && !stop_requested;) {
            try_collect_file(*it);
            it.increment(ec);
            if (ec) { ec.clear(); break; }
        }
    }

    if (stop_requested) {
        return;
    }

    // Prefer newer files first so deduplication and cover cache always keep the latest build/dump
    std::stable_sort(found_files.begin(), found_files.end(), [](const FoundFileInfo& a, const FoundFileInfo& b) {
        return a.mtime_val != b.mtime_val ? (a.mtime_val > b.mtime_val) : (a.physical_name < b.physical_name);
    });

    // Step 1: Instant emission of all cached games (0 per-file cover/mods disk stats on startup)
    std::vector<FoundFileInfo> uncached_files;
    uncached_files.reserve(found_files.size());
    std::vector<std::string> deferred_provider_files;
    deferred_provider_files.reserve(found_files.size());
    std::vector<QList<QStandardItem*>> cached_batch;
    cached_batch.reserve(found_files.size());

    const auto cache_dir_base = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "game_list";

    for (const auto& file_info : found_files) {
        if (stop_requested) {
            return;
        }

        // 1. Ultra-fast in-memory cache hit
        bool handled_by_mem = false;
        if (UISettings::values.cache_game_list) {
            std::scoped_lock lk(s_mem_cache_mutex);
            if (const auto it = s_mem_cache.find(file_info.physical_name); it != s_mem_cache.end()) {
                const auto& me = it->second;
                const auto& m = me.meta;
                if (m.file_size == file_info.file_sz && m.mtime == file_info.mtime_val) {
                    handled_by_mem = true;
                    if (!m.is_bootable) {
                        diagnostics.RecordNonBootablePath(file_info.physical_name);
                        if (Settings::values.ext_content_from_game_dirs.GetValue()) {
                            deferred_provider_files.push_back(file_info.physical_name);
                        }
                    } else {
                        const std::string dedup_key = BuildGameListDedupKey(
                            m.program_id, m.file_type_string, file_info.physical_name, m.file_version);
                        if (!emitted_entries.contains(file_info.canonical_path) &&
                            !emitted_entries.contains(dedup_key) && m.program_id != 0 &&
                            (m.program_id & 0xFFF) == 0) {
                            cached_batch.push_back(MakeCachedGameListEntry(
                                file_info.physical_name, m.name, m.file_size, me.icon,
                                QString::fromStdString(m.file_type_string), m.program_id,
                                play_time_manager, QString::fromStdString(m.patch_versions),
                                QString::fromStdString(m.file_version), QString::fromStdString(m.addons_text),
                                m.platform_flags));
                            emitted_entries.insert(file_info.canonical_path);
                            emitted_entries.insert(dedup_key);
                        }
                        if (!metadata_cache.contains(file_info.physical_name)) {
                            metadata_cache[file_info.physical_name] = m;
                            metadata_cache_dirty = true;
                        }
                    }
                }
            }
        }
        if (handled_by_mem) {
            continue;
        }

        // 2. Persistent metadata cache fallback
        const auto cache_it = metadata_cache.find(file_info.physical_name);
        if (cache_it != metadata_cache.end() && cache_it->second.file_size == file_info.file_sz &&
            cache_it->second.mtime == file_info.mtime_val) {
            const auto& cached = cache_it->second;
            if (!cached.is_bootable) {
                diagnostics.RecordNonBootablePath(file_info.physical_name);
                if (Settings::values.ext_content_from_game_dirs.GetValue()) {
                    deferred_provider_files.push_back(file_info.physical_name);
                }
                std::scoped_lock lk(s_mem_cache_mutex);
                s_mem_cache[file_info.physical_name] = CachedGameEntry{cached, {}};
                continue;
            }
            const std::string dedup_key = BuildGameListDedupKey(
                cached.program_id, cached.file_type_string, file_info.physical_name, cached.file_version);
            if (!emitted_entries.contains(file_info.canonical_path) && !emitted_entries.contains(dedup_key) &&
                cached.program_id != 0 && (cached.program_id & 0xFFF) == 0) {
                cached_batch.push_back(MakeCachedGameListEntry(
                    file_info.physical_name, cached.name, cached.file_size, {},
                    QString::fromStdString(cached.file_type_string), cached.program_id,
                    play_time_manager, QString::fromStdString(cached.patch_versions),
                    QString::fromStdString(cached.file_version),
                    QString::fromStdString(cached.addons_text), cached.platform_flags));
                emitted_entries.insert(file_info.canonical_path);
                emitted_entries.insert(dedup_key);
                std::scoped_lock lk(s_mem_cache_mutex);
                s_mem_cache[file_info.physical_name] = CachedGameEntry{cached, {}};
            }
        } else {
            uncached_files.push_back(file_info);
        }
    }

    if (!cached_batch.empty()) {
        RecordEvent([batch = std::move(cached_batch), parent_dir](GameListModel* model) mutable {
            for (auto& entry : batch) {
                model->AddEntry(entry, parent_dir);
            }
            emit model->ShowList(true);
        });
    }

    for (const auto& phys_path : deferred_provider_files) {
        if (stop_requested) return;
        const auto file = vfs->OpenFile(phys_path, FileSys::OpenMode::Read);
        if (file && file->GetSize() > 0) {
            provider->AddEntriesFromContainer(file, true);
        }
    }

    if (uncached_files.empty() || stop_requested) {
        return;
    }

    // Step 2: Bounded parallelism (cap to 2 threads on removable SD/USB)
    bool is_removable_media = false;
#ifdef _WIN32
    {
        std::wstring drv = Common::FS::ToU8String(dir_path).empty() ? std::wstring{} : std::filesystem::path(Common::FS::ToU8String(dir_path)).lexically_normal().native();
        if (drv.size() >= 2 && drv[1] == L':') {
            const std::wstring root_drv{drv[0], L':', L'\\', L'\0'};
            is_removable_media = (GetDriveTypeW(root_drv.c_str()) == DRIVE_REMOVABLE);
        }
    }
#endif
    const std::size_t hardware_threads = std::max(1u, std::thread::hardware_concurrency());
    const std::size_t max_scan_threads = is_removable_media ? std::size_t{2} : std::size_t{8};
    const std::size_t num_threads = std::min(max_scan_threads, std::max(std::size_t{2}, hardware_threads));
    const std::size_t actual_threads = std::min(num_threads, uncached_files.size());

    // S2-UI-01: Parse uncached containers once; defer heavy 15-70GB container registration until after emission
    constexpr u64 LARGE_SWITCH2_ARCHIVE_BYTES = 12ULL * 1024ULL * 1024ULL * 1024ULL;
    std::vector<ParsedContainer> parsed_containers(uncached_files.size());
    std::mutex deferred_ext_mutex;
    std::vector<std::size_t> post_emit_ext_indices;
    const bool register_ext = Settings::values.ext_content_from_game_dirs.GetValue();
    {
        std::atomic<std::size_t> next_pre{0};
        auto preparse_one = [&](std::size_t idx) {
            if (stop_requested) return;
            const auto& fi = uncached_files[idx];
            const auto ext = Common::ToLower(std::string(Common::FS::GetExtensionFromFilename(fi.physical_name)));
            const bool is_large_archive = fi.file_sz >= LARGE_SWITCH2_ARCHIVE_BYTES;
            if (ext == "nsp" || ext == "nsz" || ext == "xci" || ext == "xcz") {
                const auto file = vfs->OpenFile(fi.physical_name, FileSys::OpenMode::Read);
                parsed_containers[idx] = ParseContainerOnce(file, fi.physical_name);
                if (register_ext && parsed_containers[idx].nsp) {
                    if (is_large_archive) {
                        std::scoped_lock lk(deferred_ext_mutex);
                        post_emit_ext_indices.push_back(idx);
                    } else {
                        provider->AddEntriesFromNSP(parsed_containers[idx].nsp, true);
                    }
                }
            } else if (register_ext && ext == "nup") {
                if (is_large_archive) {
                    std::scoped_lock lk(deferred_ext_mutex);
                    post_emit_ext_indices.push_back(idx);
                } else {
                    const auto file = vfs->OpenFile(fi.physical_name, FileSys::OpenMode::Read);
                    if (file && file->GetSize() > 0) provider->AddEntriesFromContainer(file, true);
                }
            }
        };
        if (actual_threads <= 1) {
            for (std::size_t i = 0; i < uncached_files.size() && !stop_requested; ++i) preparse_one(i);
        } else {
            std::vector<std::thread> pre_workers;
            pre_workers.reserve(actual_threads);
            for (std::size_t t = 0; t < actual_threads; ++t) {
                pre_workers.emplace_back([&]() {
                    for (std::size_t i = next_pre.fetch_add(1); i < uncached_files.size() && !stop_requested; i = next_pre.fetch_add(1)) {
                        preparse_one(i);
                    }
                });
            }
            for (auto& th : pre_workers) if (th.joinable()) th.join();
        }
    }

    if (stop_requested) {
        return;
    }

    struct PendingUncachedEntry {
        std::string physical_name;
        CachedGameMetadata meta;
        std::vector<u8> icon;
        QList<QStandardItem*> entry;
    };

    std::mutex cache_mutex;
    std::vector<QList<QStandardItem*>> uncached_batch;
    std::atomic<std::size_t> next_file_idx{0};
    std::size_t next_emit_idx{0};
    std::map<std::size_t, std::vector<PendingUncachedEntry>> ready_results;

    auto process_file = [&](const std::size_t file_idx, const FoundFileInfo& file_info) {
        std::vector<PendingUncachedEntry> file_results;
        SCOPE_EXIT {
            std::scoped_lock cache_lock(cache_mutex);
            ready_results.emplace(file_idx, std::move(file_results));
            while (ready_results.contains(next_emit_idx)) {
                auto entries = std::move(ready_results[next_emit_idx]);
                ready_results.erase(next_emit_idx);
                ++next_emit_idx;
                for (auto& item : entries) {
                    metadata_cache[item.physical_name] = item.meta;
                    metadata_cache_dirty = true;
                    {
                        std::scoped_lock lk(s_mem_cache_mutex);
                        s_mem_cache[item.physical_name] = CachedGameEntry{item.meta, item.icon};
                    }
                    if (!item.meta.is_bootable) {
                        continue;
                    }
                    const std::string canon_path = GameListItemPath::NormalizeCanonicalPath(
                        QString::fromStdString(item.physical_name)).toStdString();
                    const std::string dedup_key = BuildGameListDedupKey(
                        item.meta.program_id, item.meta.file_type_string, item.physical_name,
                        item.meta.file_version);
                    const bool already_emitted = emitted_entries.contains(canon_path) ||
                                                 emitted_entries.contains(dedup_key);
                    emitted_entries.insert(canon_path);
                    emitted_entries.insert(dedup_key);

                    if (!already_emitted) {
                        if (!item.icon.empty()) {
                            SaveCachedCoverAtomic(cache_dir_base,
                                                  fmt::format("{:016X}", item.meta.program_id),
                                                  item.icon);
                        }
                        uncached_batch.push_back(std::move(item.entry));
                        if (uncached_batch.size() >= 32) {
                            RecordEvent([batch = std::move(uncached_batch), parent_dir](GameListModel* model) mutable {
                                for (auto& e : batch) model->AddEntry(e, parent_dir);
                                emit model->ShowList(true);
                            });
                            uncached_batch.clear();
                        }
                    } else {
                        qDeleteAll(item.entry);
                    }
                }
            }
        };

        if (stop_requested) {
            return;
        }

        try {
            const auto& pc = parsed_containers[file_idx];
            const bool use_preparsed = (pc.nsp != nullptr && !pc.nsp->IsExtractedType());
            FileSys::VirtualFile file = pc.file ? pc.file : vfs->OpenFile(file_info.physical_name, FileSys::OpenMode::Read);
            if (!file || file->GetSize() == 0) {
                return;
            }

            std::unique_ptr<Loader::AppLoader> loader =
                use_preparsed ? std::make_unique<ContainerMetaLoader>(system, pc, 0)
                              : Loader::GetLoader(system, file);
            if (!loader) { diagnostics.RecordScanFailurePath(file_info.physical_name); return; }

            const auto file_type = loader->GetFileType();
            if (file_type == Loader::FileType::Unknown || file_type == Loader::FileType::Error) { diagnostics.RecordScanFailurePath(file_info.physical_name); return; }

            u64 program_id = 0;
            loader->ReadProgramId(program_id);
            std::vector<u64> program_ids;
            loader->ReadProgramIds(program_ids);

            bool has_base_game = (program_id != 0 && (program_id & 0xFFF) == 0);
            if (!has_base_game) {
                for (const auto id : program_ids) {
                    if ((id & 0xFFF) == 0) {
                        has_base_game = true;
                        if (program_id == 0) program_id = id;
                        break;
                    }
                }
            }

            if (file_type == Loader::FileType::NSP || file_type == Loader::FileType::NSZ) {
                const bool bootable = use_preparsed ? IsBootableNspContainer(pc.nsp)
                                                    : Loader::IsBootableGameContainer(file, file_type);
                if (!bootable) {
                    has_base_game = false;
                }
            }

            if (!has_base_game && (file_type == Loader::FileType::XCI || file_type == Loader::FileType::XCZ)) {
                const std::string leaf_name = std::filesystem::path(file_info.physical_name).filename().string();
                static const std::regex base_id_pattern(R"((?:0400|0100)[0-9a-fA-F]{9}000)");
                u64 best_parsed_id = 0;
                for (std::sregex_iterator it(leaf_name.begin(), leaf_name.end(), base_id_pattern), end; it != end; ++it) {
                    try {
                        const u64 cand = std::stoull(it->str(), nullptr, 16);
                        if (cand != 0 && (best_parsed_id == 0 || Common::IsSwitch2TitleId(cand))) best_parsed_id = cand;
                    } catch (...) {}
                }
                if (best_parsed_id != 0) {
                    try {
                        const u64 parsed_id = best_parsed_id;
                        if (parsed_id != 0) {
                            program_id = parsed_id;
                            has_base_game = true;
                            auto specialized_loader =
                                use_preparsed ? std::make_unique<ContainerMetaLoader>(system, pc, program_id)
                                              : Loader::GetLoader(system, file, program_id);
                            if (specialized_loader) loader = std::move(specialized_loader);
                        }
                    } catch (const std::exception& e) {
                        LOG_DEBUG(Frontend, "Specialized loader fallback failed for {}: {}", file_info.physical_name, e.what());
                    } catch (...) {
                        LOG_DEBUG(Frontend, "Specialized loader fallback failed for {} (unknown exception)", file_info.physical_name);
                    }
                }
            }

            if (file_type == Loader::FileType::NCA && program_id != 0) {
                provider->AddEntry(FileSys::TitleType::Application,
                                   FileSys::GetCRTypeFromNCAType(FileSys::NCA{file}.GetType()),
                                   program_id, file);
            }

            if (!has_base_game) {
                diagnostics.RecordNonBootablePath(file_info.physical_name);
                PendingUncachedEntry non_bootable;
                non_bootable.physical_name = file_info.physical_name;
                non_bootable.meta.file_size = file_info.file_sz;
                non_bootable.meta.mtime = file_info.mtime_val;
                non_bootable.meta.is_bootable = false;
                file_results.push_back(std::move(non_bootable));
                return;
            }

            // S2-UI-12: Detect Switch 2 native or Switch 2 Edition upgrade sub-programs in container
            u8 container_sw2_flags = Common::PLATFORM_FLAG_NONE;
            if (loader->IsSwitch2ProgramCached().value_or(false)) {
                container_sw2_flags |= Common::PLATFORM_FLAG_NATIVE_SWITCH2;
            }
            for (const auto sub_id : program_ids) {
                if (Common::IsSwitch2TitleId(sub_id)) {
                    container_sw2_flags |= ((sub_id & 0xFFF) != 0)
                                               ? Common::PLATFORM_FLAG_SWITCH2_EDITION
                                               : Common::PLATFORM_FLAG_NATIVE_SWITCH2;
                }
            }
            const auto addEntry = [this, &file_info, &cache_dir_base, &file_results, &program_ids, container_sw2_flags](
                                      Loader::AppLoader& app_loader, const u64 id) {
                if (id == 0 || (id & 0xFFF) != 0) return;
                u8 pflags = container_sw2_flags;
                if (Common::IsSwitch2TitleId(id) || app_loader.IsSwitch2ProgramCached().value_or(false)) {
                    pflags |= Common::PLATFORM_FLAG_NATIVE_SWITCH2;
                }
                for (const auto sub_id : program_ids) {
                    if (Common::IsSwitch2UpgradeAddOnId(id, sub_id)) pflags |= Common::PLATFORM_FLAG_SWITCH2_EDITION;
                }
                const bool defer_heavy = (file_info.file_sz >= LARGE_SWITCH2_ARCHIVE_BYTES) &&
                                         Common::IsSwitch2PlatformFlags(pflags);
                const FileSys::PatchManager patch{id, system.GetFileSystemController(), system.GetContentProvider()};
                std::vector<u8> icon;
                [[maybe_unused]] const auto res1 = app_loader.ReadIcon(icon);
                std::string name = " ";
                [[maybe_unused]] const auto res3 = app_loader.ReadTitle(name);

                if ((icon.empty() || name.empty() || name == " ") && !defer_heavy) {
                    const auto control = patch.GetControlMetadata();
                    if (icon.empty() && control.second != nullptr) icon = control.second->ReadAllBytes();
                    if ((name.empty() || name == " ") && control.first != nullptr) name = control.first->GetApplicationName();
                }
                if (name.empty() || name == " ") {
                    if (const auto opt_entry = TitleDB::TitleDatabase::Instance().Lookup(id); opt_entry && !opt_entry->name.empty()) {
                        name = opt_entry->name;
                    } else if (const auto stem = std::filesystem::path(file_info.physical_name).stem().string(); !stem.empty()) {
                        name = stem;
                    }
                }
                if (icon.empty()) {
                    const auto icon_file_path = Common::FS::PathToUTF8String(cache_dir_base / fmt::format("{:016X}.jpeg", id));
                    std::scoped_lock lk(s_icon_cache_mutex);
                    if (QFile ifile(QString::fromStdString(icon_file_path)); ifile.open(QFile::ReadOnly)) {
                        const auto qdata = ifile.readAll();
                        icon.assign(qdata.begin(), qdata.end());
                    }
                }

                QString file_type_str, pv_str, fv_str, addons_str;
                auto entry = MakeGameListEntry(file_info.physical_name, name, file_info.file_sz, icon,
                                               app_loader, id, play_time_manager, patch,
                                               &file_type_str, &pv_str, &fv_str, &addons_str, pflags, defer_heavy);
                file_results.push_back(PendingUncachedEntry{
                    file_info.physical_name,
                    CachedGameMetadata{file_info.file_sz, file_info.mtime_val, id, std::move(name),
                                       file_type_str.toStdString(), pv_str.toStdString(),
                                       fv_str.toStdString(), addons_str.toStdString(), true, pflags},
                    std::move(icon), std::move(entry)});
            };

            if (program_ids.size() > 1 &&
                (file_type == Loader::FileType::XCI || file_type == Loader::FileType::XCZ ||
                 file_type == Loader::FileType::NSP || file_type == Loader::FileType::NSZ)) {
                for (const auto id : program_ids) {
                    if (stop_requested || (id & 0xFFF) != 0) continue;
                    auto sub_loader = use_preparsed
                                          ? std::make_unique<ContainerMetaLoader>(system, pc, id)
                                          : Loader::GetLoader(system, file, id);
                    if (sub_loader) addEntry(*sub_loader, id);
                }
            } else if (!stop_requested && program_id != 0 && (program_id & 0xFFF) == 0) {
                addEntry(*loader, program_id);
            }
        } catch (const std::exception& e) {
            LOG_WARNING(Frontend, "Exception while scanning file {}: {}", file_info.physical_name, e.what());
        } catch (...) {
            LOG_WARNING(Frontend, "Unknown exception while scanning file {}", file_info.physical_name);
        }
    };

    if (actual_threads <= 1) {
        for (std::size_t idx = 0; idx < uncached_files.size() && !stop_requested; ++idx) {
            process_file(idx, uncached_files[idx]);
        }
    } else {
        std::vector<std::thread> workers;
        workers.reserve(actual_threads);
        for (std::size_t t = 0; t < actual_threads; ++t) {
            workers.emplace_back([&]() {
                while (!stop_requested) {
                    const std::size_t idx = next_file_idx.fetch_add(1);
                    if (idx >= uncached_files.size()) break;
                    process_file(idx, uncached_files[idx]);
                }
            });
        }
        for (auto& th : workers) if (th.joinable()) th.join();
    }

    {
        std::scoped_lock cache_lock(cache_mutex);
        if (!uncached_batch.empty()) {
            RecordEvent([batch = std::move(uncached_batch), parent_dir](GameListModel* model) mutable {
                for (auto& e : batch) model->AddEntry(e, parent_dir);
                emit model->ShowList(true);
            });
            uncached_batch.clear();
        }
    }
    // S2-UI-01: Register deferred 15-70GB external content AFTER initial list emission
    for (const std::size_t idx : post_emit_ext_indices) {
        if (stop_requested) break;
        if (parsed_containers[idx].nsp) {
            provider->AddEntriesFromNSP(parsed_containers[idx].nsp, true);
        } else if (const auto file = vfs->OpenFile(uncached_files[idx].physical_name, FileSys::OpenMode::Read);
                   file && file->GetSize() > 0) {
            provider->AddEntriesFromContainer(file, true);
        }
    }
}

void GameListWorker::run() {
    const auto start_time = std::chrono::steady_clock::now();
    try {
        watch_list.clear();
        rom_snapshot.clear(); diagnostics.Reset(GameDirDiagnosticsCollector::CountConfiguredDirs(game_dirs), GameDirDiagnosticsCollector::DetectProdKeys());
        static std::mutex s_factories_mutex;
        if (vfs && !system.IsPoweredOn()) {
            std::scoped_lock lk(s_factories_mutex);
            if (!system.IsPoweredOn() &&
                (refresh_factories || system.GetFileSystemController().GetSystemNANDContents() == nullptr)) {
                system.GetFileSystemController().CreateFactories(*vfs, refresh_factories);
            }
        }
        provider->ClearAllEntries();
        LoadMetadataCache();

        const auto DirEntryReady = [&](GameListDir* game_list_dir) {
            RecordEvent([=](GameListModel* model) { model->AddDirEntry(game_list_dir); });
        };

        std::unordered_set<std::string> seen_scan_dirs;
        for (UISettings::GameDir& game_dir : game_dirs) {
            if (stop_requested) {
                break;
            }

            GameListDir* game_list_dir;
            bool scan = false;

            if (game_dir.path.empty()) {
                continue;
            }

            if (game_dir.path == std::string("SDMC")) {
                if (!seen_scan_dirs.insert("SDMC").second) continue;
                game_list_dir = new GameListDir(game_dir, GameListItemType::SdmcDir);
            } else if (game_dir.path == std::string("UserNAND")) {
                if (!seen_scan_dirs.insert("UserNAND").second) continue;
                game_list_dir = new GameListDir(game_dir, GameListItemType::UserNandDir);
            } else if (game_dir.path == std::string("SysNAND")) {
                if (!seen_scan_dirs.insert("SysNAND").second) continue;
                game_list_dir = new GameListDir(game_dir, GameListItemType::SysNandDir);
            } else {
                const QString qpath = QString::fromStdString(game_dir.path);
                if (!QDir(qpath).exists()) {
                    continue;
                }
                const std::string norm_dir = GameListItemPath::NormalizeCanonicalPath(qpath).toStdString();
                if (!seen_scan_dirs.insert(norm_dir).second) {
                    continue;
                }
                if (watch_list.size() < 64 && !GameListDirUtil::IsInternalEmulatorPath(qpath)) {
                    watch_list.append(qpath);
                }

                game_list_dir = new GameListDir(game_dir);
                scan = true;
            }

            DirEntryReady(game_list_dir);
            if (scan) {
                ScanDirectory(game_dir.path, game_dir.deep_scan, game_list_dir);
            } else {
                AddTitlesToGameList(game_list_dir);
            }
        }

        if (metadata_cache_dirty) {
            SaveMetadataCache();
        }

        std::sort(rom_snapshot.begin(), rom_snapshot.end(),
                  [](const GameListDirUtil::RomSnapshotEntry& a, const GameListDirUtil::RomSnapshotEntry& b) {
                      return a.canonical_path < b.canonical_path;
                  });
        rom_snapshot.erase(
            std::unique(rom_snapshot.begin(), rom_snapshot.end(),
                        [](const GameListDirUtil::RomSnapshotEntry& a, const GameListDirUtil::RomSnapshotEntry& b) {
                            return a.canonical_path == b.canonical_path;
                        }),
            rom_snapshot.end());

        const auto end_time = std::chrono::steady_clock::now();
        const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(end_time - start_time).count();
        LOG_INFO(Frontend, "GameList populated {} entries across {} dirs in {} ms", emitted_entries.size(), game_dirs.size(), elapsed_ms);
    } catch (const std::exception& e) {
        LOG_ERROR(Frontend, "GameListWorker exception: {}", e.what());
    } catch (...) {
        LOG_ERROR(Frontend, "GameListWorker unknown exception");
    }

    const bool completed = !stop_requested.load();
    RecordEvent([this, snap = std::move(rom_snapshot), diag = diagnostics.Snapshot(), completed](GameListModel* model) mutable {
        model->DonePopulating(watch_list, std::move(snap), completed, std::move(diag));
    });
    processing_completed.Set();
}
