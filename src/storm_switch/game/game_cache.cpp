// SPDX-FileCopyrightText: 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/game/game_cache.h"

#include <algorithm>
#include <cmath>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QMetaObject>
#include <QPixmapCache>
#include <QPointer>
#include <QThread>

#include <fmt/format.h>

#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "qt_common/game_list/game_list_p.h"

GameCoverLoader& GameCoverLoader::Instance() {
    static GameCoverLoader s_instance;
    return s_instance;
}

GameCoverLoader::GameCoverLoader() {
    if (QCoreApplication::instance()) {
        moveToThread(QCoreApplication::instance()->thread());
    }
    m_pool.setMaxThreadCount(std::clamp(QThread::idealThreadCount() / 2, 2, 4));
    // Increase QPixmapCache limit to 128 MB for HiDPI grid covers without eviction thrashing
    if (QPixmapCache::cacheLimit() < 128 * 1024) {
        QPixmapCache::setCacheLimit(128 * 1024);
    }
}

GameCoverLoader::~GameCoverLoader() {
    m_pool.clear();
    m_pool.waitForDone();
    Clear();
}

QString GameCoverLoader::MakeCacheKey(u64 program_id, int target_px) {
    return QStringLiteral("storm_cover_%1_%2").arg(program_id, 16, 16, QLatin1Char('0')).arg(target_px);
}

bool GameCoverLoader::TryGetCover(u64 program_id, int target_px, QPixmap* out_pixmap) const {
    if (program_id == 0) {
        return false;
    }
    const QString key = MakeCacheKey(program_id, target_px);
    return QPixmapCache::find(key, out_pixmap);
}

void GameCoverLoader::InvalidateRequests() {
    m_generation.fetch_add(1, std::memory_order_acq_rel);
    m_pool.clear();
    std::scoped_lock lock(m_mutex);
    m_pending_requests.clear();
}

void GameCoverLoader::Clear() {
    InvalidateRequests();
    {
        std::scoped_lock lock(m_mutex);
        m_missing_covers.clear();
    }
    QPixmapCache::clear();
}

void GameCoverLoader::RequestCover(u64 program_id, const QString& icon_path, int size,
                                   const QPersistentModelIndex& index, QAbstractItemModel* model,
                                   qreal dpr) {
    if (program_id == 0 || !model || !index.isValid()) {
        return;
    }

    const qreal safe_dpr = std::max<qreal>(1.0, dpr);
    const int target_px = std::max(64, static_cast<int>(std::round(size * safe_dpr)));
    const QString cache_key = MakeCacheKey(program_id, target_px);
    QPixmap existing;
    if (QPixmapCache::find(cache_key, &existing)) {
        const QPixmap current = index.data(GameListItemPath::ScaledPixmapRole).value<QPixmap>();
        if (current.isNull() || current.cacheKey() != existing.cacheKey()) {
            QPointer<QAbstractItemModel> safe_model(model);
            QMetaObject::invokeMethod(
                this,
                [safe_model, index, existing]() {
                    if (safe_model && index.isValid()) {
                        safe_model->setData(index, existing, GameListItemPath::ScaledPixmapRole);
                    }
                },
                Qt::QueuedConnection);
        }
        return;
    }

    const CoverRequestKey req_key{program_id, target_px};
    const u64 req_gen = m_generation.load(std::memory_order_acquire);
    QPointer<QAbstractItemModel> safe_model(model);
    {
        std::scoped_lock lock(m_mutex);
        if (m_missing_covers.contains(req_key)) {
            return; // Already known missing
        }
        if (auto it = m_pending_requests.find(req_key); it != m_pending_requests.end()) {
            it->second.push_back(PendingTarget{index, safe_model});
            return; // Already loading asynchronously; target will be notified on completion
        }
        m_pending_requests.emplace(req_key, std::vector<PendingTarget>{PendingTarget{index, safe_model}});
    }

    m_pool.start([this, program_id, icon_path, target_px, safe_dpr, req_key, req_gen,
                  cache_key]() {
        QImage loaded_image;

        // 1. Check pre-scaled thumbnail in icons/ directory
        const auto cache_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "game_list";
        const auto pre_thumb = cache_dir / "icons" / fmt::format("{:016X}.png", program_id);
        const auto legacy_jpeg = cache_dir / fmt::format("{:016X}.jpeg", program_id);

        const QString pre_thumb_str = QString::fromStdString(Common::FS::PathToUTF8String(pre_thumb));
        const QString legacy_jpeg_str = QString::fromStdString(Common::FS::PathToUTF8String(legacy_jpeg));

        if (QFile::exists(pre_thumb_str)) {
            QImageReader reader(pre_thumb_str);
            loaded_image = reader.read();
            // If existing PNG is smaller than 256x256, reload full-res from JPEG or icon_path
            if (!loaded_image.isNull() && loaded_image.width() < 256) {
                if (QFile::exists(legacy_jpeg_str)) {
                    QImageReader jr(legacy_jpeg_str);
                    QImage ji = jr.read();
                    if (!ji.isNull() && ji.width() >= 256) {
                        loaded_image = ji;
                        void(Common::FS::CreateParentDirs(pre_thumb));
                        loaded_image.save(pre_thumb_str, "PNG", 95);
                    }
                } else if (!icon_path.isEmpty() && QFile::exists(icon_path)) {
                    QImageReader ir(icon_path);
                    QImage ii = ir.read();
                    if (!ii.isNull() && ii.width() >= 256) {
                        loaded_image = ii;
                        void(Common::FS::CreateParentDirs(pre_thumb));
                        loaded_image.save(pre_thumb_str, "PNG", 95);
                    }
                }
            }
        } else if (!icon_path.isEmpty() && QFile::exists(icon_path)) {
            QImageReader reader(icon_path);
            loaded_image = reader.read();
            if (!loaded_image.isNull()) {
                QImage save_img = (loaded_image.width() >= 256) ? loaded_image.scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation) : loaded_image;
                void(Common::FS::CreateParentDirs(pre_thumb));
                save_img.save(pre_thumb_str, "PNG", 95);
            }
        } else if (QFile::exists(legacy_jpeg_str)) {
            QImageReader reader(legacy_jpeg_str);
            loaded_image = reader.read();
            if (!loaded_image.isNull()) {
                QImage save_img = (loaded_image.width() >= 256) ? loaded_image.scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation) : loaded_image;
                void(Common::FS::CreateParentDirs(pre_thumb));
                save_img.save(pre_thumb_str, "PNG", 95);
            }
        }

        if (!loaded_image.isNull()) {
            if (loaded_image.width() != target_px || loaded_image.height() != target_px) {
                loaded_image = loaded_image.scaled(target_px, target_px, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            }
        }

        // Marshal QImage back to the GUI thread; QPixmap conversion MUST happen on GUI thread only.
        QMetaObject::invokeMethod(this, [this, req_key, req_gen, cache_key, safe_dpr,
                                         decoded_image = std::move(loaded_image)]() {
            const bool is_stale = (req_gen != m_generation.load(std::memory_order_acquire));
            std::vector<PendingTarget> waiters;
            {
                std::scoped_lock lock(m_mutex);
                if (auto it = m_pending_requests.find(req_key); it != m_pending_requests.end()) {
                    waiters = std::move(it->second);
                    m_pending_requests.erase(it);
                }
                if (!is_stale && decoded_image.isNull()) {
                    m_missing_covers.insert(req_key);
                }
            }

            if (is_stale || decoded_image.isNull()) {
                return;
            }

            QPixmap pixmap = QPixmap::fromImage(decoded_image);
            if (!pixmap.isNull()) {
                pixmap.setDevicePixelRatio(safe_dpr);
                QPixmapCache::insert(cache_key, pixmap);
                for (const auto& target : waiters) {
                    if (target.model && target.index.isValid()) {
                        target.model->setData(target.index, pixmap,
                                              GameListItemPath::ScaledPixmapRole);
                    }
                }
            }
        }, Qt::QueuedConnection);
    });
}
