// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include <QByteArray>

#include "common/common_types.h"
#include "qt_common/game_list/worker.h"

/// Zero-dependency crash-safe binary catalog index (WAL + CRC32) and compact WebP icon cache
/// for sub-200ms incremental library startup across 500+ games on HDD/microSD.
class LibraryIndexDb {
public:
    using EntryMap = std::unordered_map<std::string, GameListWorker::CachedGameMetadata>;

    [[nodiscard]] static bool LoadAll(EntryMap& out_entries);
    static bool SaveAll(const EntryMap& entries);

    /// Performs parallel stat checks across `paths` to return only files missing or modified.
    [[nodiscard]] static std::vector<std::string> FilterModifiedPaths(
        const std::vector<std::string>& paths, const EntryMap& index);

    [[nodiscard]] static QByteArray LoadIconWebP(u64 title_id);
    static bool SaveIconWebP(u64 title_id, const QByteArray& raw_icon_bytes);
};
