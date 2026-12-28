// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QTreeView>
#include "storm_switch/game/common.h"

class GameListModel;

class GameTree : public QTreeView {
    Q_OBJECT

public:
    explicit GameTree(QWidget* parent = nullptr);

    void SetModel(GameListModel* model);

    QString GetLastFilterResultItem() const;
    int FilterClosedResultCount(GameListModel* model);
    void ApplyFilter(const QString& edit_filter_text, GameListModel* model,
                     Yuzu::PlatformFilter platform_filter = Yuzu::PlatformFilter::All);

    void SaveInterfaceLayout();
    void LoadInterfaceLayout();

    void UpdateColumnVisibility(GameListModel* model);
    void AdjustColumnsToViewport();
    void ScheduleAdjustColumnsToViewport();
    void SyncIconSize();

protected:
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;

signals:
    void ItemExpandedChanged(const QModelIndex& item);
    void FilterResultReady(int visible, int total);

private slots:
    void OnItemExpanded(const QModelIndex& item);

private:
    bool m_adjusting_columns = false;
    bool m_adjust_scheduled = false;
    bool m_user_resized_columns = false;
    QMetaObject::Connection m_rows_inserted_conn;
    QMetaObject::Connection m_rows_removed_conn;
    QMetaObject::Connection m_layout_changed_conn;
};
