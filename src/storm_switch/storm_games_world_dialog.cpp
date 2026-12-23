// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/common/storm_design_engine.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/storm_games_world_internal.h"

StormGamesWorldDialog::StormGamesWorldDialog(QWidget* parent)
    : QDialog(parent), network_mgr(StormNetwork::SharedManager()) {
    {
        std::lock_guard<std::mutex> lock(s_global_cache_mutex);
        s_active_dialog = this;
    }

    SetupUI();
    ApplyStormStyles();
    StormUI::StructureEngine::ModernizeForm(this);
    StormUI::StructureEngine::InstallEscDismiss(this);

    // Defer cache load, tree population, SWR network refresh, and scanner past first paint
    // so the dialog window appears instantly with zero UI freeze.
    QTimer::singleShot(0, this, [this]() {
        if (is_closing) {
            return;
        }
        RefreshDownloadedFilesCache(GetDefaultDownloadDir());
        LoadCachedCatalog();
        OnFetchCatalog();
        StartBackgroundScanner();
    });
}

void StormGamesWorldDialog::AbortMissingGameProbes() {
    ++probe_generation;
    const auto replies = active_probe_replies.values();
    active_probe_replies.clear();
    for (QNetworkReply* r : replies) {
        if (!r) continue;
        disconnect(r, nullptr, nullptr, nullptr);
        r->abort();
        r->deleteLater();
    }
    pending_probe_objects.clear();
    pending_probe_by_id.clear();
}

void StormGamesWorldDialog::CancelAllNetworkRequests() {
    is_closing = true;
    ++catalog_parse_generation;
    ++row_icon_generation;
    AbortMissingGameProbes();

    const auto icon_replies = active_row_icon_replies.values();
    active_row_icon_replies.clear();
    for (QNetworkReply* r : icon_replies) {
        if (!r) continue;
        disconnect(r, nullptr, nullptr, nullptr);
        r->abort();
        r->deleteLater();
    }
    pending_row_icon_fetches.clear();
    queued_row_icon_keys.clear();

    if (formats_reply) {
        QNetworkReply* r = formats_reply;
        formats_reply = nullptr;
        disconnect(r, nullptr, nullptr, nullptr);
        r->abort();
        r->deleteLater();
    }
    if (catalog_reply) {
        QNetworkReply* r = catalog_reply;
        catalog_reply = nullptr;
        disconnect(r, nullptr, nullptr, nullptr);
        r->abort();
        r->deleteLater();
    }
    if (download_reply) {
        QNetworkReply* r = download_reply;
        download_reply = nullptr;
        disconnect(r, nullptr, nullptr, nullptr);
        r->abort();
        r->deleteLater();
    }
    if (head_reply) {
        QNetworkReply* r = head_reply;
        head_reply = nullptr;
        disconnect(r, nullptr, nullptr, nullptr);
        r->abort();
        r->deleteLater();
    }
    if (cover_reply) {
        QNetworkReply* r = cover_reply;
        cover_reply = nullptr;
        disconnect(r, nullptr, nullptr, nullptr);
        r->abort();
        r->deleteLater();
    }
    if (details_reply) {
        QNetworkReply* r = details_reply;
        details_reply = nullptr;
        disconnect(r, nullptr, nullptr, nullptr);
        r->abort();
        r->deleteLater();
    }
    if (output_file && output_file->isOpen()) {
        output_file->close();
    }
}

StormGamesWorldDialog::~StormGamesWorldDialog() {
    {
        std::lock_guard<std::mutex> lock(s_global_cache_mutex);
        if (s_active_dialog == this) {
            s_active_dialog = nullptr;
        }
    }
    CancelAllNetworkRequests();
}

void StormGamesWorldDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    if (!m_initial_positioned) {
        m_initial_positioned = true;
        CenterOnParentWindow();
    }
}

void StormGamesWorldDialog::closeEvent(QCloseEvent* event) {
    {
        std::lock_guard<std::mutex> lock(s_global_cache_mutex);
        if (s_active_dialog == this) {
            s_active_dialog = nullptr;
        }
    }
    CancelAllNetworkRequests();
    QDialog::closeEvent(event);
}

void StormGamesWorldDialog::LoadCachedCatalog() {
    QJsonArray cached_arr;
    {
        // Copy under lock and release BEFORE ParseCatalogArray() to avoid recursive
        // std::mutex deadlock (ParseCatalogArray -> PopulateGameList -> RefreshDownloadedFilesCache).
        std::lock_guard<std::mutex> lock(s_global_cache_mutex);
        cached_arr = s_cached_catalog_games;
    }
    bool loaded = false;
    if (!cached_arr.isEmpty()) {
        if (StormSgw::NormalizeCatalogJsonArray(cached_arr)) {
            const QByteArray healed_bytes = QJsonDocument(cached_arr).toJson(QJsonDocument::Compact);
            const QByteArray healed_hash = QCryptographicHash::hash(healed_bytes, QCryptographicHash::Sha256);
            {
                std::lock_guard<std::mutex> lock(s_global_cache_mutex);
                s_cached_catalog_games = cached_arr;
                s_cached_catalog_hash = healed_hash;
            }
            std::ignore = QtConcurrent::run([healed_bytes]() {
                StormCatalogCache::Instance().SaveCache(healed_bytes);
            });
        }
        ParseCatalogArray(cached_arr);
        loaded = true;
    }
    if (!loaded) {
        const QByteArray cached_data = StormCatalogCache::Instance().GetRawCacheData();
        if (!cached_data.isEmpty()) {
            const QJsonDocument doc = QJsonDocument::fromJson(cached_data);
            if (doc.isArray()) {
                QJsonArray arr = doc.array();
                if (StormSgw::NormalizeCatalogJsonArray(arr)) {
                    const QByteArray healed_bytes = QJsonDocument(arr).toJson(QJsonDocument::Compact);
                    const QByteArray healed_hash = QCryptographicHash::hash(healed_bytes, QCryptographicHash::Sha256);
                    {
                        std::lock_guard<std::mutex> lock(s_global_cache_mutex);
                        s_cached_catalog_games = arr;
                        s_cached_catalog_hash = healed_hash;
                    }
                    std::ignore = QtConcurrent::run([healed_bytes]() {
                        StormCatalogCache::Instance().SaveCache(healed_bytes);
                    });
                    ParseCatalogArray(arr);
                } else {
                    ParseCatalogData(cached_data);
                }
            } else {
                ParseCatalogData(cached_data);
            }
            loaded = true;
        }
    }
    if (status_label && !all_games.empty()) {
        int sw1_cnt = 0;
        int sw2_cnt = 0;
        for (const auto& g : all_games) {
            if (g.is_switch2) ++sw2_cnt;
            else ++sw1_cnt;
        }
        status_label->setText(StormLang11(
            QStringLiteral("Каталог загружен из кэша. Всего игр: %1 (Nintendo Switch: %2, Nintendo Switch 2: %3)"),
            QStringLiteral("Catalog loaded from cache. Total games: %1 (Nintendo Switch: %2, Nintendo Switch 2: %3)"),
            QStringLiteral("Katalog aus Cache geladen. Spiele gesamt: %1 (Nintendo Switch: %2, Nintendo Switch 2: %3)"),
            QStringLiteral("Catalogue chargé depuis le cache. Total des jeux : %1 (Nintendo Switch : %2, Nintendo Switch 2 : %3)"),
            QStringLiteral("Catálogo cargado desde la caché. Total de juegos: %1 (Nintendo Switch: %2, Nintendo Switch 2: %3)"),
            QStringLiteral("Catalogo caricato dalla cache. Giochi totali: %1 (Nintendo Switch: %2, Nintendo Switch 2: %3)"),
            QStringLiteral("Catálogo carregado do cache. Total de jogos: %1 (Nintendo Switch: %2, Nintendo Switch 2: %3)"),
            QStringLiteral("目录已从缓存加载。游戏总数: %1 (Nintendo Switch: %2, Nintendo Switch 2: %3)"),
            QStringLiteral("キャッシュからカタログを読み込みました。合計ゲーム数: %1 (Nintendo Switch: %2, Nintendo Switch 2: %3)"),
            QStringLiteral("캐시에서 카탈로그를 불러왔습니다. 전체 게임: %1 (Nintendo Switch: %2, Nintendo Switch 2: %3)"),
            QStringLiteral("تم تحميل الكتالوج من الذاكرة المؤقتة. إجمالي الألعاب: %1 (Nintendo Switch: %2، Nintendo Switch 2: %3)"),
            QStringLiteral("कैटलॉग कैश से लोड किया गया। कुल गेम: %1 (Nintendo Switch: %2, Nintendo Switch 2: %3)"))
            .arg(all_games.size()).arg(sw1_cnt).arg(sw2_cnt));
    }
}


void StormGamesWorldDialog::CenterOnParentWindow() {
    QWidget* host_widget = parentWidget() ? parentWidget()->window() : nullptr;
    QRect avail(0, 0, 1920, 1080);
    if (QScreen* primary = QGuiApplication::primaryScreen()) {
        avail = primary->availableGeometry();
    }
    const QRect host = host_widget ? host_widget->geometry() : avail;
    if (QScreen* scr = (host_widget && host_widget->screen())
                           ? host_widget->screen()
                           : QGuiApplication::screenAt(host.center())) {
        avail = scr->availableGeometry();
    }

    const int target_w = std::min(avail.width(), std::max(minimumWidth(), host.width() - 200));
    const int target_h = std::min(avail.height(), std::max(minimumHeight(), host.height() - 200));
    int x = host.x() + (host.width() - target_w) / 2;
    int y = host.y() + (host.height() - target_h) / 2;
    x = std::clamp(x, avail.left(), std::max(avail.left(), avail.right() - target_w + 1));
    y = std::clamp(y, avail.top(), std::max(avail.top(), avail.bottom() - target_h + 1));
    setGeometry(x, y, target_w, target_h);
}

void StormGamesWorldDialog::SetupUI() {
    setWindowTitle(tr("STORM SWITCH - STORM GAMES WORLD Catalog and Game Manager"));

    const auto pal = StormTheme::GetThemePalette();

    setMinimumSize(760, 480);
    CenterOnParentWindow();

    auto* root_layout = new QVBoxLayout(this);
    root_layout->setContentsMargins(14, 14, 14, 14);
    root_layout->setSpacing(10);

    // --- Top Bar: Platform Switcher, Search and Refresh ---
    auto* top_bar = new QHBoxLayout();
    top_bar->setSpacing(8);

    auto* platform_bar = new QHBoxLayout();
    platform_bar->setSpacing(4);

    auto make_plat_btn = [this](const QString& label, const QString& obj_name, PlatformFilter pf) {
        auto* btn = new QPushButton(label, this);
        btn->setObjectName(obj_name);
        btn->setCheckable(true);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setMinimumHeight(30);
        btn->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
        connect(btn, &QPushButton::clicked, this, [this, pf]() {
            active_platform_filter = pf;
            UpdatePlatformTabs();
            PopulateGameList();
        });
        return btn;
    };
    plat_all_btn = make_plat_btn(tr("All (0)"), QStringLiteral("PlatformTab"), PlatformFilter::All);
    plat_sw1_btn = make_plat_btn(tr("Nintendo Switch (0)"), QStringLiteral("PlatformTab"), PlatformFilter::Switch1);
    plat_sw2_btn = make_plat_btn(tr("Nintendo Switch 2 (0)"), QStringLiteral("PlatformTabSwitch2"), PlatformFilter::Switch2);
    plat_all_btn->setChecked(true);

    platform_bar->addWidget(plat_all_btn);
    platform_bar->addWidget(plat_sw1_btn);
    platform_bar->addWidget(plat_sw2_btn);
    top_bar->addLayout(platform_bar);

    search_edit = new QLineEdit(this);
    search_edit->setPlaceholderText(tr("Search by title, Title ID, or format..."));
    search_edit->setClearButtonEnabled(true);
    search_edit->setMinimumHeight(30);
    top_bar->addWidget(search_edit, 1);

    refresh_btn = new QPushButton(tr("Refresh Catalog"), this);
    refresh_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Refresh, QColor(pal.accent), 16));
    refresh_btn->setCursor(Qt::PointingHandCursor);
    refresh_btn->setMinimumWidth(150);
    refresh_btn->setMinimumHeight(30);
    top_bar->addWidget(refresh_btn);

    root_layout->addLayout(top_bar);

    // --- Secondary Filter & Sort Bar (independent filters, never overwrites search) ---
    auto* filter_bar = new QHBoxLayout();
    filter_bar->setSpacing(6);

    auto make_filter_toggle = [this](const QString& label) {
        auto* btn = new QPushButton(label, this);
        btn->setObjectName(QStringLiteral("FilterPill"));
        btn->setCheckable(true);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setMinimumHeight(28);
        return btn;
    };

    pill_all_btn = make_filter_toggle(tr("All"));
    pill_all_btn->setChecked(true);
    pill_installed_btn = make_filter_toggle(tr("Owned"));
    pill_rus_btn = make_filter_toggle(tr("RUS"));
    pill_dlc_btn = make_filter_toggle(tr("DLC"));
    pill_mod_btn = make_filter_toggle(tr("MOD"));

    connect(pill_all_btn, &QPushButton::clicked, this, [this]() {
        filter_installed_only = false;
        filter_rus_only = false;
        filter_dlc_only = false;
        filter_mod_only = false;
        UpdateFilterPillsState();
        PopulateGameList();
    });
    connect(pill_installed_btn, &QPushButton::clicked, this, [this](bool checked) {
        filter_installed_only = checked;
        UpdateFilterPillsState();
        PopulateGameList();
    });
    connect(pill_rus_btn, &QPushButton::clicked, this, [this](bool checked) {
        filter_rus_only = checked;
        UpdateFilterPillsState();
        PopulateGameList();
    });
    connect(pill_dlc_btn, &QPushButton::clicked, this, [this](bool checked) {
        filter_dlc_only = checked;
        UpdateFilterPillsState();
        PopulateGameList();
    });
    connect(pill_mod_btn, &QPushButton::clicked, this, [this](bool checked) {
        filter_mod_only = checked;
        UpdateFilterPillsState();
        PopulateGameList();
    });

    filter_bar->addWidget(pill_all_btn);
    filter_bar->addWidget(pill_installed_btn);
    filter_bar->addWidget(pill_rus_btn);
    filter_bar->addWidget(pill_dlc_btn);
    filter_bar->addWidget(pill_mod_btn);

    format_filter_combo = new QComboBox(this);
    format_filter_combo->setMinimumHeight(28);
    format_filter_combo->addItem(tr("Format: All"), QString());
    format_filter_combo->addItem(tr("Format: NSZ"), QStringLiteral("nsz"));
    format_filter_combo->addItem(tr("Format: NSP"), QStringLiteral("nsp"));
    format_filter_combo->addItem(tr("Format: XCI"), QStringLiteral("xci"));
    format_filter_combo->addItem(tr("Format: XCZ"), QStringLiteral("xcz"));
    connect(format_filter_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        filter_format = format_filter_combo->itemData(idx).toString();
        UpdateFilterPillsState();
        PopulateGameList();
    });
    filter_bar->addWidget(format_filter_combo);

    sort_combo = new QComboBox(this);
    sort_combo->setMinimumHeight(28);
    sort_combo->addItem(tr("Sort: By Name (A-Z)"), static_cast<int>(SortMode::TitleAsc));
    sort_combo->addItem(tr("Sort: By Name (Z-A)"), static_cast<int>(SortMode::TitleDesc));
    sort_combo->addItem(tr("Sort: Nintendo Switch 2 First"), static_cast<int>(SortMode::Switch2First));
    sort_combo->addItem(tr("Sort: Size (Smallest)"), static_cast<int>(SortMode::SizeAsc));
    sort_combo->addItem(tr("Sort: Size (Largest)"), static_cast<int>(SortMode::SizeDesc));
    sort_combo->addItem(tr("Sort: Owned First"), static_cast<int>(SortMode::InstalledFirst));
    connect(sort_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        active_sort_mode = static_cast<SortMode>(sort_combo->itemData(idx).toInt());
        PopulateGameList();
    });
    filter_bar->addWidget(sort_combo);

    clear_filters_btn = new QPushButton(tr("Reset"), this);
    clear_filters_btn->setObjectName(QStringLiteral("FilterPill"));
    clear_filters_btn->setCursor(Qt::PointingHandCursor);
    clear_filters_btn->setMinimumHeight(28);
    clear_filters_btn->setVisible(false);
    connect(clear_filters_btn, &QPushButton::clicked, this, &StormGamesWorldDialog::OnResetAllFilters);
    filter_bar->addWidget(clear_filters_btn);

    filter_bar->addStretch(1);

    filtered_count_label = new QLabel(tr("Showing: 0"), this);
    filtered_count_label->setStyleSheet(QStringLiteral("color: %1; font-size: 12px; font-weight: bold;").arg(pal.textSecondary));
    filter_bar->addWidget(filtered_count_label);

    root_layout->addLayout(filter_bar);

    // --- Download Directory Bar ---
    auto* dir_bar = new QHBoxLayout();
    dir_bar->setSpacing(8);

    auto* dir_label = new QLabel(tr("Save folder:"), this);
    dir_label->setStyleSheet(QStringLiteral("font-weight: bold; color: %1; font-size: 12px;").arg(pal.accent));
    dir_bar->addWidget(dir_label);

    download_dir_edit = new QLineEdit(GetDefaultDownloadDir(), this);
    download_dir_edit->setReadOnly(true);
    dir_bar->addWidget(download_dir_edit, 1);

    browse_dir_btn = new QPushButton(tr("Browse..."), this);
    browse_dir_btn->setIcon(MakeDialogVectorIcon(DialogIcon::FolderOpen, QColor(pal.textPrimary), 16));
    browse_dir_btn->setCursor(Qt::PointingHandCursor);
    browse_dir_btn->setMinimumHeight(28);
    dir_bar->addWidget(browse_dir_btn);

    open_folder_btn = new QPushButton(tr("Open Folder"), this);
    open_folder_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Folder, QColor(pal.textPrimary), 16));
    open_folder_btn->setCursor(Qt::PointingHandCursor);
    open_folder_btn->setMinimumHeight(28);
    dir_bar->addWidget(open_folder_btn);

    root_layout->addLayout(dir_bar);

    // --- Main Splitter (Left: Games Tree, Right: Game Card) ---
    auto* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setChildrenCollapsible(false);

    // Left Panel: Games Tree
    games_tree = new QTreeWidget(splitter);
    games_tree->setHeaderLabels({
        tr("Game Title"),
        tr("Platform"),
        tr("Version"),
        tr("Size"),
        tr("Add-ons and Mods"),
        tr("Language"),
        tr("Status")
    });
    games_tree->setRootIsDecorated(false);
    games_tree->setAlternatingRowColors(true);
    games_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    games_tree->setIconSize(QSize(28, 28));

    for (int col = 0; col < games_tree->columnCount(); ++col) {
        games_tree->headerItem()->setTextAlignment(col, col == 0 ? Qt::AlignLeft | Qt::AlignVCenter : Qt::AlignCenter);
    }
    games_tree->header()->setDefaultAlignment(Qt::AlignCenter);

    games_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    games_tree->header()->setSectionResizeMode(1, QHeaderView::Fixed);
    games_tree->header()->setSectionResizeMode(2, QHeaderView::Interactive);
    games_tree->header()->setSectionResizeMode(3, QHeaderView::Interactive);
    games_tree->header()->setSectionResizeMode(4, QHeaderView::Interactive);
    games_tree->header()->setSectionResizeMode(5, QHeaderView::Interactive);
    games_tree->header()->setSectionResizeMode(6, QHeaderView::Interactive);
    games_tree->setUniformRowHeights(true);

    games_tree->setColumnWidth(1, 88);
    games_tree->setColumnWidth(2, 118);
    games_tree->setColumnWidth(3, 96);
    games_tree->setColumnWidth(4, 145);
    games_tree->setColumnWidth(5, 118);
    games_tree->setColumnWidth(6, 118);

    connect(games_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int column) {
        if (column == 4) {
            ShowDlcListForCurrentGame();
        }
    });
    splitter->addWidget(games_tree);

    // Right Panel: Game Details & Download Controls
    auto* details_panel = new QFrame(splitter);
    details_panel->setObjectName(QStringLiteral("details_panel"));
    auto* details_layout = new QVBoxLayout(details_panel);
    details_layout->setContentsMargins(14, 14, 14, 14);
    details_layout->setSpacing(10);

    // Header Card (Cover + Titles + Badges)
    auto* card_header = new QHBoxLayout();
    card_header->setSpacing(14);

    cover_label = new QLabel(details_panel);
    cover_label->setFixedSize(148, 148);
    cover_label->setAlignment(Qt::AlignCenter);
    cover_label->setStyleSheet(QStringLiteral(
        "background: transparent;"
        "border: none;"
        "color: %1;"
        "font-size: 11px;"
    ).arg(pal.textSecondary));
    card_header->addWidget(cover_label, 0, Qt::AlignTop);

    auto* meta_layout = new QVBoxLayout();
    meta_layout->setSpacing(6);

    title_label = new QLabel(tr("Select a game from the list"), details_panel);
    title_label->setWordWrap(true);
    title_label->setStyleSheet(QStringLiteral("font-size: 15px; font-weight: bold; color: %1;").arg(pal.textPrimary));
    meta_layout->addWidget(title_label);

    auto* tid_row = new QHBoxLayout();
    tid_row->setSpacing(8);

    platform_badge = new QLabel(tr("Nintendo Switch"), details_panel);
    platform_badge->setStyleSheet(QStringLiteral("background: rgba(59, 130, 246, 0.16); border: 1px solid rgba(59, 130, 246, 0.45); border-radius: 4px; padding: 2px 8px; color: %1; font-size: 11px; font-weight: bold;").arg(pal.accent));
    tid_row->addWidget(platform_badge);

    tid_label = new QLabel(tr("Title ID: -"), details_panel);
    tid_label->setStyleSheet(QStringLiteral("font-family: monospace; color: %1; font-size: 12px; font-weight: bold;").arg(pal.accent));
    tid_row->addWidget(tid_label);

    copy_tid_btn = new QPushButton(tr("Copy"), details_panel);
    copy_tid_btn->setObjectName(QStringLiteral("FilterPill"));
    copy_tid_btn->setCursor(Qt::PointingHandCursor);
    copy_tid_btn->setMinimumHeight(28);
    copy_tid_btn->setEnabled(false);
    connect(copy_tid_btn, &QPushButton::clicked, this, &StormGamesWorldDialog::OnCopyTitleId);
    tid_row->addWidget(copy_tid_btn);
    tid_row->addStretch(1);

    meta_layout->addLayout(tid_row);

    // Multi-row grid layout for metadata badges that NEVER clip
    auto* badges_grid = new QGridLayout();
    badges_grid->setHorizontalSpacing(6);
    badges_grid->setVerticalSpacing(6);

    version_badge = new QLabel(tr("Version: -"), details_panel);
    internal_version_badge = new QLabel(tr("Build: -"), details_panel);
    format_badge = new QLabel(tr("Format: NSP"), details_panel);
    size_badge = new QLabel(tr("Size: -"), details_panel);

    dlc_badge = new QLabel(tr("Add-ons: -"), details_panel);
    dlc_badge->setCursor(Qt::PointingHandCursor);
    dlc_badge->installEventFilter(this);

    mod_badge = new QLabel(tr("Mods: -"), details_panel);
    mod_badge->setVisible(false);

    lang_badge = new QLabel(tr("Language: -"), details_panel);

    badges_grid->addWidget(version_badge, 0, 0);
    badges_grid->addWidget(internal_version_badge, 0, 1);
    badges_grid->addWidget(format_badge, 0, 2);
    badges_grid->addWidget(size_badge, 0, 3);
    badges_grid->addWidget(dlc_badge, 1, 0);
    badges_grid->addWidget(mod_badge, 1, 1);
    badges_grid->addWidget(lang_badge, 1, 2, 1, 2);

    meta_layout->addLayout(badges_grid);

    // Version selector dropdown
    auto* ver_select_layout = new QHBoxLayout();
    ver_select_layout->setSpacing(6);
    auto* ver_title = new QLabel(tr("Available Version:"), details_panel);
    ver_title->setStyleSheet(QStringLiteral("color: %1; font-weight: bold;").arg(pal.textPrimary));
    ver_select_layout->addWidget(ver_title);

    version_combo = new QComboBox(details_panel);
    version_combo->setMinimumWidth(220);
    ver_select_layout->addWidget(version_combo, 1);
    meta_layout->addLayout(ver_select_layout);

    meta_layout->addStretch(1);
    card_header->addLayout(meta_layout, 1);

    details_layout->addLayout(card_header);

    // Description text browser
    auto* desc_title = new QLabel(tr("Description and Release Contents:"), details_panel);
    desc_title->setStyleSheet(QStringLiteral("font-weight: bold; color: %1; font-size: 13px;").arg(pal.textPrimary));
    details_layout->addWidget(desc_title);

    description_browser = new QTextBrowser(details_panel);
    description_browser->setOpenExternalLinks(true);
    description_browser->setPlaceholderText(tr("Select a game to view its story description and package contents..."));
    description_browser->document()->setDefaultStyleSheet(QStringLiteral("body, p { color: %1; }").arg(pal.textPrimary));
    details_layout->addWidget(description_browser, 1);

    // Download Box
    auto* download_box = new QGroupBox(tr("Download Manager"), details_panel);
    download_box->setStyleSheet(QStringLiteral("QGroupBox { font-weight: bold; color: %1; border: none; border-radius: 8px; margin-top: 10px; padding-top: 10px; }").arg(pal.accent));
    auto* dl_box_layout = new QVBoxLayout(download_box);
    dl_box_layout->setSpacing(8);

    progress_bar = new QProgressBar(download_box);
    progress_bar->setRange(0, 100);
    progress_bar->setValue(0);
    progress_bar->setTextVisible(true);
    progress_bar->setStyleSheet(QStringLiteral(
        "QProgressBar { background: %1; border: none; border-radius: 5px; text-align: center; color: %2; font-weight: bold; height: 22px; }"
        "QProgressBar::chunk { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 %3, stop:1 %4); border-radius: 4px; }"
    ).arg(pal.cardAlt, pal.textPrimary, pal.accent, pal.accentHover));
    dl_box_layout->addWidget(progress_bar);

    download_status_label = new QLabel(tr("Ready to download"), download_box);
    download_status_label->setStyleSheet(QStringLiteral("color: %1; font-size: 12px; font-weight: 500;").arg(pal.textPrimary));
    dl_box_layout->addWidget(download_status_label);

    queue_status_label = new QLabel(download_box);
    queue_status_label->setVisible(false);
    queue_status_label->setStyleSheet(QStringLiteral("color: %1; font-size: 11px; font-weight: bold;").arg(pal.accent));
    dl_box_layout->addWidget(queue_status_label);

    auto* dl_buttons = new QHBoxLayout();
    dl_buttons->setSpacing(10);

    download_btn = new QPushButton(tr("Download Game"), download_box);
    download_btn->setProperty("primary", true);
    download_btn->setCursor(Qt::PointingHandCursor);
    download_btn->setEnabled(false);
    download_btn->setMinimumWidth(130);
    download_btn->setMinimumHeight(32);
    download_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Download, QColor(StormTheme::ContrastTextForHex(pal.accent)), 16));
    dl_buttons->addWidget(download_btn, 1);

    pause_btn = new QPushButton(tr("Pause"), download_box);
    pause_btn->setCursor(Qt::PointingHandCursor);
    pause_btn->setEnabled(false);
    pause_btn->setMinimumWidth(124);
    pause_btn->setMinimumHeight(30);
    pause_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Pause, QColor(245, 158, 11), 16));
    dl_buttons->addWidget(pause_btn);

    cancel_btn = new QPushButton(tr("Cancel"), download_box);
    cancel_btn->setCursor(Qt::PointingHandCursor);
    cancel_btn->setEnabled(false);
    cancel_btn->setMinimumWidth(124);
    cancel_btn->setMinimumHeight(30);
    cancel_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Cancel, QColor(239, 68, 68), 16));
    dl_buttons->addWidget(cancel_btn);

    dl_box_layout->addLayout(dl_buttons);
    details_layout->addWidget(download_box);

    splitter->addWidget(details_panel);
    splitter->setStretchFactor(0, 62);
    splitter->setStretchFactor(1, 38);
    splitter->setSizes({620, 380});

    root_layout->addWidget(splitter, 1);

    // --- Bottom Status Bar ---
    auto* bottom_bar = new QHBoxLayout();
    status_label = new QLabel(tr("Connecting to stormgamesworld.ru..."), this);
    status_label->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;").arg(pal.textSecondary));
    bottom_bar->addWidget(status_label, 1);

    auto* close_btn = new QPushButton(tr("Close"), this);
    close_btn->setCursor(Qt::PointingHandCursor);
    close_btn->setMinimumHeight(30);
    close_btn->setMinimumWidth(104);
    bottom_bar->addWidget(close_btn);

    root_layout->addLayout(bottom_bar);

    // Connections
    connect(search_edit, &QLineEdit::textChanged, this, &StormGamesWorldDialog::OnSearchFilterChanged);
    connect(refresh_btn, &QPushButton::clicked, this, &StormGamesWorldDialog::OnManualRefreshCatalog);
    connect(browse_dir_btn, &QPushButton::clicked, this, &StormGamesWorldDialog::OnBrowseDownloadFolder);
    connect(open_folder_btn, &QPushButton::clicked, this, &StormGamesWorldDialog::OnOpenDownloadFolder);
    connect(games_tree, &QTreeWidget::itemSelectionChanged, this, &StormGamesWorldDialog::OnGameSelectionChanged);
    connect(download_btn, &QPushButton::clicked, this, &StormGamesWorldDialog::OnStartDownload);
    connect(pause_btn, &QPushButton::clicked, this, &StormGamesWorldDialog::OnPauseResumeDownload);
    connect(cancel_btn, &QPushButton::clicked, this, &StormGamesWorldDialog::OnCancelDownload);
    connect(close_btn, &QPushButton::clicked, this, &QDialog::accept);
}

void StormGamesWorldDialog::ApplyStormStyles() {
    const auto pal = StormTheme::GetThemePalette();
    const QString base_style = StormDesign::BuildDialogStylesheet(pal);

    const QColor acc(pal.accent);
    const QString acc_15 = QStringLiteral("rgba(%1, %2, %3, 0.15)").arg(acc.red()).arg(acc.green()).arg(acc.blue());
    const QString acc_35 = QStringLiteral("rgba(%1, %2, %3, 0.35)").arg(acc.red()).arg(acc.green()).arg(acc.blue());
    const QString accent_fg = StormTheme::ContrastTextForHex(pal.accent);
    const QString ui_font = StormDesign::ResolveActiveUiFontFamily();

    // Split into small scoped QSS chunks so placeholder indices can NEVER drift.
    QString custom_style;
    custom_style.reserve(4096);
    custom_style += QStringLiteral(
        "QDialog { background-color: %1; color: %2; font-family: \"%3\", \"Segoe UI\", sans-serif; }"
        "QFrame#details_panel { background: %4; border: none; border-radius: 10px; }"
        "QFrame#HeaderCard, QFrame#DownloadBox { background: %5; border: none; border-radius: 8px; }"
    ).arg(pal.bg, pal.textPrimary, ui_font, pal.card, pal.cardAlt);

    custom_style += QStringLiteral(
        "QLineEdit { background: %1; border: none; border-radius: 6px; padding: 6px 12px; color: %2; font-size: 12px; }"
        "QLineEdit:focus { border: none; background: %3; }"
        "QTextBrowser { background-color: %4; border: none; border-radius: 8px; color: %2; font-size: 12px; padding: 8px; }"
        "QComboBox { background: %4; border: none; border-radius: 6px; color: %2; padding: 5px 10px; font-weight: bold; }"
        "QComboBox QAbstractItemView { background-color: %5; color: %2; selection-background-color: %6; selection-color: %7; border: none; }"
    ).arg(pal.cardAlt, pal.textPrimary, acc_15, pal.inputBg, pal.surface, pal.accent, accent_fg);

    custom_style += QStringLiteral(
        "QTreeWidget { background-color: %1; border: none; border-radius: 8px; color: %2; alternate-background-color: %3; selection-background-color: %4; selection-color: %2; }"
        "QTreeWidget::item { height: 34px; min-height: 34px; padding: 2px 4px; border-right: 1px solid %5; }"
        "QTreeWidget::item:hover { background-color: %5; }"
        "QTreeWidget::item:selected { background-color: %4; }"
        "QHeaderView::section { background-color: %6; color: %7; font-weight: bold; border: none; border-right: 1px solid %8; border-bottom: 1px solid %8; padding: 7px 8px; }"
    ).arg(pal.inputBg, pal.textPrimary, pal.cardAlt, acc_35, acc_15, pal.surface, pal.accent, pal.border);

    custom_style += QStringLiteral(
        "QPushButton#FilterPill { background: %1; color: %2; border: none; border-radius: 6px; padding: 4px 14px; font-size: 11px; font-weight: bold; min-height: 28px; }"
        "QPushButton#FilterPill:hover, QPushButton#FilterPill:checked { background: %3; border: 1px solid %4; color: %4; }"
        "QPushButton#PlatformTab { background: %1; color: %2; border: 1px solid %5; border-radius: 6px; padding: 4px 16px; font-size: 11px; font-weight: bold; min-height: 28px; }"
        "QPushButton#PlatformTab:hover, QPushButton#PlatformTab:checked { background: %3; border: 1px solid %4; color: %4; }"
        "QPushButton#PlatformTabSwitch2 { background: %1; color: %2; border: 1px solid rgba(230, 0, 18, 0.35); border-radius: 6px; padding: 4px 16px; font-size: 11px; font-weight: bold; min-height: 28px; }"
        "QPushButton#PlatformTabSwitch2:hover, QPushButton#PlatformTabSwitch2:checked { background: rgba(230, 0, 18, 0.22); border: 1px solid #FF3B4E; color: #FF4D5E; }"
    ).arg(pal.cardAlt, pal.textPrimary, acc_15, pal.accent, pal.border);

    custom_style += QStringLiteral(
        "QProgressBar { border: none; border-radius: 5px; text-align: center; background: %1; color: %2; font-weight: bold; font-size: 11px; }"
        "QProgressBar::chunk { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 %3, stop:1 %4); border-radius: 4px; }"
        "QScrollBar:vertical { background: %5; width: 12px; margin: 0; }"
        "QScrollBar::handle:vertical { background: %6; min-height: 24px; border-radius: 6px; }"
        "QScrollBar::handle:vertical:hover { background: %3; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"
    ).arg(pal.inputBg, pal.textPrimary, pal.accent, pal.accentHover, pal.bg, pal.border);

    if (description_browser && description_browser->document()) {
        description_browser->document()->setDefaultStyleSheet(QStringLiteral("body, p { color: %1; }").arg(pal.textPrimary));
    }
    setProperty("_stormDialogThemed", true);
    QFont dlg_font = font();
    dlg_font.setFamily(ui_font);
    setFont(dlg_font);
    StormDesign::SetStyleSheetIfChanged(this, base_style + QStringLiteral("\n") + custom_style);
    StormDesign::PropagateFontToWidgetTree(this, ui_font);
}


void StormGamesWorldDialog::OnBrowseDownloadFolder() {
    const QString current = download_dir_edit->text();
    const QString selected = QFileDialog::getExistingDirectory(
        this,
        tr("Select Game Download Folder"),
        current.isEmpty() ? GetDefaultDownloadDir() : current,
        QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks
    );

    if (!selected.isEmpty()) {
        download_dir_edit->setText(selected);
        SaveDownloadDir(selected);
        PopulateGameList(search_edit->text());
    }
}

void StormGamesWorldDialog::OnOpenDownloadFolder() {
    const QString dir = download_dir_edit->text();
    if (QDir(dir).exists()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    } else {
        QDesktopServices::openUrl(QUrl::fromLocalFile(GetDefaultDownloadDir()));
    }
}

void StormGamesWorldDialog::UpdatePlatformTabs() {
    int total_cnt = 0;
    int sw1_cnt = 0;
    int sw2_cnt = 0;
    for (const auto bitand g : all_games) {
        if (g.id >= 0 and (!g.file_exists or !g.has_file or g.size.trimmed().isEmpty() or g.size.trimmed() == QStringLiteral("-"))) {
            continue;
        }
        ++total_cnt;
        if (g.is_switch2) ++sw2_cnt;
        else ++sw1_cnt;
    }
    auto apply_tab_width = [](QPushButton* b) {
        QFont bf = b->font();
        bf.setBold(true);
        b->setMinimumWidth(QFontMetrics(bf).horizontalAdvance(b->text()) + 44);
    };
    if (plat_all_btn) {
        plat_all_btn->setText(tr("All (%1)").arg(total_cnt));
        plat_all_btn->setChecked(active_platform_filter == PlatformFilter::All);
        apply_tab_width(plat_all_btn);
    }
    if (plat_sw1_btn) {
        plat_sw1_btn->setText(tr("Nintendo Switch (%1)").arg(sw1_cnt));
        plat_sw1_btn->setChecked(active_platform_filter == PlatformFilter::Switch1);
        apply_tab_width(plat_sw1_btn);
    }
    if (plat_sw2_btn) {
        const auto sw2_pal = StormTheme::GetThemePalette();
        const bool sw2_active = (active_platform_filter == PlatformFilter::Switch2);
        plat_sw2_btn->setText(tr("Nintendo Switch 2 (%1)").arg(sw2_cnt));
        plat_sw2_btn->setChecked(sw2_active);
        plat_sw2_btn->setStyleSheet(sw2_active
            ? QStringLiteral(
                "QPushButton { background: #E60012; border: 1px solid #FF3B4E; "
                "color: #FFFFFF; font-weight: bold; font-size: 11px; border-radius: 6px; padding: 4px 16px; min-height: 28px; }")
            : QStringLiteral(
                "QPushButton { background: rgba(230, 0, 18, 0.10); border: 1px solid rgba(230, 0, 18, 0.45); "
                "color: %1; font-weight: bold; font-size: 11px; border-radius: 6px; padding: 4px 16px; min-height: 28px; } "
                "QPushButton:hover { background: #E60012; border: 1px solid #FF3B4E; color: #FFFFFF; }")
                .arg(sw2_pal.is_light ? QStringLiteral("#B91C1C") : QStringLiteral("#FF6B7A")));
        apply_tab_width(plat_sw2_btn);
    }
}

void StormGamesWorldDialog::UpdateFilterPillsState() {
    const bool any_attr = filter_installed_only || filter_rus_only || filter_dlc_only || filter_mod_only;
    if (pill_all_btn) pill_all_btn->setChecked(!any_attr);
    if (pill_installed_btn) pill_installed_btn->setChecked(filter_installed_only);
    if (pill_rus_btn) pill_rus_btn->setChecked(filter_rus_only);
    if (pill_dlc_btn) pill_dlc_btn->setChecked(filter_dlc_only);
    if (pill_mod_btn) pill_mod_btn->setChecked(filter_mod_only);

    const bool has_any_filter = any_attr ||
        !filter_format.isEmpty() ||
        active_platform_filter != PlatformFilter::All ||
        (search_edit && !search_edit->text().trimmed().isEmpty());
    if (clear_filters_btn) {
        clear_filters_btn->setVisible(has_any_filter);
    }
}

void StormGamesWorldDialog::OnResetAllFilters() {
    active_platform_filter = PlatformFilter::All;
    filter_installed_only = false;
    filter_rus_only = false;
    filter_dlc_only = false;
    filter_mod_only = false;
    filter_format.clear();
    if (format_filter_combo) format_filter_combo->setCurrentIndex(0);
    if (search_edit) search_edit->clear();
    UpdatePlatformTabs();
    UpdateFilterPillsState();
    PopulateGameList();
}

void StormGamesWorldDialog::OnCopyTitleId() {
    if (selected_game_index < 0 || selected_game_index >= static_cast<int>(filtered_games.size())) return;
    const QString tid = filtered_games[selected_game_index].serial_id.trimmed();
    if (tid.isEmpty() || tid == QStringLiteral("-")) return;
    if (auto* cb = QGuiApplication::clipboard()) {
        cb->setText(tid);
        if (copy_tid_btn) {
            copy_tid_btn->setText(tr("Copied!"));
            StormDesign::EnsureButtonTextFit(copy_tid_btn);
            QTimer::singleShot(1400, this, [this]() {
                if (!is_closing && copy_tid_btn) {
                    copy_tid_btn->setText(tr("Copy"));
                    StormDesign::EnsureButtonTextFit(copy_tid_btn);
                }
            });
        }
    }
}

