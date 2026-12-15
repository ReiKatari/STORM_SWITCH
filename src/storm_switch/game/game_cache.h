// SPDX-FileCopyrightText: 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <QImage>
#include <QObject>
#include <QPersistentModelIndex>
#include <QPixmap>
#include <QPointer>
#include <QStandardItemModel>
#include <QString>
#include <QThreadPool>

#include "common/common_types.h"

/**
 * Asynchronous, non-blocking cover / thumbnail loader with QPixmapCache integration.
 * Ensures that loading or decoding covers NEVER blocks the Qt UI main thread.
 */
class GameCoverLoader : public QObject {
    Q_OBJECT

public:
    static GameCoverLoader& Instance();

    /// Request asynchronous background loading and caching of game cover
    void RequestCover(u64 program_id, const QString& icon_path, int size,
                      const QPersistentModelIndex& index, QAbstractItemModel* model,
                      qreal dpr = 1.0);

    /// Get cover from memory cache if available (0 ms)
    bool TryGetCover(u64 program_id, int target_px, QPixmap* out_pixmap) const;

    /// Cancel pending requests (e.g., on view switch or repopulate) without purging QPixmapCache
    void InvalidateRequests();

    /// Clear all pending requests and memory caches
    void Clear();

private:
    struct CoverRequestKey {
        u64 program_id{0};
        int target_px{0};
        bool operator==(const CoverRequestKey&) const = default;
    };

    struct CoverRequestKeyHash {
        std::size_t operator()(const CoverRequestKey& k) const noexcept {
            return std::hash<u64>{}(k.program_id) ^
                   (std::hash<int>{}(k.target_px) * 0x9e3779b97f4a7c15ULL);
        }
    };

    struct PendingTarget {
        QPersistentModelIndex index;
        QPointer<QAbstractItemModel> model;
    };

    GameCoverLoader();
    ~GameCoverLoader() override;

    static QString MakeCacheKey(u64 program_id, int size);

    mutable std::mutex m_mutex;
    std::atomic<u64> m_generation{0};
    std::unordered_map<CoverRequestKey, std::vector<PendingTarget>, CoverRequestKeyHash>
        m_pending_requests;
    std::unordered_set<CoverRequestKey, CoverRequestKeyHash> m_missing_covers;
    QThreadPool m_pool;
};
