// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QStandardItem>
#include <QStringList>

#include "qt_common/game_list/game_list_p.h"

namespace Yuzu {

enum class PlatformFilter : int {
    All = 0,
    Switch1 = 1,
    Switch2 = 2,
};

inline bool ContainsAllWords(const QString& haystack, const QString& userinput) {
    const QStringList userinput_split = userinput.split(QLatin1Char{' '}, Qt::SkipEmptyParts);
    return std::all_of(userinput_split.begin(), userinput_split.end(),
                       [&haystack](const QString& s) { return haystack.contains(s); });
}

inline bool FilterMatches(const QString& filter, const QStandardItem* item,
                          PlatformFilter platform_filter = PlatformFilter::All) {
    if (!item) {
        return false;
    }

    if (platform_filter != PlatformFilter::All) {
        const bool is_switch2 = item->data(GameListItemPath::PlatformRole).toInt() == 1;
        if (platform_filter == PlatformFilter::Switch1 && is_switch2) {
            return false;
        }
        if (platform_filter == PlatformFilter::Switch2 && !is_switch2) {
            return false;
        }
    }

    if (filter.isEmpty())
        return true;

    const auto program_id = item->data(GameListItemPath::ProgramIdRole).toULongLong();

    const QString file_path = item->data(GameListItemPath::FullPathRole).toString().toLower();
    const QString file_title = item->data(GameListItemPath::TitleRole).toString().toLower();
    const QString file_program_id = QStringLiteral("%1").arg(program_id, 16, 16, QLatin1Char{'0'});

    const QString file_name =
        file_path.mid(file_path.lastIndexOf(QLatin1Char{'/'}) + 1) + QLatin1Char{' '} + file_title;

    return Yuzu::ContainsAllWords(file_name, filter) ||
           (file_program_id.size() == 16 && file_program_id.contains(filter));
}

} // namespace Yuzu
