// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "common/nx2_title_id.h"
#include "storm_switch/storm_catalog_cache.h"
#include <algorithm>
#include <thread>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>
#include "common/fs/fs.h"
#include "common/fs/path_util.h"

namespace {
constexpr int kCatalogCacheSchemaVersion = 2;
std::atomic<StormCatalogCache*> s_catalog_cache_instance{nullptr};

QString SchemaFilePathFor(const QString& cache_path) {
    return cache_path + QStringLiteral(".schema");
}

bool IsCacheSchemaCurrent(const QString& cache_path) {
    QFile sf(SchemaFilePathFor(cache_path));
    if (!sf.exists() || !sf.open(QIODevice::ReadOnly)) {
        return false;
    }
    bool ok = false;
    const int ver = QString::fromUtf8(sf.readAll()).trimmed().toInt(&ok);
    return ok && ver == kCatalogCacheSchemaVersion;
}
} // namespace

StormCatalogCache& StormCatalogCache::Instance() {
    static StormCatalogCache instance;
    return instance;
}

void StormCatalogCache::ShutdownIfCreated() {
    if (auto* inst = s_catalog_cache_instance.load(std::memory_order_acquire)) {
        inst->m_shutting_down.store(true, std::memory_order_release);
        if (inst->m_load_thread.joinable()) {
            inst->m_load_thread.request_stop();
            inst->m_load_thread.join();
        }
    }
}

StormCatalogCache::StormCatalogCache() : QObject(nullptr) {
    s_catalog_cache_instance.store(this, std::memory_order_release);
    // A-13: owned jthread with stop_token instead of detached std::thread holding `this`.
    m_load_thread = std::jthread([this](std::stop_token stoken) { LoadCacheWithStop(stoken); });
}

StormCatalogCache::~StormCatalogCache() {
    m_shutting_down.store(true, std::memory_order_release);
    if (m_load_thread.joinable()) {
        m_load_thread.request_stop();
        m_load_thread.join();
    }
    StormCatalogCache* expected = this;
    s_catalog_cache_instance.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel);
}

QString StormCatalogCache::GetCacheFilePath() const {
    const auto cache_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir);
    const QString cache_dir_q = QString::fromStdString(Common::FS::PathToUTF8String(cache_dir));
    return QDir(cache_dir_q).filePath(QStringLiteral("storm_games_world_catalog.json"));
}

void StormCatalogCache::LoadCache() {
    LoadCacheWithStop({});
}

void StormCatalogCache::LoadCacheWithStop(std::stop_token stoken) {
    if (stoken.stop_requested() || m_shutting_down.load(std::memory_order_acquire)) {
        return;
    }
    bool expected = false;
    if (!m_loading.compare_exchange_strong(expected, true)) {
        return;
    }
    const QString path = GetCacheFilePath();
    if (!QFile::exists(path)) {
        m_loading = false;
        return;
    }
    if (!IsCacheSchemaCurrent(path)) {
        QFile::remove(path);
        QFile::remove(SchemaFilePathFor(path));
        m_loading = false;
        return;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        m_loading = false;
        return;
    }
    const QByteArray data = file.readAll();
    file.close();
    const QJsonDocument check_doc = QJsonDocument::fromJson(data);
    if (!check_doc.isArray()) {
        QFile::remove(path);
        QFile::remove(SchemaFilePathFor(path));
        m_loading = false;
        return;
    }
    if (stoken.stop_requested() || m_shutting_down.load(std::memory_order_acquire)) {
        m_loading = false;
        return;
    }
    ParseCatalogJson(data, stoken);
    if (stoken.stop_requested() || m_shutting_down.load(std::memory_order_acquire)) {
        m_loading = false;
        return;
    }
    m_loaded = true;
    m_loading = false;
    emit CacheLoaded();
}

void StormCatalogCache::SaveCache(const QByteArray& json_data) {
    if (m_shutting_down.load(std::memory_order_acquire)) {
        return;
    }
    const QString path = GetCacheFilePath();
    QFileInfo fi(path);
    QDir().mkpath(fi.absolutePath());

    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(json_data);
        if (file.commit()) {
            QSaveFile sf(SchemaFilePathFor(path));
            if (sf.open(QIODevice::WriteOnly)) {
                sf.write(QByteArray::number(kCatalogCacheSchemaVersion));
                sf.commit();
            }
        }
    }
    ParseCatalogJson(json_data);
    m_loaded = true;
    if (!m_shutting_down.load(std::memory_order_acquire)) {
        emit CacheLoaded();
    }
}

void StormCatalogCache::ClearCache() {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_latest_versions.clear();
    }
    m_loaded = false;
    const QString path = GetCacheFilePath();
    if (QFile::exists(path)) {
        QFile::remove(path);
    }
    const QString schema_path = SchemaFilePathFor(path);
    if (QFile::exists(schema_path)) {
        QFile::remove(schema_path);
    }
}

QByteArray StormCatalogCache::GetRawCacheData() const {
    const QString path = GetCacheFilePath();
    if (!QFile::exists(path) || !IsCacheSchemaCurrent(path)) {
        QFile::remove(path);
        QFile::remove(SchemaFilePathFor(path));
        return QByteArray();
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return QByteArray();
    }
    const QByteArray data = file.readAll();
    file.close();
    if (!QJsonDocument::fromJson(data).isArray()) {
        QFile::remove(path);
        QFile::remove(SchemaFilePathFor(path));
        return QByteArray();
    }
    return data;
}

void StormCatalogCache::ParseCatalogJson(const QByteArray& data, std::stop_token stoken) {
    const QJsonDocument doc = QJsonDocument::fromJson(data);
    if (!doc.isArray()) {
        return;
    }

    QMap<u64, QString> temp_versions;
    QMap<u64, u64> sw1_by_low_bits;
    QMap<u64, u64> sw2_by_low_bits;
    QMap<u64, u64> temp_sw1_to_sw2;
    QMap<u64, u64> temp_sw2_to_sw1;
    const QJsonArray arr = doc.array();

    auto parse_bool_val = [](const QJsonValue bitand v) -> bool {
        if (v.isBool()) return v.toBool();
        if (v.isDouble()) return v.toInt() > 0;
        if (v.isString()) {
            const QString s = v.toString().trimmed().toLower();
            return s == QStringLiteral("true") or s == QStringLiteral("1") or s == QStringLiteral("yes");
        }
        return false;
    };

    for (const auto bitand val : arr) {
        if (stoken.stop_requested() || m_shutting_down.load(std::memory_order_acquire)) {
            return;
        }
        if (!val.isObject()) continue;
        const QJsonObject obj = val.toObject();

        const QString platform = obj[QStringLiteral("platformName")].toString().trimmed();
        const QString platform_type = obj[QStringLiteral("platformTypeName")].toString().trimmed();
        const bool file_exists = obj.contains(QStringLiteral("fileExists")) ? parse_bool_val(obj[QStringLiteral("fileExists")]) : true;
        const bool has_file = obj.contains(QStringLiteral("hasFile")) ? parse_bool_val(obj[QStringLiteral("hasFile")]) : true;
        const QString size_str = obj[QStringLiteral("size")].toString().trimmed();

        const bool size_valid = size_str.isEmpty() ||
                                (!size_str.isEmpty() &&
                                 size_str != QStringLiteral("-") &&
                                 size_str != QStringLiteral("null") &&
                                 size_str != QStringLiteral("0") &&
                                 size_str != QStringLiteral("0 B") &&
                                 size_str != QStringLiteral("0,00 B") &&
                                 size_str != QStringLiteral("0.00 B") &&
                                 size_str != QStringLiteral("0,00 MB") &&
                                 size_str != QStringLiteral("0.00 MB") &&
                                 !size_str.startsWith(QStringLiteral("0 B")) &&
                                 !size_str.startsWith(QStringLiteral("0.00")) &&
                                 !size_str.startsWith(QStringLiteral("0,00")));

        bool has_positive_bytes = true;
        if (obj.contains(QStringLiteral("fileSizeBytes")) && !obj[QStringLiteral("fileSizeBytes")].isNull()) {
            has_positive_bytes = (obj[QStringLiteral("fileSizeBytes")].toVariant().toLongLong() > 0);
        }

        const bool platform_ok = platform.isEmpty() ||
            platform.compare(QStringLiteral("Nintendo Switch"), Qt::CaseInsensitive) == 0 ||
            platform.compare(QStringLiteral("Nintendo Switch 2"), Qt::CaseInsensitive) == 0;
        const bool platform_type_ok = platform_type.isEmpty() || platform_type.compare(QStringLiteral("CONSOLES"), Qt::CaseInsensitive) == 0;

        if (platform_ok && platform_type_ok &&
            file_exists && has_file &&
            size_valid && has_positive_bytes) {

            const QString serial_id = obj[QStringLiteral("serialId")].toString().trimmed();
            const QString ver = obj[QStringLiteral("version")].toString().trimmed();

            if (!serial_id.isEmpty() && !ver.isEmpty()) {
                bool ok = false;
                const u64 tid = serial_id.toULongLong(&ok, 16);
                if (ok && tid != 0) {
                    const u64 base_tid = Common::GetBaseProgramId(tid);
                    const u64 update_masked = (tid & ~0x800ULL);
                    for (const u64 key_tid : {base_tid, update_masked, tid}) {
                        if (!temp_versions.contains(key_tid) ||
                            CompareVersions(ver, temp_versions[key_tid]) > 0) {
                            temp_versions[key_tid] = ver;
                        }
                    }
                    const u64 low_bits = base_tid & 0x0000FFFFFFFFE000ULL;
                    if (low_bits != 0ULL) {
                        if (Common::IsSwitch2TitleId(base_tid)) {
                            sw2_by_low_bits[low_bits] = base_tid;
                        } else if ((base_tid >> 48) == 0x0100ULL) {
                            sw1_by_low_bits[low_bits] = base_tid;
                        }
                    }
                    const QString upgrade_str = obj[QStringLiteral("switch2UpgradeId")].toString().trimmed();
                    if (!upgrade_str.isEmpty()) {
                        bool uok = false;
                        const u64 upg_tid = upgrade_str.toULongLong(&uok, 16);
                        if (uok && upg_tid != 0 && Common::IsSwitch2TitleId(upg_tid)) {
                            const u64 upg_base = Common::GetBaseProgramId(upg_tid);
                            temp_sw1_to_sw2[base_tid] = upg_base;
                            temp_sw2_to_sw1[upg_base] = base_tid;
                        }
                    }
                }
            }
        }
    }
    for (auto it = sw1_by_low_bits.constBegin(); it != sw1_by_low_bits.constEnd(); ++it) {
        auto sw2_it = sw2_by_low_bits.constFind(it.key());
        if (sw2_it != sw2_by_low_bits.constEnd()) {
            temp_sw1_to_sw2.insert(it.value(), sw2_it.value());
            temp_sw2_to_sw1.insert(sw2_it.value(), it.value());
        }
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    m_latest_versions = std::move(temp_versions);
    m_sw1_to_sw2_upgrade = std::move(temp_sw1_to_sw2);
    m_sw2_to_sw1_base = std::move(temp_sw2_to_sw1);
}

bool StormCatalogCache::HasUpdate(u64 title_id, const QString& installed_ver) const {
    if (title_id == 0 || installed_ver.trimmed().isEmpty()) {
        return false;
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    QString catalog_ver;
    if (m_latest_versions.contains(title_id)) {
        catalog_ver = m_latest_versions.value(title_id);
    } else {
        const u64 base_tid = (title_id & ~0x800ULL);
        if (m_latest_versions.contains(base_tid)) {
            catalog_ver = m_latest_versions.value(base_tid);
        }
    }

    if (catalog_ver.isEmpty()) {
        return false;
    }

    return CompareVersions(catalog_ver, installed_ver) > 0;
}

QString StormCatalogCache::GetLatestVersion(u64 title_id) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_latest_versions.contains(title_id)) {
        return m_latest_versions.value(title_id);
    }
    const u64 upd_tid = (title_id & ~0x800ULL);
    if (m_latest_versions.contains(upd_tid)) {
        return m_latest_versions.value(upd_tid);
    }
    return m_latest_versions.value(Common::GetBaseProgramId(title_id), QString());
}

u64 StormCatalogCache::GetSwitch2UpgradeId(u64 sw1_title_id) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_sw1_to_sw2_upgrade.value(Common::GetBaseProgramId(sw1_title_id), 0ULL);
}

u64 StormCatalogCache::GetSwitch1BaseId(u64 sw2_title_id) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_sw2_to_sw1_base.value(Common::GetBaseProgramId(sw2_title_id), 0ULL);
}

static std::vector<int> ParseSemanticNumbers(const QString& v) {
    QString clean = v.trimmed();
    if (clean.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
        clean.remove(0, 1);
    }
    const auto paren_idx = clean.indexOf(QLatin1Char('('));
    if (paren_idx > 0) clean = clean.left(paren_idx).trimmed();
    const auto bracket_idx = clean.indexOf(QLatin1Char('['));
    if (bracket_idx > 0) clean = clean.left(bracket_idx).trimmed();

    const QStringList parts = clean.split(QLatin1Char('.'));
    std::vector<int> nums;
    for (const auto& p : parts) {
        bool ok = false;
        int n = p.toInt(&ok);
        if (ok) {
            nums.push_back(n);
        }
    }
    return nums;
}

int StormCatalogCache::CompareVersions(const QString& v1, const QString& v2) {
    if (v1.trimmed().compare(v2.trimmed(), Qt::CaseInsensitive) == 0) {
        return 0;
    }

    const auto nums1 = ParseSemanticNumbers(v1);
    const auto nums2 = ParseSemanticNumbers(v2);

    if (!nums1.empty() && !nums2.empty()) {
        if (nums1.size() == 1 && nums1[0] > 1000 && nums2.size() > 1) {
            const int b2 = (nums2.size() >= 3) ? ((std::max)(0, nums2[0] - 1) * 655360 + nums2[1] * 65536 + nums2[2] * 65536) : ((std::max)(0, nums2[0] - 1) * 655360 + nums2[1] * 65536);
            if (nums1[0] > b2) return 1;
            if (nums1[0] < b2) return -1;
            return 0;
        }
        if (nums2.size() == 1 && nums2[0] > 1000 && nums1.size() > 1) {
            const int b1 = (nums1.size() >= 3) ? ((std::max)(0, nums1[0] - 1) * 655360 + nums1[1] * 65536 + nums1[2] * 65536) : ((std::max)(0, nums1[0] - 1) * 655360 + nums1[1] * 65536);
            if (b1 > nums2[0]) return 1;
            if (b1 < nums2[0]) return -1;
            return 0;
        }

        const size_t max_len = std::max(nums1.size(), nums2.size());
        for (size_t i = 0; i < max_len; ++i) {
            const int n1 = (i < nums1.size()) ? nums1[i] : 0;
            const int n2 = (i < nums2.size()) ? nums2[i] : 0;
            if (n1 > n2) return 1;
            if (n1 < n2) return -1;
        }
        return 0;
    }

    return v1.compare(v2, Qt::CaseInsensitive);
}
