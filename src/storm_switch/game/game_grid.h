// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QListView>
#include <QString>
#include "storm_switch/game/common.h"

class GameCard;
class GameListModel;

class GameGrid : public QListView {
    Q_OBJECT

public:
    explicit GameGrid(QWidget* parent = nullptr);

    void SetModel(GameListModel* model);
    void ApplyFilter(const QString& edit_filter_text, GameListModel* model,
                     Yuzu::PlatformFilter platform_filter = Yuzu::PlatformFilter::All);
    void UpdateIconSize();

    QModelIndex indexAt(const QPoint& point) const override;

signals:
    void FilterResultReady(int visible, int total);

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    GameCard* m_gameCard = nullptr;
};
