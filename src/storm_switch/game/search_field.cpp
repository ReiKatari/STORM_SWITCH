// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "game/game_list.h"
#include "game/search_field.h"

#include <QAction>
#include <QButtonGroup>
#include <QComboBox>
#include <QKeyEvent>
#include <QToolButton>

#include "qt_common/config/uisettings.h"
#include "storm_switch/common/storm_icons.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"

GameListSearchField::KeyReleaseEater::KeyReleaseEater(GameList* gamelist_, QObject* parent)
    : QObject(parent), gamelist{gamelist_} {}

bool GameListSearchField::KeyReleaseEater::eventFilter(QObject* obj, QEvent* event) {
    if (event->type() != QEvent::KeyRelease)
        return QObject::eventFilter(obj, event);

    QKeyEvent* keyEvent = static_cast<QKeyEvent*>(event);
    QString edit_filter_text = gamelist->search_field->edit_filter->text().toLower();

    if (edit_filter_text == edit_filter_text_old) {
        switch (keyEvent->key()) {
        case Qt::Key_Escape: {
            if (edit_filter_text_old.isEmpty()) {
                return QObject::eventFilter(obj, event);
            } else {
                gamelist->search_field->edit_filter->clear();
                edit_filter_text.clear();
            }
            break;
        }
        case Qt::Key_Return:
        case Qt::Key_Enter: {
            if (gamelist->search_field->visible == 1) {
                const QString file_path = gamelist->GetLastFilterResultItem();
                gamelist->search_field->edit_filter->clear();
                edit_filter_text.clear();
                emit gamelist->GameChosen(file_path);
            } else {
                return QObject::eventFilter(obj, event);
            }
            break;
        }
        default:
            return QObject::eventFilter(obj, event);
        }
    }
    edit_filter_text_old = edit_filter_text;
    return QObject::eventFilter(obj, event);
}

void GameListSearchField::setFilterResult(int visible_, int total_) {
    visible = visible_;
    total = total_;

    const QString ru_tpl = (total % 10 == 1 && total % 100 != 11)
                               ? QStringLiteral("%1 из %2 игры")
                               : QStringLiteral("%1 из %2 игр");
    const QString en_tpl = (total == 1)
                               ? QStringLiteral("%1 of %2 game")
                               : QStringLiteral("%1 of %2 games");
    label_filter_result->setText(StormLang(ru_tpl, en_tpl, QStringLiteral("%1 von %2 Spielen"), QStringLiteral("%1 sur %2 jeux"), QStringLiteral("%1 / %2 款游戏"), QStringLiteral("%1 / %2 本")).arg(visible).arg(total));
}

QString GameListSearchField::filterText() const {
    return edit_filter->text();
}

Yuzu::PlatformFilter GameListSearchField::platformFilter() const {
    if (!platform_filter_group) {
        return Yuzu::PlatformFilter::All;
    }
    const int id = platform_filter_group->checkedId();
    if (id == static_cast<int>(Yuzu::PlatformFilter::Switch1)) {
        return Yuzu::PlatformFilter::Switch1;
    }
    if (id == static_cast<int>(Yuzu::PlatformFilter::Switch2)) {
        return Yuzu::PlatformFilter::Switch2;
    }
    return Yuzu::PlatformFilter::All;
}

void GameListSearchField::clear() {
    edit_filter->clear();
    if (btn_platform_all && !btn_platform_all->isChecked()) {
        btn_platform_all->setChecked(true);
    }
}

void GameListSearchField::setFocus() {
    if (edit_filter->isVisible()) {
        edit_filter->setFocus();
    }
}

GameListSearchField::GameListSearchField(GameList* parent) : QWidget{parent} {
    auto* const key_release_eater = new KeyReleaseEater(parent, this);
    layout_filter = new QHBoxLayout;
    layout_filter->setContentsMargins(8, 4, 8, 4);
    layout_filter->setSpacing(8);

    label_filter = new QLabel(this);
    edit_filter = new QLineEdit(this);
    edit_filter->clear();
    edit_filter->installEventFilter(key_release_eater);
    edit_filter->setProperty("stormSearchInput", true);
    edit_filter->addAction(StormIcons::Get(StormIcons::IconId::Search, 15), QLineEdit::LeadingPosition);
    auto* clear_act = edit_filter->addAction(StormIcons::Get(StormIcons::IconId::ClearClose, 14), QLineEdit::TrailingPosition);
    clear_act->setVisible(false);
    connect(clear_act, &QAction::triggered, edit_filter, &QLineEdit::clear);
    connect(edit_filter, &QLineEdit::textChanged, clear_act, [clear_act](const QString& text) {
        clear_act->setVisible(!text.isEmpty());
    });
    connect(edit_filter, &QLineEdit::textChanged, parent, &GameList::OnTextChanged);

    label_filter_result = new QLabel(this);

    platform_filter_group = new QButtonGroup(this);
    platform_filter_group->setExclusive(true);

    auto apply_theme_pills = [this]() {
        const auto pal = StormTheme::GetThemePalette();
        const QColor acc(pal.accent.isEmpty() ? QStringLiteral("#8B5CF6") : pal.accent);
        const QString sel_bg = QStringLiteral("rgba(%1, %2, %3, %4)")
                                   .arg(acc.red()).arg(acc.green()).arg(acc.blue())
                                   .arg(pal.is_light ? QStringLiteral("0.14") : QStringLiteral("0.22"));
        if (label_filter_result) {
            label_filter_result->setStyleSheet(
                QStringLiteral("color: %1; font-size: 8.5pt; font-weight: 600;").arg(pal.textPrimary));
        }
        const QString pill_qss = QStringLiteral(
            "QToolButton { padding: 3px 9px; border-radius: 6px; border: 1px solid %1; "
            "color: %2; font-size: 8.5pt; font-weight: 600; background: transparent; }"
            "QToolButton:hover { border: 1px solid %3; color: %2; }"
            "QToolButton:checked { color: %2; border: 1.5px solid %3; background: %4; font-weight: 700; }")
            .arg(pal.border, pal.textPrimary, pal.accent, sel_bg);
        for (auto* b : {btn_platform_all, btn_platform_switch1, btn_platform_switch2}) {
            if (b) b->setStyleSheet(pill_qss);
        }
    };

    auto make_pill = [&](const QString& text, Yuzu::PlatformFilter mode, bool checked) -> QToolButton* {
        auto* btn = new QToolButton(this);
        btn->setText(text);
        btn->setCheckable(true);
        btn->setChecked(checked);
        btn->setCursor(Qt::PointingHandCursor);
        platform_filter_group->addButton(btn, static_cast<int>(mode));
        return btn;
    };

    btn_platform_all = make_pill(tr("All"), Yuzu::PlatformFilter::All, true);
    btn_platform_switch1 = make_pill(QStringLiteral("Nintendo Switch"), Yuzu::PlatformFilter::Switch1, false);
    btn_platform_switch2 = make_pill(QStringLiteral("Nintendo Switch 2"), Yuzu::PlatformFilter::Switch2, false);
    apply_theme_pills();
    connect(platform_filter_group, &QButtonGroup::idClicked, this, &GameListSearchField::PlatformFilterChanged);

    // Visible sort selector
    sort_combobox = new QComboBox(this);
    connect(sort_combobox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        emit SortModeChanged(idx);
    });

    // View mode toggle
    view_mode_toggle = new QToolButton(this);
    view_mode_toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    view_mode_toggle->setIconSize(QSize(16, 16));
    view_mode_toggle->setCursor(Qt::PointingHandCursor);
    connect(view_mode_toggle, &QToolButton::clicked, this, &GameListSearchField::ToggleViewModeRequested);

    button_filter_close = new QToolButton(this);
    button_filter_close->setObjectName(QStringLiteral("FilterCloseButton"));
    button_filter_close->setIcon(StormIcons::Get(StormIcons::IconId::ClearClose, 14));
    button_filter_close->setIconSize(QSize(14, 14));
    button_filter_close->setToolButtonStyle(Qt::ToolButtonIconOnly);
    button_filter_close->setCursor(Qt::PointingHandCursor);
    button_filter_close->setStyleSheet(
        QStringLiteral("QToolButton#FilterCloseButton:hover { color: #FFFFFF; border: 1px solid #EF4444; background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #EF4444, stop:1 #B91C1C); }"));
    connect(button_filter_close, &QToolButton::clicked, parent, &GameList::OnFilterCloseClicked);

    layout_filter->addWidget(label_filter);
    layout_filter->addWidget(edit_filter, 1);
    layout_filter->addWidget(btn_platform_all);
    layout_filter->addWidget(btn_platform_switch1);
    layout_filter->addWidget(btn_platform_switch2);
    layout_filter->addWidget(label_filter_result);
    layout_filter->addWidget(sort_combobox);
    layout_filter->addWidget(view_mode_toggle);
    layout_filter->addWidget(button_filter_close);
    setLayout(layout_filter);

    RetranslateUI();
}

void GameListSearchField::UpdateViewMode(bool is_grid) {
    if (view_mode_toggle) {
        if (is_grid) {
            view_mode_toggle->setIcon(StormIcons::Get(StormIcons::IconId::ViewList, 16));
            view_mode_toggle->setText(StormLang(QStringLiteral("Список"), QStringLiteral("List"), QStringLiteral("Liste"), QStringLiteral("Liste"), QStringLiteral("列表"), QStringLiteral("リスト")));
            view_mode_toggle->setToolTip(StormLang(QStringLiteral("Переключить в режим списка"), QStringLiteral("Switch to list view"), QStringLiteral("Zur Listenansicht wechseln"), QStringLiteral("Passer en vue liste"), QStringLiteral("切换到列表视图"), QStringLiteral("リスト表示に切り替え")));
        } else {
            view_mode_toggle->setIcon(StormIcons::Get(StormIcons::IconId::ViewGrid, 16));
            view_mode_toggle->setText(StormLang(QStringLiteral("Сетка"), QStringLiteral("Grid"), QStringLiteral("Raster"), QStringLiteral("Grille"), QStringLiteral("网格"), QStringLiteral("グリッド")));
            view_mode_toggle->setToolTip(StormLang(QStringLiteral("Переключить в режим сетки"), QStringLiteral("Switch to grid view"), QStringLiteral("Zur Rasteransicht wechseln"), QStringLiteral("Passer en vue grille"), QStringLiteral("切换到网格视图"), QStringLiteral("グリッド表示に切り替え")));
        }
    }
}

void GameListSearchField::changeEvent(QEvent* event) {
    const auto t = event->type();
    if (t == QEvent::LanguageChange) {
        RetranslateUI();
    } else if (t == QEvent::PaletteChange || t == QEvent::StyleChange ||
               t == QEvent::ThemeChange || t == QEvent::ApplicationPaletteChange) {
        const auto pal = StormTheme::GetThemePalette();
        const QColor acc(pal.accent.isEmpty() ? QStringLiteral("#8B5CF6") : pal.accent);
        const QString sel_bg = QStringLiteral("rgba(%1, %2, %3, %4)")
                                   .arg(acc.red()).arg(acc.green()).arg(acc.blue())
                                   .arg(pal.is_light ? QStringLiteral("0.14") : QStringLiteral("0.22"));
        if (label_filter_result) {
            label_filter_result->setStyleSheet(
                QStringLiteral("color: %1; font-size: 8.5pt; font-weight: 600;").arg(pal.textPrimary));
        }
        const QString pill_qss = QStringLiteral(
            "QToolButton { padding: 3px 9px; border-radius: 6px; border: 1px solid %1; "
            "color: %2; font-size: 8.5pt; font-weight: 600; background: transparent; }"
            "QToolButton:hover { border: 1px solid %3; color: %2; }"
            "QToolButton:checked { color: %2; border: 1.5px solid %3; background: %4; font-weight: 700; }")
            .arg(pal.border, pal.textPrimary, pal.accent, sel_bg);
        for (auto* b : {btn_platform_all, btn_platform_switch1, btn_platform_switch2}) {
            if (b) b->setStyleSheet(pill_qss);
        }
    }

    QWidget::changeEvent(event);
}

void GameListSearchField::RetranslateUI() {
    label_filter->setText(StormLang(QStringLiteral("Поиск:"), QStringLiteral("Search:"), QStringLiteral("Suche:"), QStringLiteral("Recherche :"), QStringLiteral("搜索:"), QStringLiteral("検索:")));
    edit_filter->setPlaceholderText(StormLang(QStringLiteral("Поиск по названию или Title ID..."), QStringLiteral("Search by title or Title ID..."), QStringLiteral("Nach Titel oder Title ID suchen..."), QStringLiteral("Rechercher par titre ou Title ID..."), QStringLiteral("按名称或 Title ID 搜索..."), QStringLiteral("タイトルまたは Title ID で検索...")));
    if (btn_platform_all) {
        btn_platform_all->setText(StormLang(QStringLiteral("Все"), QStringLiteral("All"), QStringLiteral("Alle"), QStringLiteral("Tous"), QStringLiteral("全部"), QStringLiteral("すべて")));
    }
    if (btn_platform_switch1) {
        btn_platform_switch1->setText(QStringLiteral("Nintendo Switch"));
    }
    if (btn_platform_switch2) {
        btn_platform_switch2->setText(QStringLiteral("Nintendo Switch 2"));
    }

    if (total > 0) {
        const QString ru_tpl = (total % 10 == 1 && total % 100 != 11)
                                   ? QStringLiteral("%1 из %2 игры")
                                   : QStringLiteral("%1 из %2 игр");
        const QString en_tpl = (total == 1)
                                   ? QStringLiteral("%1 of %2 game")
                                   : QStringLiteral("%1 of %2 games");
        label_filter_result->setText(StormLang(ru_tpl, en_tpl, QStringLiteral("%1 von %2 Spielen"), QStringLiteral("%1 sur %2 jeux"), QStringLiteral("%1 / %2 款游戏"), QStringLiteral("%1 / %2 本")).arg(visible).arg(total));
    } else {
        label_filter_result->clear();
    }

    if (sort_combobox) {
        const int cur_idx = sort_combobox->currentIndex();
        sort_combobox->blockSignals(true);
        sort_combobox->clear();
        sort_combobox->addItem(StormLang(QStringLiteral("Имя (А-Я)"), QStringLiteral("Name (A-Z)"), QStringLiteral("Name (A-Z)"), QStringLiteral("Nom (A-Z)"), QStringLiteral("名称 (A-Z)"), QStringLiteral("名前 (A-Z)")), 0);
        sort_combobox->addItem(StormLang(QStringLiteral("Имя (Я-А)"), QStringLiteral("Name (Z-A)"), QStringLiteral("Name (Z-A)"), QStringLiteral("Nom (Z-A)"), QStringLiteral("名称 (Z-A)"), QStringLiteral("名前 (Z-A)")), 1);
        sort_combobox->addItem(StormLang(QStringLiteral("Время игры"), QStringLiteral("Play time"), QStringLiteral("Spielzeit"), QStringLiteral("Temps de jeu"), QStringLiteral("游玩时间"), QStringLiteral("プレイ時間")), 2);
        sort_combobox->addItem(StormLang(QStringLiteral("Размер файла"), QStringLiteral("File size"), QStringLiteral("Dateigröße"), QStringLiteral("Taille du fichier"), QStringLiteral("文件大小"), QStringLiteral("ファイルサイズ")), 3);
        sort_combobox->addItem(tr("Nintendo Switch 2 / 1"), 4);
        if (cur_idx >= 0 && cur_idx < sort_combobox->count()) {
            sort_combobox->setCurrentIndex(cur_idx);
        }
        sort_combobox->blockSignals(false);
    }

    UpdateViewMode(UISettings::values.game_list_mode.GetValue() == Settings::GameListMode::GridView);
}
