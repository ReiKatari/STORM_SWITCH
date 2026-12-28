// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <QApplication>
#include <QHeaderView>
#include <QPointer>
#include <QResizeEvent>
#include <QScrollBar>
#include <QScroller>
#include <QScrollerProperties>
#include <QShowEvent>
#include <QTimer>

#include "qt_common/config/uisettings.h"
#include "qt_common/game_list/game_list_p.h"
#include "qt_common/game_list/model.h"
#include "storm_switch/game/common.h"
#include "storm_switch/game/game_tree.h"

GameTree::GameTree(QWidget* parent) : QTreeView{parent} {
    setAlternatingRowColors(true);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setSortingEnabled(true);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setContextMenuPolicy(Qt::CustomContextMenu);
    setAttribute(Qt::WA_AcceptTouchEvents, true);
    setAllColumnsShowFocus(true);
    setIndentation(16);
    header()->setDefaultAlignment(Qt::AlignCenter);
    header()->setSectionResizeMode(QHeaderView::Interactive);
    header()->setStretchLastSection(false);
    SyncIconSize();

    connect(header(), &QHeaderView::sectionResized, this,
            [this](int logicalIndex, int /*oldSize*/, int /*newSize*/) {
                if (!m_adjusting_columns && QApplication::mouseButtons() != Qt::NoButton &&
                    logicalIndex == GameListModel::COLUMN_NAME) {
                    m_user_resized_columns = true;
                }
            });

    connect(this, &QTreeView::expanded, this, &GameTree::OnItemExpanded);
    connect(this, &QTreeView::collapsed, this, &GameTree::OnItemExpanded);

    if (verticalScrollBar()) {
        connect(verticalScrollBar(), &QScrollBar::rangeChanged, this,
                [this](int, int) { ScheduleAdjustColumnsToViewport(); });
    }
}

void GameTree::SetModel(GameListModel* model) {
    disconnect(m_rows_inserted_conn);
    disconnect(m_rows_removed_conn);
    disconnect(m_layout_changed_conn);

    if (!model) {
        if (QTreeView::model()) {
            SaveInterfaceLayout();
        }
        QTreeView::setModel(nullptr);
        return;
    }
    QTreeView::setModel(model);
    m_rows_inserted_conn = connect(model, &QAbstractItemModel::rowsInserted, this,
                                   [this]() { ScheduleAdjustColumnsToViewport(); });
    m_rows_removed_conn = connect(model, &QAbstractItemModel::rowsRemoved, this,
                                  [this]() { ScheduleAdjustColumnsToViewport(); });
    m_layout_changed_conn = connect(model, &QAbstractItemModel::layoutChanged, this,
                                    [this]() { ScheduleAdjustColumnsToViewport(); });
    LoadInterfaceLayout();
    UpdateColumnVisibility(model);
    SyncIconSize();
    if (isSortingEnabled()) {
        sortByColumn(GameListModel::COLUMN_NAME, Qt::AscendingOrder);
    }
    ScheduleAdjustColumnsToViewport();
}

void GameTree::SyncIconSize() {
    const int game_sz = static_cast<int>(UISettings::values.game_icon_size.GetValue());
    const int folder_sz = std::max(20, static_cast<int>(UISettings::values.folder_icon_size.GetValue()));
    const int icon_sz = std::max(game_sz, folder_sz);
    const QSize qsz(icon_sz, icon_sz);
    if (iconSize() != qsz) {
        setIconSize(qsz);
    }
}

void GameTree::OnItemExpanded(const QModelIndex& item) {
    const auto type = item.data(GameListItem::TypeRole).value<GameListItemType>();
    const bool is_dir = type == GameListItemType::CustomDir || type == GameListItemType::SdmcDir ||
                        type == GameListItemType::UserNandDir ||
                        type == GameListItemType::SysNandDir;
    const bool is_fave = type == GameListItemType::Favorites;
    if (!is_dir && !is_fave) {
        return;
    }
    const bool is_expanded = isExpanded(item);
    if (is_fave) {
        UISettings::values.favorites_expanded = is_expanded;
        return;
    }
    const int item_dir_index = item.data(GameListDir::GameDirRole).toInt();
    UISettings::values.game_dirs[item_dir_index].expanded = is_expanded;
}

void GameTree::SaveInterfaceLayout() {
    if (!model() || header()->count() < GameListModel::COLUMN_COUNT) {
        return;
    }
    UISettings::values.gamelist_header_state = header()->saveState();
}

void GameTree::LoadInterfaceLayout() {
    m_adjusting_columns = true;
    auto* hdr = header();
    hdr->setDefaultAlignment(Qt::AlignCenter);
    hdr->setStretchLastSection(false);

    if (UISettings::values.gamelist_header_state.isEmpty() ||
        !hdr->restoreState(UISettings::values.gamelist_header_state)) {
        hdr->resizeSection(GameListModel::COLUMN_NAME, 1250);
        hdr->resizeSection(GameListModel::COLUMN_FILE_TYPE, 135);
        hdr->resizeSection(GameListModel::COLUMN_SIZE, 135);
        hdr->resizeSection(GameListModel::COLUMN_PLAY_TIME, 140);
        hdr->resizeSection(GameListModel::COLUMN_ADD_ONS, 200);
    } else {
        if (hdr->sectionSize(GameListModel::COLUMN_FILE_TYPE) < 110 ||
            hdr->sectionSize(GameListModel::COLUMN_FILE_TYPE) >= 195) {
            hdr->resizeSection(GameListModel::COLUMN_FILE_TYPE, 135);
        }
        if (hdr->sectionSize(GameListModel::COLUMN_SIZE) < 110 ||
            hdr->sectionSize(GameListModel::COLUMN_SIZE) >= 195) {
            hdr->resizeSection(GameListModel::COLUMN_SIZE, 135);
        }
        if (hdr->sectionSize(GameListModel::COLUMN_PLAY_TIME) < 110 ||
            hdr->sectionSize(GameListModel::COLUMN_PLAY_TIME) >= 195) {
            hdr->resizeSection(GameListModel::COLUMN_PLAY_TIME, 140);
        }
        if (hdr->sectionSize(GameListModel::COLUMN_ADD_ONS) < 160 ||
            hdr->sectionSize(GameListModel::COLUMN_ADD_ONS) > 240) {
            hdr->resizeSection(GameListModel::COLUMN_ADD_ONS, 200);
        }
    }
    hdr->setDefaultAlignment(Qt::AlignCenter);
    m_adjusting_columns = false;
    AdjustColumnsToViewport();
}

void GameTree::ScheduleAdjustColumnsToViewport() {
    if (m_adjust_scheduled) {
        return;
    }
    m_adjust_scheduled = true;
    QPointer<GameTree> safe_this(this);
    QTimer::singleShot(0, this, [safe_this]() {
        if (!safe_this) {
            return;
        }
        safe_this->m_adjust_scheduled = false;
        safe_this->AdjustColumnsToViewport();
    });
}

void GameTree::AdjustColumnsToViewport() {
    if (m_adjusting_columns) {
        return;
    }
    const int vw = viewport() ? viewport()->width() : 0;
    if (vw <= 0) {
        return;
    }

    m_adjusting_columns = true;
    auto* hdr = header();
    hdr->setStretchLastSection(false);
    const int max_total = std::max(0, vw - 2);

    int w_type = isColumnHidden(GameListModel::COLUMN_FILE_TYPE)
                     ? 0
                     : std::clamp(hdr->sectionSize(GameListModel::COLUMN_FILE_TYPE), 90, 150);
    int w_size = isColumnHidden(GameListModel::COLUMN_SIZE)
                     ? 0
                     : std::clamp(hdr->sectionSize(GameListModel::COLUMN_SIZE), 90, 150);
    int w_time = isColumnHidden(GameListModel::COLUMN_PLAY_TIME)
                     ? 0
                     : std::clamp(hdr->sectionSize(GameListModel::COLUMN_PLAY_TIME), 90, 160);
    int w_addons = isColumnHidden(GameListModel::COLUMN_ADD_ONS) ? 0 : 200;

    const int cur_name = hdr->sectionSize(GameListModel::COLUMN_NAME);
    const int cur_addons = isColumnHidden(GameListModel::COLUMN_ADD_ONS)
                               ? 0
                               : hdr->sectionSize(GameListModel::COLUMN_ADD_ONS);
    const int cur_right =
        (isColumnHidden(GameListModel::COLUMN_FILE_TYPE) ? 0 : hdr->sectionSize(GameListModel::COLUMN_FILE_TYPE)) +
        (isColumnHidden(GameListModel::COLUMN_SIZE) ? 0 : hdr->sectionSize(GameListModel::COLUMN_SIZE)) +
        (isColumnHidden(GameListModel::COLUMN_PLAY_TIME) ? 0 : hdr->sectionSize(GameListModel::COLUMN_PLAY_TIME)) +
        cur_addons;

    // Fit columns cleanly to viewport so sum(visible_columns) <= viewport()->width() - 2
    // and right-edge characters never bleed past the vertical scrollbar.
    if (!m_user_resized_columns || (cur_name + cur_right > max_total) || cur_addons > 240) {
        const int fixed_mid = w_type + w_size + w_time;
        int target_name = 0;
        if (w_addons > 0) {
            const int avail = std::max(0, max_total - fixed_mid);
            if (avail >= 560) {
                target_name = avail - w_addons;
            } else {
                w_addons = std::clamp((avail * 35) / 100, 0, 200);
                target_name = std::max(0, avail - w_addons);
            }
        } else {
            target_name = std::max(0, max_total - fixed_mid);
        }

        int total = target_name + w_type + w_size + w_time + w_addons;
        if (total > max_total && total > 0) {
            const double scale = static_cast<double>(max_total) / static_cast<double>(total);
            target_name = static_cast<int>(target_name * scale);
            w_type = static_cast<int>(w_type * scale);
            w_size = static_cast<int>(w_size * scale);
            w_time = static_cast<int>(w_time * scale);
            w_addons = static_cast<int>(w_addons * scale);
            total = target_name + w_type + w_size + w_time + w_addons;
            if (total > max_total) {
                target_name = std::max(0, target_name - (total - max_total));
            }
        }

        if (!isColumnHidden(GameListModel::COLUMN_FILE_TYPE)) {
            hdr->resizeSection(GameListModel::COLUMN_FILE_TYPE, w_type);
        }
        if (!isColumnHidden(GameListModel::COLUMN_SIZE)) {
            hdr->resizeSection(GameListModel::COLUMN_SIZE, w_size);
        }
        if (!isColumnHidden(GameListModel::COLUMN_PLAY_TIME)) {
            hdr->resizeSection(GameListModel::COLUMN_PLAY_TIME, w_time);
        }
        if (!isColumnHidden(GameListModel::COLUMN_ADD_ONS)) {
            hdr->resizeSection(GameListModel::COLUMN_ADD_ONS, w_addons);
        }
        hdr->resizeSection(GameListModel::COLUMN_NAME, target_name);
    }
    m_adjusting_columns = false;
}

void GameTree::resizeEvent(QResizeEvent* event) {
    QTreeView::resizeEvent(event);
    AdjustColumnsToViewport();
}

void GameTree::showEvent(QShowEvent* event) {
    QTreeView::showEvent(event);
    AdjustColumnsToViewport();
}

void GameTree::UpdateColumnVisibility(GameListModel* model) {
    Q_UNUSED(model)
    setColumnHidden(GameListModel::COLUMN_ADD_ONS, !UISettings::values.show_add_ons);
    setColumnHidden(GameListModel::COLUMN_FILE_TYPE, !UISettings::values.show_types);
    setColumnHidden(GameListModel::COLUMN_SIZE, !UISettings::values.show_size);
    setColumnHidden(GameListModel::COLUMN_PLAY_TIME, !UISettings::values.show_play_time);
    AdjustColumnsToViewport();
}

QString GameTree::GetLastFilterResultItem() const {
    QString file_path;

    auto* model = qobject_cast<GameListModel*>(QTreeView::model());
    if (!model)
        return {};

    for (int i = 1; i < model->rowCount() - 1; ++i) {
        const QStandardItem* folder = model->item(i, 0);
        const QModelIndex folder_index = folder->index();
        const int children_count = folder->rowCount();

        for (int j = 0; j < children_count; ++j) {
            if (isRowHidden(j, folder_index)) {
                continue;
            }

            const QStandardItem* child = folder->child(j, 0);
            file_path = child->data(GameListItemPath::FullPathRole).toString();
        }
    }

    return file_path;
}

int GameTree::FilterClosedResultCount(GameListModel* model) {
    int children_total = 0;

    const QModelIndex root_index = model->invisibleRootItem()->index();
    auto hide_favorites_row = UISettings::values.favorited_ids.size() == 0;
    setRowHidden(0, root_index, hide_favorites_row);

    for (int i = 1; i < model->rowCount() - 1; ++i) {
        auto* folder = model->item(i, 0);
        if (!folder) {
            continue;
        }
        setRowHidden(i, root_index, false);
        const QModelIndex folder_index = folder->index();
        const int children_count = folder->rowCount();
        for (int j = 0; j < children_count; ++j) {
            ++children_total;
            setRowHidden(j, folder_index, false);
        }
    }

    return children_total;
}

void GameTree::ApplyFilter(const QString& edit_filter_text, GameListModel* model,
                           Yuzu::PlatformFilter platform_filter) {
    if (!model) {
        return;
    }
    int children_total = 0;
    int result_count = 0;

    if (edit_filter_text.isEmpty() && platform_filter == Yuzu::PlatformFilter::All) {
        children_total = FilterClosedResultCount(model);
        emit FilterResultReady(children_total, children_total);
        return;
    }

    const QModelIndex root_index = model->invisibleRootItem()->index();
    setRowHidden(0, root_index, true);

    for (int i = 1; i < model->rowCount() - 1; ++i) {
        auto* folder = model->item(i, 0);
        if (!folder) {
            continue;
        }
        const QModelIndex folder_index = folder->index();
        const int children_count = folder->rowCount();
        int folder_visible = 0;

        for (int j = 0; j < children_count; ++j) {
            ++children_total;

            const QStandardItem* child = folder->child(j, 0);

            if (Yuzu::FilterMatches(edit_filter_text, child, platform_filter)) {
                setRowHidden(j, folder_index, false);
                ++result_count;
                ++folder_visible;
            } else {
                setRowHidden(j, folder_index, true);
            }
        }
        setRowHidden(i, root_index, folder_visible == 0);
    }

    emit FilterResultReady(result_count, children_total);
}
