// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2015 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <QAbstractItemView>
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QListView>
#include <QMenu>
#include <QPainter>
#include <QIcon>
#include <QPainterPath>
#include <cmath>
#include <QMessageBox>
#include <QScreen>
#include <QScrollBar>
#include <QSettings>
#include <QScroller>
#include <QScrollerProperties>
#include <QToolButton>
#include <QVariantAnimation>
#ifdef _WIN32
#include <windows.h>
#endif
#include <qlayoutitem.h>

#include "common/cityhash.h"
#include "common/common_types.h"
#include "storm_switch/common/storm_icons.h"
#include "storm_switch/common/storm_lang.h"
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "core/core.h"
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/registered_cache.h"
#include "core/hle/service/game_fix_database.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/game_list/game_list_p.h"
#include "qt_common/game_list/model.h"
#include "qt_common/qt_common.h"
#include "qt_common/util/game.h"
#include "storm_switch/game/carousel.h"
#include "storm_switch/game/game_cache.h"
#include "storm_switch/game/game_grid.h"
#include "storm_switch/game/game_list.h"
#include "storm_switch/storm_catalog_cache.h"
#include "storm_switch/game/game_tree.h"
#include "storm_switch/game/search_field.h"
#include "storm_switch/main_window.h"
#include "storm_switch/util/controller_navigation.h"

namespace {

QModelIndex FindGameIndex(QStandardItemModel* model, const QString& target_path, u64 target_tid) {
    if (!model) return {};
    auto* root = model->invisibleRootItem();
    if (!root) return {};

    for (int i = 0; i < root->rowCount(); ++i) {
        auto* item = root->child(i, 0);
        if (!item) continue;
        if (item->data(GameListItem::TypeRole).value<GameListItemType>() == GameListItemType::Game) {
            u64 tid = item->data(GameListItemPath::ProgramIdRole).toULongLong();
            QString path = item->data(GameListItemPath::FullPathRole).toString();
            if ((!target_path.isEmpty() && path == target_path) || (target_tid != 0 && tid == target_tid)) {
                return item->index();
            }
        }
        for (int j = 0; j < item->rowCount(); ++j) {
            auto* child = item->child(j, 0);
            if (!child) continue;
            if (child->data(GameListItem::TypeRole).value<GameListItemType>() == GameListItemType::Game) {
                u64 tid = child->data(GameListItemPath::ProgramIdRole).toULongLong();
                QString path = child->data(GameListItemPath::FullPathRole).toString();
                if ((!target_path.isEmpty() && path == target_path) || (target_tid != 0 && tid == target_tid)) {
                    return child->index();
                }
            }
        }
    }
    return {};
}

QModelIndex FindFirstGameIndex(QStandardItemModel* model) {
    if (!model) return {};
    auto* root = model->invisibleRootItem();
    if (!root) return {};

    for (int i = 0; i < root->rowCount(); ++i) {
        auto* item = root->child(i, 0);
        if (!item) continue;
        if (item->data(GameListItem::TypeRole).value<GameListItemType>() == GameListItemType::Game) {
            return item->index();
        }
        for (int j = 0; j < item->rowCount(); ++j) {
            auto* child = item->child(j, 0);
            if (!child) continue;
            if (child->data(GameListItem::TypeRole).value<GameListItemType>() == GameListItemType::Game) {
                return child->index();
            }
        }
    }
    if (root->rowCount() > 0 && root->child(0, 0)) {
        return root->child(0, 0)->index();
    }
    return {};
}

} // namespace

GameList::GameList(FileSys::VirtualFilesystem vfs_, FileSys::ManualContentProvider* provider_,
                   PlayTime::PlayTimeManager& play_time_manager_, Core::System& system_,
                   MainWindow* parent)
    : QWidget{parent}, vfs{std::move(vfs_)}, provider{provider_},
      play_time_manager{play_time_manager_}, system{system_} {

    this->main_window = parent;
    layout = new QVBoxLayout;
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    setLayout(layout);

    item_model = new GameListModel(vfs, provider, play_time_manager, system, this);

    SetupViews();

    search_field = new GameListSearchField(this);
    layout->addWidget(search_field);

    controller_navigation = new ControllerNavigation(system.HIDCore(), this);

    SetupScrollAnimation();

    connect(tree_view, &QTreeView::activated, this, &GameList::ValidateEntry);
    connect(tree_view, &QTreeView::customContextMenuRequested, this, &GameList::PopupContextMenu);

    connect(grid_view, &QListView::activated, this, &GameList::ValidateEntry);
    connect(grid_view, &QListView::customContextMenuRequested, this, &GameList::PopupContextMenu);

    connect(carousel_view, &QListView::activated, this, &GameList::ValidateEntry);
    connect(carousel_view, &QListView::customContextMenuRequested, this, &GameList::PopupContextMenu);

    auto connect_selection = [this](QAbstractItemView* view) {
        if (!view) return;
        connect(view, &QAbstractItemView::clicked, this, [this](const QModelIndex& index) {
            if (!index.isValid()) return;
            const auto selected = index.sibling(index.row(), 0);
            if (selected.data(GameListItem::TypeRole).value<GameListItemType>() == GameListItemType::Game) {
                u64 tid = selected.data(GameListItemPath::ProgramIdRole).toULongLong();
                QString path = selected.data(GameListItemPath::FullPathRole).toString();
                emit GameSelected(tid, path);
            }
        });
    };
    connect_selection(tree_view);
    connect_selection(grid_view);
    connect_selection(carousel_view);

    connect(controller_navigation, &ControllerNavigation::TriggerKeyboardEvent, this,
            [this](Qt::Key key) {
                if (system.IsPoweredOn()) {
                    return;
                }
                if (!this->isActiveWindow()) {
                    return;
                }
                QKeyEvent* event = new QKeyEvent(QEvent::KeyPress, key, Qt::NoModifier);
                QCoreApplication::postEvent(m_currentView, event);
            });

    connect(item_model, &GameListModel::PopulatingCompleted, this,
            &GameList::OnPopulatingCompleted);

    connect(item_model, &GameListModel::ShowList, this, &GameList::ShowList);
    connect(item_model, &GameListModel::SaveConfig, this, &GameList::SaveConfig);
    connect(item_model, &GameListModel::PopulatingStarted, this, &GameList::OnPopulate);

    m_populate_debounce_timer = new QTimer(this);
    m_populate_debounce_timer->setSingleShot(true);
    connect(m_populate_debounce_timer, &QTimer::timeout, this, [this]() {
        if (system.IsPoweredOn()) {
            return;
        }
        PopulateAsync(UISettings::values.game_dirs);
    });

    m_filter_update_timer = new QTimer(this);
    m_filter_update_timer->setSingleShot(true);
    m_filter_update_timer->setInterval(0);
    connect(m_filter_update_timer, &QTimer::timeout, this, [this]() {
        if (!search_field) {
            return;
        }
        if (search_field->filterText().isEmpty() &&
            search_field->platformFilter() == Yuzu::PlatformFilter::All) {
            int total = 0;
            for (int i = 0; i < item_model->rowCount(); ++i) {
                const auto* item = item_model->item(i, 0);
                if (!item) continue;
                if (item->rowCount() > 0) {
                    total += item->rowCount();
                } else if (item->data(GameListItem::TypeRole).value<GameListItemType>() == GameListItemType::Game ||
                           !item->data(GameListItemPath::FullPathRole).toString().isEmpty()) {
                    total++;
                }
            }
            if (total > 0) {
                search_field->setFilterResult(total, total);
            }
        } else {
            OnFilterChanged();
        }
    });

    connect(item_model, &QAbstractItemModel::rowsInserted, this,
            [this](const QModelIndex& parent, int first, int last) {
                if (m_isTreeMode && tree_view) {
                    if (!parent.isValid()) {
                        for (int r = first; r <= last; ++r) {
                            const auto child_idx = item_model->index(r, 0, parent);
                            const int dir_index = child_idx.data(GameListDir::GameDirRole).toInt();
                            bool expand_dir = true;
                            if (dir_index >= 0 && dir_index < UISettings::values.game_dirs.size()) {
                                expand_dir = UISettings::values.game_dirs[dir_index].expanded;
                            }
                            if (expand_dir) {
                                tree_view->expand(child_idx);
                            }
                        }
                    } else {
                        const int dir_index = parent.data(GameListDir::GameDirRole).toInt();
                        bool expand_dir = true;
                        if (dir_index >= 0 && dir_index < UISettings::values.game_dirs.size()) {
                            expand_dir = UISettings::values.game_dirs[dir_index].expanded;
                        }
                        if (expand_dir && !tree_view->isExpanded(parent)) {
                            tree_view->expand(parent);
                        }
                    }
                }

                if (m_filter_update_timer && !m_filter_update_timer->isActive()) {
                    m_filter_update_timer->start();
                }
            });

    connect(tree_view, &GameTree::FilterResultReady, search_field,
            [this](int visible, int total) { search_field->setFilterResult(visible, total); });
    connect(grid_view, &GameGrid::FilterResultReady, search_field,
            [this](int visible, int total) { search_field->setFilterResult(visible, total); });
    connect(search_field, &GameListSearchField::SortModeChanged, this, &GameList::OnSortChanged);
    connect(search_field, &GameListSearchField::ToggleViewModeRequested, this, &GameList::OnToggleViewMode);
    connect(search_field, &GameListSearchField::PlatformFilterChanged, this, &GameList::OnFilterChanged);
    connect(item_model, &GameListModel::StatusMessage, this, &GameList::StatusMessage);
    connect(grid_view, &QListView::doubleClicked, this, &GameList::ValidateEntry);

    qRegisterMetaType<QList<QStandardItem*>>("QList<QStandardItem*>");

    ResetViewMode();
}

GameList::~GameList() {
    SaveInterfaceLayout();
    UnloadController();
}

void GameList::SetupViews() {
    tree_view = new GameTree(this);
    grid_view = new GameGrid(this);
    carousel_view = new GameCarousel(this);

    connect(&StormCatalogCache::Instance(), &StormCatalogCache::CacheLoaded, this, [this]() {
        if (m_currentView && m_currentView->viewport()) {
            m_currentView->viewport()->update();
        }
    }, Qt::QueuedConnection);
}

void GameList::ConnectActiveViewSelection() {
    disconnect(m_selection_connection);
    if (!m_currentView || !m_currentView->selectionModel()) {
        return;
    }
    m_selection_connection = connect(
        m_currentView->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this]() {
            auto [tid, path] = GetSelectedGameInfo();
            if (!path.isEmpty() || tid != 0) {
                QSettings s;
                s.setValue(QStringLiteral("gamelist/last_selected_path"), path);
                s.setValue(QStringLiteral("gamelist/last_selected_tid"),
                           static_cast<qulonglong>(tid));
            }
        });
}

void GameList::ApplyTreeExpansionState() {
    if (!m_isTreeMode || !tree_view || !item_model || !item_model->invisibleRootItem()) {
        return;
    }
    auto* root = item_model->invisibleRootItem();
    if (root->rowCount() == 0) {
        return;
    }
    if (auto* fav = root->child(0);
        fav && fav->type() == static_cast<int>(GameListItemType::Favorites)) {
        tree_view->setRowHidden(0, root->index(), UISettings::values.favorited_ids.isEmpty());
        tree_view->setExpanded(fav->index(), UISettings::values.favorites_expanded.GetValue());
    }
    for (int i = 0; i < root->rowCount(); ++i) {
        const auto* dir_item = root->child(i);
        if (!dir_item) {
            continue;
        }
        const auto type = dir_item->data(GameListItem::TypeRole).value<GameListItemType>();
        if (type == GameListItemType::CustomDir || type == GameListItemType::SdmcDir ||
            type == GameListItemType::UserNandDir || type == GameListItemType::SysNandDir) {
            const int dir_index = dir_item->data(GameListDir::GameDirRole).toInt();
            bool expand_dir = true;
            if (dir_index >= 0 && dir_index < UISettings::values.game_dirs.size()) {
                expand_dir = UISettings::values.game_dirs[dir_index].expanded;
            }
            tree_view->setExpanded(dir_item->index(), expand_dir);
        }
    }
}

QString GameList::GetLastFilterResultItem() const {
    return (m_isTreeMode && tree_view && tree_view->model()) ? tree_view->GetLastFilterResultItem()
                                                             : QString{};
}

void GameList::ClearFilter() {
    search_field->clear();
    OnFilterChanged();
}

void GameList::SetFilterFocus() {
    if (item_model->rowCount() > 0) {
        search_field->setFocus();
    }
}

void GameList::SetFilterVisible(bool visibility) {
    search_field->setVisible(visibility);
}

bool GameList::IsEmpty() const {
    return item_model->IsEmpty();
}

void GameList::OnPopulate() {
    if (m_currentView) {
        m_currentView->setEnabled(true);
    }

    switch (game_list_mode) {
    case Settings::GameListMode::TreeView:
        tree_view->UpdateColumnVisibility(item_model);
        break;
    case Settings::GameListMode::GridView:
        grid_view->UpdateIconSize();
        break;
    case Settings::GameListMode::CarouselView:
        carousel_view->UpdateIconSize();
        break;
    }
}

void GameList::PopulateAsync(QVector<UISettings::GameDir>& game_dirs) {
    if (m_populate_debounce_timer) {
        m_populate_debounce_timer->stop();
    }
    GameCoverLoader::Instance().InvalidateRequests();
    if (tree_view) {
        tree_view->setSortingEnabled(false);
    }
    item_model->PopulateAsync(game_dirs);
}

void GameList::SchedulePopulateAsync(int delay_ms) {
    if (!m_populate_debounce_timer) {
        PopulateAsync(UISettings::values.game_dirs);
        return;
    }
    m_populate_debounce_timer->start(delay_ms > 0 ? delay_ms : 0);
}

bool GameList::RefreshTitle(u64 program_id, bool refresh_addons) {
    if (!item_model || program_id == 0) {
        return false;
    }
    const bool updated = item_model->RefreshTitle(program_id, refresh_addons);
    if (updated && m_currentView && m_currentView->viewport()) {
        m_currentView->viewport()->update();
    }
    return updated;
}

void GameList::RefreshVisuals() {
    if (!item_model) {
        return;
    }
    item_model->NotifyAllRowsDataChanged();
    UpdateIconSizes();
    if (tree_view) {
        tree_view->doItemsLayout();
        if (tree_view->viewport()) {
            tree_view->viewport()->update();
        }
    }
    if (m_currentView && m_currentView->viewport()) {
        m_currentView->viewport()->update();
    }
}

void GameList::CancelPopulate() {
    if (m_populate_debounce_timer) {
        m_populate_debounce_timer->stop();
    }
    if (item_model) {
        item_model->CancelPopulate();
    }
}

void GameList::SaveInterfaceLayout() {
    tree_view->SaveInterfaceLayout();

    // Law 21: Persist selection and scroll position
    QSettings settings;
    auto [tid, path] = GetSelectedGameInfo();
    if (!path.isEmpty() || tid != 0) {
        settings.setValue(QStringLiteral("gamelist/last_selected_path"), path);
        settings.setValue(QStringLiteral("gamelist/last_selected_tid"), static_cast<qulonglong>(tid));
    }
    if (tree_view && tree_view->verticalScrollBar()) {
        settings.setValue(QStringLiteral("gamelist/last_scroll_pos"), tree_view->verticalScrollBar()->value());
    }
}

void GameList::LoadInterfaceLayout() {
    tree_view->LoadInterfaceLayout();
}

QStandardItemModel* GameList::GetModel() const {
    return item_model;
}

void GameList::UnloadController() {
    controller_navigation->UnloadController();
}

void GameList::ResetViewMode() {
    const auto mode = UISettings::values.game_list_mode.GetValue();
    game_list_mode = mode;

    const bool was_initialized = (m_currentView != nullptr);
    GameCoverLoader::Instance().InvalidateRequests();
    if (vertical_scroll) vertical_scroll->stop();
    if (horizontal_scroll) horizontal_scroll->stop();
    if (m_currentView) {
        if (m_currentView->viewport()) m_currentView->viewport()->removeEventFilter(this);
        layout->removeWidget(m_currentView);
    }
    disconnect(m_selection_connection);

    const bool newTreeMode = (mode != Settings::GameListMode::GridView &&
                              mode != Settings::GameListMode::CarouselView);
    m_currentView = (mode == Settings::GameListMode::GridView)
                        ? static_cast<QAbstractItemView*>(grid_view)
                        : ((mode == Settings::GameListMode::CarouselView)
                               ? static_cast<QAbstractItemView*>(carousel_view)
                               : static_cast<QAbstractItemView*>(tree_view));

    auto set_view_model = [this](QAbstractItemView* v, GameListModel* m) {
        if (v == tree_view) tree_view->SetModel(m);
        else if (v == grid_view) grid_view->SetModel(m);
        else if (v == carousel_view) carousel_view->SetModel(m);
    };
    for (QAbstractItemView* v : {static_cast<QAbstractItemView*>(tree_view),
                                 static_cast<QAbstractItemView*>(grid_view),
                                 static_cast<QAbstractItemView*>(carousel_view)}) {
        if (v && v != m_currentView) {
            v->setVisible(false);
            v->setEnabled(false);
            if (v->model() != nullptr) set_view_model(v, nullptr);
        }
    }

    const bool mode_changed = (m_isTreeMode != newTreeMode);
    m_isTreeMode = newTreeMode;
    item_model->SetFlat(!m_isTreeMode);

    if (was_initialized && mode_changed && !UISettings::values.game_dirs.empty()) {
        set_view_model(m_currentView, nullptr);
        PopulateAsync(UISettings::values.game_dirs);
    }
    if (m_currentView->model() != item_model) {
        set_view_model(m_currentView, item_model);
    }
    if (m_isTreeMode) {
        ApplyTreeExpansionState();
    }

    m_currentView->setVisible(true);
    m_currentView->setEnabled(true);
    layout->insertWidget(0, m_currentView);
    ConnectActiveViewSelection();
    if (search_field) search_field->UpdateViewMode(mode == Settings::GameListMode::GridView);

    auto* view = m_currentView->viewport();
    view->installEventFilter(this);
    if (!view->property("_stormScrollerInit").toBool()) {
        view->setProperty("_stormScrollerInit", true);
        view->grabGesture(Qt::SwipeGesture);
        view->grabGesture(Qt::PanGesture);
        QScroller::grabGesture(view, QScroller::LeftMouseButtonGesture);
        auto* scroller = QScroller::scroller(view);
        QScrollerProperties props;
        props.setScrollMetric(QScrollerProperties::HorizontalOvershootPolicy,
                              QScrollerProperties::OvershootAlwaysOff);
        props.setScrollMetric(QScrollerProperties::VerticalOvershootPolicy,
                              QScrollerProperties::OvershootAlwaysOff);
        scroller->setScrollerProperties(props);
    }

    if (was_initialized) OnFilterChanged();
}

void GameList::OnSortChanged(int mode) {
    if (item_model) {
        item_model->SortGames(mode);
        OnFilterChanged();
    }
}

void GameList::OnToggleViewMode() {
    auto current_mode = UISettings::values.game_list_mode.GetValue();
    if (current_mode == Settings::GameListMode::GridView) {
        current_mode = Settings::GameListMode::TreeView;
    } else {
        current_mode = Settings::GameListMode::GridView;
    }
    UISettings::values.game_list_mode.SetValue(current_mode);
    ResetViewMode();
    emit ViewModeChanged(current_mode);
}

void GameList::OnTextChanged(const QString& /*new_text*/) {
    OnFilterChanged();
}

void GameList::OnFilterChanged() {
    const QString edit_filter_text = search_field ? search_field->filterText().toLower() : QString{};
    const auto platform_filter = search_field ? search_field->platformFilter() : Yuzu::PlatformFilter::All;

    if (m_isTreeMode) {
        tree_view->ApplyFilter(edit_filter_text, item_model, platform_filter);
    } else if (game_list_mode == Settings::GameListMode::CarouselView && carousel_view) {
        carousel_view->ApplyFilter(edit_filter_text, item_model, platform_filter);
    } else {
        grid_view->ApplyFilter(edit_filter_text, item_model, platform_filter);
    }
}

void GameList::OnFilterCloseClicked() {
    main_window->filterBarSetChecked(false);
}

void GameList::OnPopulatingCompleted(const QStringList& watch_list) {
    if (m_isTreeMode && tree_view) {
        tree_view->setSortingEnabled(true);
    }
    emit ShowList(!item_model->IsEmpty());

    ApplyTreeExpansionState();

    // Watcher updates (normalize paths and never watch internal emulator cache/log/NAND dirs)
    auto* watcher = item_model->GetWatcher();
    if (watcher) {
        const QSignalBlocker blocker(watcher);
        const auto current_watch_list = watcher->directories();

        auto is_removable_win_path = [](const QString& p) -> bool {
#ifdef _WIN32
            if (p.size() >= 2 && p[1] == QLatin1Char(':')) {
                const wchar_t drv[4] = {static_cast<wchar_t>(p[0].unicode()), L':', L'\\', L'\0'};
                return GetDriveTypeW(drv) == DRIVE_REMOVABLE;
            }
#else
            Q_UNUSED(p);
#endif
            return false;
        };

        QStringList filtered_watch;
        filtered_watch.reserve(watch_list.size());
        for (const auto& path : std::as_const(watch_list)) {
            const QString clean = QDir::cleanPath(path);
            if (!clean.isEmpty() && !filtered_watch.contains(clean) &&
                !GameListDirUtil::IsInternalEmulatorPath(clean) && !is_removable_win_path(clean)) {
                filtered_watch.emplaceBack(clean);
            }
        }

        constexpr qsizetype LIMIT_WATCH_DIRECTORIES = 5000;
        QStringList to_remove, to_add;
        for (const auto& path : std::as_const(current_watch_list)) {
            if (!filtered_watch.contains(QDir::cleanPath(path))) {
                to_remove.emplaceBack(path);
            }
        }
        if (!to_remove.isEmpty()) {
            watcher->removePaths(to_remove);
        }
        for (const auto& path : std::as_const(filtered_watch)) {
            if (!current_watch_list.contains(path)) {
                to_add.emplaceBack(path);
            }
        }
        if (!to_add.isEmpty()) {
            const qsizetype len = (std::min)(to_add.size(), LIMIT_WATCH_DIRECTORIES);
            watcher->addPaths(to_add.mid(0, len));
        }
    }

    m_currentView->setEnabled(true);

    int children_total = 0;
    if (m_isTreeMode) {
        for (int i = 1; i < item_model->rowCount() - 1; ++i) {
            if (auto* folder = item_model->item(i, 0)) {
                children_total += folder->rowCount();
            }
        }
    } else {
        for (int i = 0; i < item_model->rowCount(); ++i) {
            const auto* it = item_model->item(i, 0);
            if (it && it->data(GameListItem::TypeRole).value<GameListItemType>() == GameListItemType::Game) {
                ++children_total;
            }
        }
    }

    if (!m_initial_selection_done && children_total > 0) {
        search_field->setFocus();
    }

    if (m_isTreeMode && tree_view && tree_view->header()) {
        item_model->sort(tree_view->header()->sortIndicatorSection(),
                         tree_view->header()->sortIndicatorOrder());
    } else {
        item_model->sort(0, Qt::AscendingOrder);
    }

    const bool filter_active = search_field &&
        (!search_field->filterText().isEmpty() ||
         search_field->platformFilter() != Yuzu::PlatformFilter::All);
    if (filter_active) {
        OnFilterChanged();
    } else {
        search_field->setFilterResult(children_total, children_total);
    }

    // Preserve current selection/scroll on background refreshes; restore from QSettings only on startup
    auto [cur_tid, cur_path] = GetSelectedGameInfo();
    const int cur_scroll = (m_currentView && m_currentView->verticalScrollBar())
                               ? m_currentView->verticalScrollBar()->value()
                               : 0;
    QSettings settings;
    const QString target_path = (!cur_path.isEmpty() || m_initial_selection_done)
                                    ? cur_path
                                    : settings.value(QStringLiteral("gamelist/last_selected_path")).toString();
    const u64 target_tid = (cur_tid != 0 || m_initial_selection_done)
                               ? cur_tid
                               : settings.value(QStringLiteral("gamelist/last_selected_tid"), 0).toULongLong();
    const int target_scroll = m_initial_selection_done
                                  ? cur_scroll
                                  : settings.value(QStringLiteral("gamelist/last_scroll_pos"), 0).toInt();

    QModelIndex target_idx = FindGameIndex(item_model, target_path, target_tid);
    if (!target_idx.isValid()) {
        target_idx = FindFirstGameIndex(item_model);
    }

    if (target_idx.isValid() && m_currentView && m_currentView->selectionModel()) {
        m_currentView->selectionModel()->setCurrentIndex(
            target_idx, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        m_currentView->setCurrentIndex(target_idx);
        if (!m_initial_selection_done) {
            m_currentView->scrollTo(target_idx, QAbstractItemView::EnsureVisible);
        }
        const auto sel = target_idx.sibling(target_idx.row(), 0);
        if (sel.data(GameListItem::TypeRole).value<GameListItemType>() == GameListItemType::Game) {
            emit GameSelected(sel.data(GameListItemPath::ProgramIdRole).toULongLong(),
                              sel.data(GameListItemPath::FullPathRole).toString());
        }
    }

    if (m_currentView && m_currentView->verticalScrollBar() && target_scroll > 0) {
        m_currentView->verticalScrollBar()->setValue(target_scroll);
    }
    m_initial_selection_done = true;
    m_last_diagnostics = item_model->GetLastDiagnostics();
    UpdateGameListDiagBanner(this, layout, m_empty_diag_banner, m_last_diagnostics, children_total);
    if (auto* ph = main_window ? main_window->findChild<GameListPlaceholder*>() : nullptr) ph->SetDiagnostics(m_last_diagnostics);
    if (children_total == 0 && m_last_diagnostics.configured_dirs > 0) emit StatusMessage(FormatDirDiagnosticMessage(m_last_diagnostics));
    emit PopulatingCompleted();
}

void GameList::RefreshGameDirectory() {
    item_model->RefreshGameDirectory();
}

void GameList::RefreshExternalContent() {
    item_model->RefreshExternalContent();
}

void GameList::UpdateIconSizes() {
    switch (game_list_mode) {
    case Settings::GameListMode::GridView:
        grid_view->UpdateIconSize();
        break;
    case Settings::GameListMode::CarouselView:
        carousel_view->UpdateIconSize();
        break;
    case Settings::GameListMode::TreeView:
        if (tree_view) {
            tree_view->SyncIconSize();
            tree_view->doItemsLayout();
            tree_view->ScheduleAdjustColumnsToViewport();
            if (tree_view->viewport()) {
                tree_view->viewport()->update();
            }
        }
        break;
    }
}

void GameList::ValidateEntry(const QModelIndex& item) {
    if (system.IsPoweredOn()) {
        return;
    }
    const auto selected = item.sibling(item.row(), 0);

    switch (selected.data(GameListItem::TypeRole).value<GameListItemType>()) {
    case GameListItemType::Game: {
        const QString file_path = selected.data(GameListItemPath::FullPathRole).toString();
        if (file_path.isEmpty())
            return;
        const QFileInfo file_info(file_path);
        if (!file_info.exists())
            return;

        if (file_info.isDir()) {
            const QDir dir{file_path};
            const QStringList matching_main = dir.entryList({QStringLiteral("main")}, QDir::Files);
            if (matching_main.size() == 1) {
                emit GameChosen(dir.path() + QDir::separator() + matching_main[0]);
            }
            return;
        }

        const auto title_id = selected.data(GameListItemPath::ProgramIdRole).toULongLong();

        search_field->clear();
        emit GameChosen(file_path, title_id);
        break;
    }
    case GameListItemType::AddDir:
        emit AddDirectory();
        break;
    default:
        break;
    }
}

void GameList::ToggleFavorite(u64 program_id) {
    item_model->ToggleFavorite(program_id);

    if (UISettings::values.favorited_ids.contains(program_id)) {
        const bool filter_active = search_field &&
            (!search_field->filterText().isEmpty() ||
             search_field->platformFilter() != Yuzu::PlatformFilter::All);
        tree_view->setRowHidden(0, item_model->invisibleRootItem()->index(), filter_active);
        item_model->sort(tree_view->header()->sortIndicatorSection(),
                         tree_view->header()->sortIndicatorOrder());
    } else {
        if (UISettings::values.favorited_ids.size() == 0) {
            tree_view->setRowHidden(0, item_model->invisibleRootItem()->index(), true);
        }
    }
}

void GameList::PopupContextMenu(const QPoint& menu_location) {
    const auto gl_lang = [](const QString& ru, const QString& en, const QString& zh,
                            const QString& ja, const QString& ko, const QString& de,
                            const QString& fr, const QString& es, const QString& ar) -> QString {
        std::string lang = UISettings::values.language.GetValue();
        if (lang.empty()) {
            lang = QLocale::system().name().toStdString();
        }
        if (lang.rfind("ru", 0) == 0) return ru;
        if (lang.rfind("zh", 0) == 0) return zh;
        if (lang.rfind("ja", 0) == 0) return ja;
        if (lang.rfind("ko", 0) == 0) return ko;
        if (lang.rfind("de", 0) == 0) return de;
        if (lang.rfind("fr", 0) == 0) return fr;
        if (lang.rfind("es", 0) == 0) return es;
        if (lang.rfind("ar", 0) == 0) return ar;
        return en;
    };

    QModelIndex item = m_currentView->indexAt(menu_location);
    if (!item.isValid()) {
        if (m_isTreeMode)
            return;

        QMenu blank_menu;
        std::string lang = UISettings::values.language.GetValue();
        if (lang.empty()) {
            lang = QLocale::system().name().toStdString();
        }
        const QString add_dir_text = (lang.rfind("ru", 0) == 0)
                                         ? QStringLiteral("Добавить папку с играми...")
                                         : tr("&Add New Game Directory");
        QAction* addGameDirAction = blank_menu.addAction(add_dir_text);

        connect(addGameDirAction, &QAction::triggered, this, &GameList::AddDirectory);
        blank_menu.exec(m_currentView->viewport()->mapToGlobal(menu_location));
        return;
    }

    const auto selected = item.sibling(item.row(), 0);
    if (m_currentView && m_currentView->selectionModel()) {
        m_currentView->selectionModel()->setCurrentIndex(selected, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    }

    QMenu context_menu;
    switch (selected.data(GameListItem::TypeRole).value<GameListItemType>()) {
    case GameListItemType::Game: {
        const u64 pid = selected.data(GameListItemPath::ProgramIdRole).toULongLong();
        const QString gpath = selected.data(GameListItemPath::FullPathRole).toString();
        emit GameSelected(pid, gpath);
        AddGamePopup(context_menu, pid, gpath.toStdString());
        break;
    }
    case GameListItemType::CustomDir:
        AddPermDirPopup(context_menu, selected);
        AddCustomDirPopup(context_menu, selected);
        break;
    case GameListItemType::SdmcDir:
    case GameListItemType::UserNandDir:
    case GameListItemType::SysNandDir:
        AddPermDirPopup(context_menu, selected);
        break;
    case GameListItemType::Favorites:
        AddFavoritesPopup(context_menu);
        break;
    default:
        break;
    }
    context_menu.exec(m_currentView->viewport()->mapToGlobal(menu_location));
}

void GameList::AddGamePopup(QMenu& context_menu, u64 program_id, const std::string& path) {
    std::string cur_lang = UISettings::values.language.GetValue();
    if (cur_lang.empty()) {
        cur_lang = QLocale::system().name().toStdString();
    }
    const bool is_ru = (cur_lang.rfind("ru", 0) == 0);
    const auto item_tr = [&](const QString& prefix, const char* en_source, const QString& ru_text) -> QString {
        if (is_ru) {
            return prefix + ru_text;
        }
        return prefix + tr(en_source);
    };
    const auto storm_tr = [&](const QString& ru, const QString& en, const QString& zh,
                              const QString& ja, const QString& ko, const QString& de,
                              const QString& fr, const QString& es, const QString& ar) -> QString {
        if (is_ru) return ru;
        if (cur_lang.rfind("zh", 0) == 0) return zh;
        if (cur_lang.rfind("ja", 0) == 0) return ja;
        if (cur_lang.rfind("ko", 0) == 0) return ko;
        if (cur_lang.rfind("de", 0) == 0) return de;
        if (cur_lang.rfind("fr", 0) == 0) return fr;
        if (cur_lang.rfind("es", 0) == 0) return es;
        if (cur_lang.rfind("ar", 0) == 0) return ar;
        const QString ml = StormLookupMultiLang(en, cur_lang);
        if (!ml.isEmpty()) return ml;
        return en;
    };

    enum class ContextVectorIcon {
        Star,
        Play,
        Fast,
        Save,
        Sync,
        Puzzle,
        Bolt,
        Link,
        Trash,
        Clock,
        Package,
        Search,
        Copy,
        Sparkle,
        Shield,
        FolderMod,
        Shortcut,
        Reset,
    };

    const auto make_vector_icon = [](ContextVectorIcon type, const QColor& override_color = QColor()) -> QIcon {
        if (!override_color.isValid()) {
            switch (type) {
            case ContextVectorIcon::Star:    return StormIcons::Get(StormIcons::IconId::StarFavorite, 18);
            case ContextVectorIcon::Play:    return StormIcons::Get(StormIcons::IconId::Play, 18);
            case ContextVectorIcon::Save:    return StormIcons::Get(StormIcons::IconId::SaveDisk, 18);
            case ContextVectorIcon::Sync:    return StormIcons::Get(StormIcons::IconId::CloudSync, 18);
            case ContextVectorIcon::Puzzle:  return StormIcons::Get(StormIcons::IconId::Mods, 18);
            case ContextVectorIcon::Bolt:    return StormIcons::Get(StormIcons::IconId::BoltLightning, 18);
            case ContextVectorIcon::Trash:   return StormIcons::Get(StormIcons::IconId::TrashDelete, 18);
            case ContextVectorIcon::Package: return StormIcons::Get(StormIcons::IconId::PackageBox, 18);
            case ContextVectorIcon::Search:  return StormIcons::Get(StormIcons::IconId::Search, 18);
            case ContextVectorIcon::Shield:  return StormIcons::Get(StormIcons::IconId::ShieldCheck, 18);
            case ContextVectorIcon::Reset:   return StormIcons::Get(StormIcons::IconId::Refresh, 18);
            default: break;
            }
        }

        const qreal dpr = QApplication::primaryScreen() ? QApplication::primaryScreen()->devicePixelRatio() : 1.0;
        const int px = static_cast<int>(std::ceil(18.0 * dpr));
        QPixmap pixmap(px, px);
        pixmap.setDevicePixelRatio(dpr);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);

        // Vibrant standalone vector color palette matching the top menu bar
        QColor accent = override_color;
        if (!accent.isValid()) {
            switch (type) {
            case ContextVectorIcon::Fast:      accent = QColor(38, 198, 218);  break;
            case ContextVectorIcon::Link:      accent = QColor(121, 134, 203); break;
            case ContextVectorIcon::Clock:     accent = QColor(38, 198, 218);  break;
            case ContextVectorIcon::Copy:      accent = QColor(66, 165, 245);  break;
            case ContextVectorIcon::Sparkle:   accent = QColor(236, 64, 122);  break;
            case ContextVectorIcon::FolderMod: accent = QColor(186, 104, 200); break;
            case ContextVectorIcon::Shortcut:  accent = QColor(38, 198, 218);  break;
            default:                           accent = QColor(56, 189, 248);  break;
            }
        }
        const auto fill_alpha = [&](int alpha) {
            QColor c = accent;
            c.setAlpha(alpha);
            return c;
        };

        QPen pen(accent, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);

        switch (type) {
        case ContextVectorIcon::Fast: {
            QPainterPath p1, p2;
            p1.moveTo(4.5, 5.0); p1.lineTo(9.5, 9.0); p1.lineTo(4.5, 13.0); p1.closeSubpath();
            p2.moveTo(9.5, 5.0); p2.lineTo(14.5, 9.0); p2.lineTo(9.5, 13.0); p2.closeSubpath();
            painter.setBrush(fill_alpha(140));
            painter.drawPath(p1);
            painter.drawPath(p2);
            break;
        }
        case ContextVectorIcon::Link: {
            painter.drawRoundedRect(QRectF(3.5, 6.5, 6.5, 5.0), 2.5, 2.5);
            painter.drawRoundedRect(QRectF(8.0, 6.5, 6.5, 5.0), 2.5, 2.5);
            painter.drawLine(QPointF(7.0, 9.0), QPointF(11.0, 9.0));
            break;
        }
        case ContextVectorIcon::Clock: {
            painter.setBrush(fill_alpha(40));
            painter.drawEllipse(QPointF(9.0, 9.0), 5.5, 5.5);
            painter.drawLine(QPointF(9.0, 9.0), QPointF(9.0, 5.5));
            painter.drawLine(QPointF(9.0, 9.0), QPointF(12.0, 9.0));
            break;
        }
        case ContextVectorIcon::Copy: {
            painter.setBrush(fill_alpha(40));
            painter.drawRoundedRect(QRectF(6.0, 3.5, 8.0, 9.5), 1.0, 1.0);
            painter.drawRoundedRect(QRectF(4.0, 5.5, 8.0, 9.5), 1.0, 1.0);
            break;
        }
        case ContextVectorIcon::Sparkle: {
            QPainterPath path;
            const qreal cx = 9.0, cy = 9.0;
            path.moveTo(cx, cy - 6.5);
            path.quadTo(cx, cy, cx + 6.5, cy);
            path.quadTo(cx, cy, cx, cy + 6.5);
            path.quadTo(cx, cy, cx - 6.5, cy);
            path.quadTo(cx, cy, cx, cy - 6.5);
            painter.setBrush(fill_alpha(150));
            painter.drawPath(path);
            break;
        }
        case ContextVectorIcon::FolderMod: {
            QPainterPath path;
            path.moveTo(2.5, 4.5); path.lineTo(6.8, 4.5); path.lineTo(8.2, 6.2);
            path.lineTo(15.5, 6.2); path.lineTo(15.5, 14.5); path.lineTo(2.5, 14.5);
            path.closeSubpath();
            painter.setBrush(fill_alpha(50));
            painter.drawPath(path);
            QPolygonF dia;
            dia << QPointF(9.0, 8.2) << QPointF(11.3, 10.5) << QPointF(9.0, 12.8) << QPointF(6.7, 10.5);
            painter.setBrush(accent);
            painter.drawPolygon(dia);
            break;
        }
        case ContextVectorIcon::Shortcut: {
            painter.drawLine(QPointF(9.5, 3.5), QPointF(3.5, 3.5));
            painter.drawLine(QPointF(3.5, 3.5), QPointF(3.5, 14.5));
            painter.drawLine(QPointF(3.5, 14.5), QPointF(14.5, 14.5));
            painter.drawLine(QPointF(14.5, 14.5), QPointF(14.5, 8.5));
            painter.drawLine(QPointF(8.2, 9.8), QPointF(14.8, 3.2));
            painter.drawLine(QPointF(11.0, 3.2), QPointF(14.8, 3.2));
            painter.drawLine(QPointF(14.8, 3.2), QPointF(14.8, 7.0));
            break;
        }
        default:
            break;
        }

        return QIcon(pixmap);
    };

    QAction* properties = context_menu.addAction(item_tr(QString(), "Configure Game", QStringLiteral("Настройки игры...")));
    properties->setIcon(StormIcons::Get(StormIcons::IconId::CustomizeGear, 18));
    const bool is_fav = UISettings::values.favorited_ids.contains(program_id);
    QAction* favorite = context_menu.addAction(
        is_fav ? item_tr(QString(), "Favorite", QStringLiteral("В избранном (убрать)"))
               : item_tr(QString(), "Favorite", QStringLiteral("Добавить в избранное")));
    favorite->setIcon(make_vector_icon(ContextVectorIcon::Star));
    context_menu.addSeparator();
    QAction* start_game = context_menu.addAction(item_tr(QString(), "Start Game", QStringLiteral("Запустить игру")));
    start_game->setIcon(make_vector_icon(ContextVectorIcon::Play));
    QAction* start_game_global =
        context_menu.addAction(item_tr(QString(), "Start Game without Custom Configuration", QStringLiteral("Запустить со стандартными настройками")));
    start_game_global->setIcon(make_vector_icon(ContextVectorIcon::Fast));
    context_menu.addSeparator();
    QAction* open_save_location = context_menu.addAction(item_tr(QString(), "Open Save Data Location", QStringLiteral("Открыть папку сохранений")));
    open_save_location->setIcon(make_vector_icon(ContextVectorIcon::Save));
    QAction* sync_save = context_menu.addAction(storm_tr(
        QStringLiteral("Синхронизация сохранений (STORM SAVE SYNC)..."), QStringLiteral("Save Data Sync (STORM SAVE SYNC)..."),
        QStringLiteral("存档同步 (STORM SAVE SYNC)..."), QStringLiteral("セーブデータ同期 (STORM SAVE SYNC)..."),
        QStringLiteral("세이브 데이터 동기화 (STORM SAVE SYNC)..."), QStringLiteral("Speicherdaten-Synchronisation (STORM SAVE SYNC)..."),
        QStringLiteral("Synchronisation des sauvegardes (STORM SAVE SYNC)..."), QStringLiteral("Sincronización de partidas (STORM SAVE SYNC)..."),
        QStringLiteral("مزامنة بيانات الحفظ (STORM SAVE SYNC)...")));
    sync_save->setIcon(make_vector_icon(ContextVectorIcon::Sync));
    QAction* open_mod_location = context_menu.addAction(item_tr(QString(), "Open Mod Data Location", QStringLiteral("Открыть папку модов")));
    open_mod_location->setIcon(make_vector_icon(ContextVectorIcon::FolderMod));
    QAction* open_transferable_shader_cache =
        context_menu.addAction(item_tr(QString(), "Open Transferable Pipeline Cache", QStringLiteral("Открыть кэш шейдеров")));
    open_transferable_shader_cache->setIcon(make_vector_icon(ContextVectorIcon::Bolt));
    QMenu* nxspack_menu = context_menu.addMenu(storm_tr(
        QStringLiteral("Пакет шейдеров Vulkan (.nxspack)"), QStringLiteral("Portable Shader Pack (.nxspack)"),
        QStringLiteral("便携着色器包 (.nxspack)"), QStringLiteral("ポータブルシェーダーパック (.nxspack)"),
        QStringLiteral("포터블 셰이더 팩 (.nxspack)"), QStringLiteral("Portables Shader-Paket (.nxspack)"),
        QStringLiteral("Pack de shaders portable (.nxspack)"), QStringLiteral("Paquete portátil de shaders (.nxspack)"),
        QStringLiteral("حزمة المظللات المحمولة (.nxspack)")));
    nxspack_menu->setIcon(make_vector_icon(ContextVectorIcon::Bolt));
    QAction* export_nxspack = nxspack_menu->addAction(storm_tr(
        QStringLiteral("Экспортировать .nxspack..."), QStringLiteral("Export .nxspack..."),
        QStringLiteral("导出 .nxspack..."), QStringLiteral(".nxspack をエクスポート..."),
        QStringLiteral(".nxspack 내보내기..."), QStringLiteral(".nxspack exportieren..."),
        QStringLiteral("Exporter .nxspack..."), QStringLiteral("Exportar .nxspack..."),
        QStringLiteral("تصدير .nxspack...")));
    QAction* import_nxspack = nxspack_menu->addAction(storm_tr(
        QStringLiteral("Импортировать .nxspack (заменить)..."), QStringLiteral("Import .nxspack (Replace)..."),
        QStringLiteral("导入 .nxspack (替换)..."), QStringLiteral(".nxspack をインポート (置換)..."),
        QStringLiteral(".nxspack 가져오기 (교체)..."), QStringLiteral(".nxspack importieren (Ersetzen)..."),
        QStringLiteral("Importer .nxspack (Remplacer)..."), QStringLiteral("Importar .nxspack (Reemplazar)..."),
        QStringLiteral("استيراد .nxspack (استبدال)...")));
    QAction* merge_nxspack = nxspack_menu->addAction(storm_tr(
        QStringLiteral("Объединить с .nxspack..."), QStringLiteral("Merge with .nxspack..."),
        QStringLiteral("合并 .nxspack..."), QStringLiteral(".nxspack と統合..."),
        QStringLiteral(".nxspack 병합..."), QStringLiteral("Mit .nxspack zusammenführen..."),
        QStringLiteral("Fusionner avec .nxspack..."), QStringLiteral("Combinar con .nxspack..."),
        QStringLiteral("دمج مع .nxspack...")));
    QAction* ryujinx = context_menu.addAction(item_tr(QString(), "Link to Ryujinx", QStringLiteral("Связать с Ryujinx")));
    ryujinx->setIcon(make_vector_icon(ContextVectorIcon::Link));
    context_menu.addSeparator();
    QMenu* remove_menu = context_menu.addMenu(item_tr(QString(), "Remove", QStringLiteral("Удалить")));
    remove_menu->setIcon(make_vector_icon(ContextVectorIcon::Trash));
    QAction* remove_update = remove_menu->addAction(item_tr(QString(), "Remove Installed Update", QStringLiteral("Удалить установленное обновление")));
    QAction* remove_dlc = remove_menu->addAction(item_tr(QString(), "Remove All Installed DLC", QStringLiteral("Удалить все установленные DLC")));
    QAction* remove_custom_config = remove_menu->addAction(item_tr(QString(), "Remove Custom Configuration", QStringLiteral("Удалить индивидуальные настройки")));
    QAction* remove_cache_storage = remove_menu->addAction(item_tr(QString(), "Remove Cache Storage", QStringLiteral("Очистить хранилище кэша")));
    QAction* remove_gl_shader_cache = remove_menu->addAction(item_tr(QString(), "Remove OpenGL Pipeline Cache", QStringLiteral("Удалить кэш шейдеров OpenGL")));
    QAction* remove_vk_shader_cache = remove_menu->addAction(item_tr(QString(), "Remove Vulkan Pipeline Cache", QStringLiteral("Удалить кэш шейдеров Vulkan")));
    remove_menu->addSeparator();
    QAction* remove_shader_cache = remove_menu->addAction(item_tr(QString(), "Remove All Pipeline Caches", QStringLiteral("Удалить все кэши шейдеров")));
    QAction* remove_all_content = remove_menu->addAction(item_tr(QString(), "Remove All Installed Contents", QStringLiteral("Удалить весь установленный контент")));
    QMenu* play_time_menu = context_menu.addMenu(item_tr(QString(), "Manage Play Time", QStringLiteral("Управление временем игры")));
    play_time_menu->setIcon(make_vector_icon(ContextVectorIcon::Clock));
    QAction* set_play_time = play_time_menu->addAction(item_tr(QString(), "Edit Play Time Data", QStringLiteral("Изменить время игры...")));
    QAction* remove_play_time_data = play_time_menu->addAction(item_tr(QString(), "Remove Play Time Data", QStringLiteral("Сбросить время игры")));
    QMenu* dump_romfs_menu = context_menu.addMenu(item_tr(QString(), "Dump RomFS", QStringLiteral("Дамп RomFS")));
    dump_romfs_menu->setIcon(make_vector_icon(ContextVectorIcon::Package));
    QAction* dump_romfs = dump_romfs_menu->addAction(item_tr(QString(), "Dump RomFS", QStringLiteral("Дамп RomFS")));
    QAction* dump_romfs_sdmc = dump_romfs_menu->addAction(item_tr(QString(), "Dump RomFS to SDMC", QStringLiteral("Дамп RomFS на SD-карту")));
    QAction* verify_integrity = context_menu.addAction(item_tr(QString(), "Verify Integrity", QStringLiteral("Проверить целостность")));
    verify_integrity->setIcon(make_vector_icon(ContextVectorIcon::Search));
    QAction* copy_tid = context_menu.addAction(item_tr(QString(), "Copy Title ID to Clipboard", QStringLiteral("Скопировать Title ID в буфер обмена")));
    copy_tid->setIcon(make_vector_icon(ContextVectorIcon::Copy));
#if !defined(__APPLE__)
    QMenu* shortcut_menu = context_menu.addMenu(item_tr(QString(), "Create Shortcut", QStringLiteral("Создать ярлык")));
    shortcut_menu->setIcon(make_vector_icon(ContextVectorIcon::Shortcut));
    QAction* create_desktop_shortcut = shortcut_menu->addAction(item_tr(QString(), "Add to Desktop", QStringLiteral("На рабочий стол")));
    QAction* create_applications_menu_shortcut =
        shortcut_menu->addAction(item_tr(QString(), "Add to Applications Menu", QStringLiteral("В меню приложений")));
#endif
    context_menu.addSeparator();
    QAction* mod_manager_action = context_menu.addAction(storm_tr(
        QStringLiteral("Менеджер модов..."), QStringLiteral("Mod Manager..."), QStringLiteral("模组管理器..."),
        QStringLiteral("Mod マネージャー..."), QStringLiteral("모드 매니저..."), QStringLiteral("Mod-Manager..."),
        QStringLiteral("Gestionnaire de mods..."), QStringLiteral("Gestor de mods..."), QStringLiteral("مدير التعديلات...")));
    mod_manager_action->setIcon(make_vector_icon(ContextVectorIcon::Puzzle));
    QAction* cheats_action = context_menu.addAction(storm_tr(
        QStringLiteral("Чит-коды..."), QStringLiteral("Cheats..."), QStringLiteral("金手指 / 作弊码..."),
        QStringLiteral("チートコード..."), QStringLiteral("치트 코드..."), QStringLiteral("Cheats..."),
        QStringLiteral("Codes de triche..."), QStringLiteral("Trucos..."), QStringLiteral("رموز الغش...")));
    cheats_action->setIcon(make_vector_icon(ContextVectorIcon::Sparkle));
    QAction* game_fix_action = nullptr;
    if (Core::GameFixDatabase::GetProfileByTitleOrPath(program_id, path) != nullptr) {
        game_fix_action = context_menu.addAction(storm_tr(
            QStringLiteral("Авто-исправление игры..."), QStringLiteral("Game Auto-Fix..."), QStringLiteral("游戏自动修复..."),
            QStringLiteral("ゲーム自動修復..."), QStringLiteral("게임 자동 수정..."), QStringLiteral("Spiel-Auto-Korrektur..."),
            QStringLiteral("Correction automatique du jeu..."), QStringLiteral("Corrección automática del juego..."), QStringLiteral("الإصلاح التلقائي للعبة...")));
        game_fix_action->setIcon(make_vector_icon(ContextVectorIcon::Shield));
    }
    // properties action moved to top of context menu per Item 21
    QAction* reset_game_settings = context_menu.addAction(storm_tr(
        QStringLiteral("Сбросить настройки игры на стандартные"), QStringLiteral("Reset Per-Game Settings to Defaults"),
        QStringLiteral("重置游戏独立设置为默认值"), QStringLiteral("ゲーム個別設定をデフォルトにリセット"),
        QStringLiteral("게임별 설정을 기본값으로 초기화"), QStringLiteral("Spielspezifische Einstellungen zurücksetzen"),
        QStringLiteral("Réinitialiser les paramètres du jeu par défaut"), QStringLiteral("Restablecer configuración del juego a valores predeterminados"),
        QStringLiteral("إعادة تعيين إعدادات اللعبة إلى الافتراضية")));
    reset_game_settings->setIcon(make_vector_icon(ContextVectorIcon::Reset));

    favorite->setVisible(program_id != 0);
    reset_game_settings->setVisible(program_id != 0);
    mod_manager_action->setVisible(program_id != 0);
    cheats_action->setVisible(program_id != 0);
    open_save_location->setVisible(program_id != 0);
    sync_save->setVisible(program_id != 0);
    open_mod_location->setVisible(program_id != 0);
    open_transferable_shader_cache->setVisible(program_id != 0);
    nxspack_menu->menuAction()->setVisible(program_id != 0);
    remove_update->setVisible(program_id != 0);
    remove_dlc->setVisible(program_id != 0);
    remove_gl_shader_cache->setVisible(program_id != 0);
    remove_vk_shader_cache->setVisible(program_id != 0);
    remove_shader_cache->setVisible(program_id != 0);
    remove_all_content->setVisible(program_id != 0);

    connect(mod_manager_action, &QAction::triggered, this, [this, program_id, path]() {
        emit OpenModManagerRequested(program_id, QString::fromStdString(path));
    });
    connect(cheats_action, &QAction::triggered, this, [this, program_id, path]() {
        emit OpenCheatsRequested(program_id, QString::fromStdString(path));
    });
    if (game_fix_action) {
        connect(game_fix_action, &QAction::triggered, this, [this, program_id, path]() {
            emit OpenGameFixRequested(program_id, QString::fromStdString(path));
        });
    }
    connect(reset_game_settings, &QAction::triggered, this, [this, program_id, path, storm_tr]() {
        const auto file_path_hash = Common::CityHash64(path.data(), path.size());
        const auto specific_config = fmt::format("{:016X}_{:016X}", program_id, file_path_hash);
        const auto legacy_config = fmt::format("{:016X}", program_id);
        const auto custom_path = Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "custom";
        std::error_code ec;
        std::filesystem::remove(custom_path / (specific_config + ".ini"), ec);
        std::filesystem::remove(custom_path / (legacy_config + ".ini"), ec);
        QMessageBox::information(
            this,
            storm_tr(QStringLiteral("Сброс настроек"), QStringLiteral("Reset Settings"),
                     QStringLiteral("重置设置"), QStringLiteral("設定のリセット"),
                     QStringLiteral("설정 초기화"), QStringLiteral("Einstellungen zurücksetzen"),
                     QStringLiteral("Réinitialiser les paramètres"), QStringLiteral("Restablecer configuración"),
                     QStringLiteral("إعادة ضبط الإعدادات")),
            storm_tr(QStringLiteral("Персональные настройки игры сброшены на стандартные.\nИгра будет ориентироваться на глобальные настройки эмулятора."),
                     QStringLiteral("Per-game custom settings have been reset to defaults.\nThe game will now use the global emulator settings."),
                     QStringLiteral("游戏的自定义设置已恢复为默认值。\n游戏现在将使用模拟器的全局设置。"),
                     QStringLiteral("ゲーム個別の設定がデフォルトにリセットされました。\n今後はエミュレータの全体設定が使用されます。"),
                     QStringLiteral("게임의 사용자 지정 설정이 기본값으로 초기화되었습니다.\n이제 에뮬레이터의 전역 설정을 사용합니다."),
                     QStringLiteral("Die spielspezifischen Einstellungen wurden zurückgesetzt.\nDas Spiel verwendet nun die globalen Emulator-Einstellungen."),
                     QStringLiteral("Les paramètres personnalisés du jeu ont été réinitialisés.\nLe jeu utilisera désormais les paramètres globaux de l'émulateur."),
                     QStringLiteral("La configuración personalizada del juego se ha restablecido.\nEl juego usará ahora la configuración global del emulador."),
                     QStringLiteral("تمت إعادة تعيين الإعدادات المخصصة للعبة إلى الوضع الافتراضي.\nستستخدم اللعبة الآن الإعدادات العامة للمحاكي.")));
    });
    connect(favorite, &QAction::triggered, this,
            [this, program_id]() { ToggleFavorite(program_id); });
    connect(open_save_location, &QAction::triggered, this, [this, program_id, path]() {
        emit OpenFolderRequested(program_id, GameListOpenTarget::SaveData, path);
    });
    connect(sync_save, &QAction::triggered, this, [this, program_id]() {
        emit OpenSaveSyncRequested(program_id);
    });
    connect(start_game, &QAction::triggered, this,
            [this, path]() { emit BootGame(QString::fromStdString(path), StartGameType::Normal); });
    connect(start_game_global, &QAction::triggered, this,
            [this, path]() { emit BootGame(QString::fromStdString(path), StartGameType::Global); });
    connect(open_mod_location, &QAction::triggered, this, [this, program_id, path]() {
        emit OpenFolderRequested(program_id, GameListOpenTarget::ModData, path);
    });
    connect(open_transferable_shader_cache, &QAction::triggered, this,
            [this, program_id]() { emit OpenTransferableShaderCacheRequested(program_id); });
    connect(export_nxspack, &QAction::triggered, this,
            [this, program_id]() { emit ExportNxspackRequested(program_id); });
    connect(import_nxspack, &QAction::triggered, this,
            [this, program_id]() { emit ImportNxspackRequested(program_id, false); });
    connect(merge_nxspack, &QAction::triggered, this,
            [this, program_id]() { emit ImportNxspackRequested(program_id, true); });
    connect(remove_all_content, &QAction::triggered, this, [this, program_id]() {
        emit RemoveInstalledEntryRequested(program_id, QtCommon::Game::InstalledEntryType::Game);
    });
    connect(remove_update, &QAction::triggered, this, [this, program_id]() {
        emit RemoveInstalledEntryRequested(program_id, QtCommon::Game::InstalledEntryType::Update);
    });
    connect(remove_dlc, &QAction::triggered, this, [this, program_id]() {
        emit RemoveInstalledEntryRequested(program_id,
                                           QtCommon::Game::InstalledEntryType::AddOnContent);
    });
    connect(remove_gl_shader_cache, &QAction::triggered, this, [this, program_id, path]() {
        emit RemoveFileRequested(program_id, QtCommon::Game::GameListRemoveTarget::GlShaderCache,
                                 path);
    });
    connect(remove_vk_shader_cache, &QAction::triggered, this, [this, program_id, path]() {
        emit RemoveFileRequested(program_id, QtCommon::Game::GameListRemoveTarget::VkShaderCache,
                                 path);
    });
    connect(remove_shader_cache, &QAction::triggered, this, [this, program_id, path]() {
        emit RemoveFileRequested(program_id, QtCommon::Game::GameListRemoveTarget::AllShaderCache,
                                 path);
    });
    connect(remove_custom_config, &QAction::triggered, this, [this, program_id, path]() {
        emit RemoveFileRequested(program_id,
                                 QtCommon::Game::GameListRemoveTarget::CustomConfiguration, path);
    });
    connect(set_play_time, &QAction::triggered, this,
            [this, program_id]() { emit SetPlayTimeRequested(program_id); });
    connect(remove_play_time_data, &QAction::triggered, this,
            [this, program_id]() { emit RemovePlayTimeRequested(program_id); });
    connect(remove_cache_storage, &QAction::triggered, this, [this, program_id, path] {
        emit RemoveFileRequested(program_id, QtCommon::Game::GameListRemoveTarget::CacheStorage,
                                 path);
    });
    connect(dump_romfs, &QAction::triggered, this, [this, program_id, path]() {
        emit DumpRomFSRequested(program_id, path, DumpRomFSTarget::Normal);
    });
    connect(dump_romfs_sdmc, &QAction::triggered, this, [this, program_id, path]() {
        emit DumpRomFSRequested(program_id, path, DumpRomFSTarget::SDMC);
    });
    connect(verify_integrity, &QAction::triggered, this,
            [this, path]() { emit VerifyIntegrityRequested(path); });
    connect(copy_tid, &QAction::triggered, this,
            [this, program_id]() { emit CopyTIDRequested(program_id); });
#if !defined(__APPLE__)
    connect(create_desktop_shortcut, &QAction::triggered, this, [this, program_id, path]() {
        emit CreateShortcut(program_id, path, QtCommon::Game::ShortcutTarget::Desktop);
    });
    connect(create_applications_menu_shortcut, &QAction::triggered, this,
            [this, program_id, path]() {
                emit CreateShortcut(program_id, path, QtCommon::Game::ShortcutTarget::Applications);
            });
#endif
    connect(properties, &QAction::triggered, this,
            [this, path]() { emit OpenPerGameGeneralRequested(path); });

    connect(ryujinx, &QAction::triggered, this,
            [this, program_id]() { emit LinkToRyujinxRequested(program_id); });
};

void GameList::AddCustomDirPopup(QMenu& context_menu, QModelIndex selected) {
    UISettings::GameDir& game_dir =
        UISettings::values.game_dirs[selected.data(GameListDir::GameDirRole).toInt()];

    QAction* deep_scan = context_menu.addAction(tr("Scan Subfolders"));
    QAction* delete_dir = context_menu.addAction(tr("Remove Game Directory"));

    deep_scan->setCheckable(true);
    deep_scan->setChecked(game_dir.deep_scan);

    connect(deep_scan, &QAction::triggered, this, [this, &game_dir] {
        game_dir.deep_scan = !game_dir.deep_scan;
        SchedulePopulateAsync();
    });
    connect(delete_dir, &QAction::triggered, this, [this, &game_dir, selected] {
        UISettings::values.game_dirs.removeOne(game_dir);
        item_model->invisibleRootItem()->removeRow(selected.row());
        OnTextChanged(search_field->filterText());
    });
}

void GameList::AddPermDirPopup(QMenu& context_menu, QModelIndex selected) {
    const int game_dir_index = selected.data(GameListDir::GameDirRole).toInt();

    QAction* move_up = context_menu.addAction(tr("\u25B2 Move Up"));
    QAction* move_down = context_menu.addAction(tr("\u25bc Move Down"));
    QAction* open_directory_location = context_menu.addAction(tr("Open Directory Location"));

    const int row = selected.row();

    move_up->setEnabled(row > 1);
    move_down->setEnabled(row < item_model->rowCount() - 2);

    connect(move_up, &QAction::triggered, this, [this, selected, row, game_dir_index] {
        const int other_index = selected.sibling(row - 1, 0).data(GameListDir::GameDirRole).toInt();
        std::swap(UISettings::values.game_dirs[game_dir_index],
                  UISettings::values.game_dirs[other_index]);
        item_model->setData(selected, QVariant(other_index), GameListDir::GameDirRole);
        item_model->setData(selected.sibling(row - 1, 0), QVariant(game_dir_index),
                            GameListDir::GameDirRole);
        QList<QStandardItem*> items = item_model->takeRow(row);
        item_model->invisibleRootItem()->insertRow(row - 1, items);
        tree_view->setExpanded(selected.sibling(row - 1, 0),
                               UISettings::values.game_dirs[other_index].expanded);
    });

    connect(move_down, &QAction::triggered, this, [this, selected, row, game_dir_index] {
        const int other_index = selected.sibling(row + 1, 0).data(GameListDir::GameDirRole).toInt();
        std::swap(UISettings::values.game_dirs[game_dir_index],
                  UISettings::values.game_dirs[other_index]);
        item_model->setData(selected, QVariant(other_index), GameListDir::GameDirRole);
        item_model->setData(selected.sibling(row + 1, 0), QVariant(game_dir_index),
                            GameListDir::GameDirRole);
        const QList<QStandardItem*> items = item_model->takeRow(row);
        item_model->invisibleRootItem()->insertRow(row + 1, items);
        tree_view->setExpanded(selected.sibling(row + 1, 0),
                               UISettings::values.game_dirs[other_index].expanded);
    });

    connect(open_directory_location, &QAction::triggered, this, [this, game_dir_index] {
        emit OpenDirectory(
            QString::fromStdString(UISettings::values.game_dirs[game_dir_index].path));
    });
}

void GameList::AddFavoritesPopup(QMenu& context_menu) {
    QAction* clear = context_menu.addAction(tr("Clear"));

    connect(clear, &QAction::triggered, this, [this] {
        UISettings::values.favorited_ids.clear();
        item_model->invisibleRootItem()->child(0)->removeRows(
            0, item_model->invisibleRootItem()->child(0)->rowCount());
        tree_view->setRowHidden(0, item_model->invisibleRootItem()->index(), true);
    });
}

void GameList::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

void GameList::RetranslateUI() {
    if (item_model) {
        item_model->RetranslateUI();
        for (int col = 0; col < item_model->columnCount(); ++col) {
            auto* header_item = item_model->horizontalHeaderItem(col);
            if (header_item) {
                header_item->setText(item_model->headerData(col, Qt::Horizontal, Qt::DisplayRole).toString());
            }
        }
    }
    if (tree_view && tree_view->header()) {
        tree_view->header()->update();
    }
    if (m_empty_diag_banner && m_empty_diag_banner->isVisible()) UpdateGameListDiagBanner(this, layout, m_empty_diag_banner, m_last_diagnostics, 0);
}

void GameList::SetupScrollAnimation() {
    vertical_scroll = new QVariantAnimation(this);
    vertical_scroll->setEasingCurve(QEasingCurve::OutCubic);
    vertical_scroll->setDuration(200);
    connect(vertical_scroll, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        if (m_currentView && m_currentView->verticalScrollBar()) {
            m_currentView->verticalScrollBar()->setValue(value.toInt());
        }
    });

    horizontal_scroll = new QVariantAnimation(this);
    horizontal_scroll->setEasingCurve(QEasingCurve::OutCubic);
    horizontal_scroll->setDuration(200);
    connect(horizontal_scroll, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        if (m_currentView && m_currentView->horizontalScrollBar()) {
            m_currentView->horizontalScrollBar()->setValue(value.toInt());
        }
    });
}

bool GameList::eventFilter(QObject* obj, QEvent* event) {
    if (obj == m_currentView->viewport() && event->type() == QEvent::Wheel) {
        QWheelEvent* wheelEvent = static_cast<QWheelEvent*>(event);

        bool horizontal = wheelEvent->modifiers() & Qt::ShiftModifier;

        int deltaX = wheelEvent->angleDelta().x();
        int deltaY = wheelEvent->angleDelta().y();

        if (horizontal && deltaY != 0 && deltaX == 0) {
            deltaX = deltaY;
            deltaY = 0;
        }

        if (deltaY != 0) {
            if (vertical_scroll->state() == QAbstractAnimation::Stopped)
                vertical_scroll_target = m_currentView->verticalScrollBar()->value();

            vertical_scroll_target -= deltaY;
            vertical_scroll_target =
                qBound(0, vertical_scroll_target, m_currentView->verticalScrollBar()->maximum());

            vertical_scroll->stop();
            vertical_scroll->setStartValue(m_currentView->verticalScrollBar()->value());
            vertical_scroll->setEndValue(vertical_scroll_target);
            vertical_scroll->start();
        }

        if (deltaX != 0) {
            if (horizontal_scroll->state() == QAbstractAnimation::Stopped)
                horizontal_scroll_target = m_currentView->horizontalScrollBar()->value();

            horizontal_scroll_target -= deltaX;
            horizontal_scroll_target = qBound(0, horizontal_scroll_target,
                                              m_currentView->horizontalScrollBar()->maximum());

            horizontal_scroll->stop();
            horizontal_scroll->setStartValue(m_currentView->horizontalScrollBar()->value());
            horizontal_scroll->setEndValue(horizontal_scroll_target);
            horizontal_scroll->start();
        }

        return true;
    }

    if (obj == m_currentView->viewport() && event->type() == QEvent::MouseButtonPress) {
        QMouseEvent* mouseEvent = static_cast<QMouseEvent*>(event);

        QModelIndex index = m_currentView->indexAt(mouseEvent->pos());
        if (!index.isValid()) {
            m_currentView->selectionModel()->clearSelection();
            m_currentView->setCurrentIndex(QModelIndex());
        }
    }

    if (obj == carousel_view->viewport() && event->type() == QEvent::Resize) {
        carousel_view->UpdateIconSize();
        return true;
    }

    return QWidget::eventFilter(obj, event);
}

GameListPlaceholder::GameListPlaceholder(MainWindow* parent) : QWidget{parent} {
    layout = new QVBoxLayout;
    image = new QLabel;
    text = new QLabel;
    layout->setAlignment(Qt::AlignCenter);
    image->setPixmap(StormIcons::GetPixmap(StormIcons::IconId::PlusFolder, 128));

    QFont font = text->font();
    font.setPointSize(18);
    font.setBold(true);
    text->setFont(font);
    text->setAlignment(Qt::AlignHCenter); text->setTextFormat(Qt::RichText); text->setWordWrap(true);
    image->setAlignment(Qt::AlignHCenter);

    RetranslateUI();

    layout->addWidget(image);
    layout->addWidget(text);
    setLayout(layout);
}

GameListPlaceholder::~GameListPlaceholder() = default;

void GameListPlaceholder::mouseDoubleClickEvent(QMouseEvent* event) {
    emit GameListPlaceholder::AddDirectory();
}

void GameListPlaceholder::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

void GameListPlaceholder::RetranslateUI() {
    text->setText(FormatGameListEmptyHtml(m_diagnostics));
}
void GameListPlaceholder::SetDiagnostics(const GameDirDiagnostics& diagnostics) { m_diagnostics = diagnostics; RetranslateUI(); }

std::pair<u64, QString> GameList::GetSelectedGameInfo() const {
    if (!m_currentView) {
        return {0, QString{}};
    }
    if (m_currentView->selectionModel()) {
        const auto indexes = m_currentView->selectionModel()->selectedIndexes();
        for (const auto& idx : indexes) {
            const auto selected = idx.sibling(idx.row(), 0);
            if (selected.data(GameListItem::TypeRole).value<GameListItemType>() == GameListItemType::Game) {
                u64 tid = selected.data(GameListItemPath::ProgramIdRole).toULongLong();
                QString path = selected.data(GameListItemPath::FullPathRole).toString();
                return {tid, path};
            }
        }
    }
    const auto curr = m_currentView->currentIndex();
    if (curr.isValid()) {
        const auto selected = curr.sibling(curr.row(), 0);
        if (selected.data(GameListItem::TypeRole).value<GameListItemType>() == GameListItemType::Game) {
            u64 tid = selected.data(GameListItemPath::ProgramIdRole).toULongLong();
            QString path = selected.data(GameListItemPath::FullPathRole).toString();
            return {tid, path};
        }
    }
    return {0, QString{}};
}
