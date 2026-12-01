// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QWidget>
#include "storm_switch/game/common.h"

class GameList;
class QButtonGroup;
class QHBoxLayout;
class QTreeView;
class QLabel;
class QLineEdit;
class QComboBox;
class QToolButton;

class GameListSearchField : public QWidget {
    Q_OBJECT

public:
    explicit GameListSearchField(GameList* parent = nullptr);

    QString filterText() const;
    Yuzu::PlatformFilter platformFilter() const;
    void setFilterResult(int visible_, int total_);

    void clear();
    void setFocus();

    void UpdateViewMode(bool is_grid);

signals:
    void SortModeChanged(int mode);
    void ToggleViewModeRequested();
    void PlatformFilterChanged(int mode);

private:
    void changeEvent(QEvent*) override;
    void RetranslateUI();

    class KeyReleaseEater : public QObject {
    public:
        explicit KeyReleaseEater(GameList* gamelist_, QObject* parent = nullptr);

    private:
        GameList* gamelist = nullptr;
        QString edit_filter_text_old;

    protected:
        bool eventFilter(QObject* obj, QEvent* event) override;
    };
    int visible = 0;
    int total = 0;

    QHBoxLayout* layout_filter = nullptr;
    QTreeView* tree_view = nullptr;
    QLabel* label_filter = nullptr;
    QLineEdit* edit_filter = nullptr;
    QLabel* label_filter_result = nullptr;
    QComboBox* sort_combobox = nullptr;
    QButtonGroup* platform_filter_group = nullptr;
    QToolButton* btn_platform_all = nullptr;
    QToolButton* btn_platform_switch1 = nullptr;
    QToolButton* btn_platform_switch2 = nullptr;
    QToolButton* view_mode_toggle = nullptr;
    QToolButton* button_filter_close = nullptr;
};
