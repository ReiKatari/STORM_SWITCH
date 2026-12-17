// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <mutex>
#include <tuple>
#include <vector>
#include <QMap>
#include <QObject>
#include <QString>
#include "common/common_types.h"
#include "common/polyfill_thread.h"

class StormCatalogCache : public QObject {
    Q_OBJECT
public:
    static StormCatalogCache& Instance();
    static void ShutdownIfCreated();

    void LoadCache();
    void SaveCache(const QByteArray& json_data);
    void ClearCache();
    QByteArray GetRawCacheData() const;

    bool HasUpdate(u64 title_id, const QString& installed_ver) const;
    QString GetLatestVersion(u64 title_id) const;
    u64 GetSwitch2UpgradeId(u64 sw1_title_id) const;
    u64 GetSwitch1BaseId(u64 sw2_title_id) const;

    static int CompareVersions(const QString& v1, const QString& v2);

signals:
    void CacheLoaded();

private:
    StormCatalogCache();
    ~StormCatalogCache() override;
    QString GetCacheFilePath() const;
    void LoadCacheWithStop(std::stop_token stoken);
    void ParseCatalogJson(const QByteArray& data, std::stop_token stoken = {});

    mutable std::mutex m_mutex;
    QMap<u64, QString> m_latest_versions;
    QMap<u64, u64> m_sw1_to_sw2_upgrade;
    QMap<u64, u64> m_sw2_to_sw1_base;
    std::atomic<bool> m_loaded{false};
    std::atomic<bool> m_loading{false};
    std::atomic<bool> m_shutting_down{false};
    std::jthread m_load_thread;
};
