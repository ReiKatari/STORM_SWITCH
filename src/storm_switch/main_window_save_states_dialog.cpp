// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

// Z-17: Save State Manager dialog UI, slot list & inspector, and signal wiring.
// Core save/load & slot file/preview helpers live in main_window_save_states.cpp.

#include "storm_switch/main_window_internal.h"

namespace {

constexpr int kMaxSlots = 10;

struct GameComboItem {
    u64 tid;
    QString label;
};

struct SaveStateDialogUi {
    QLineEdit* game_search_edit{nullptr};
    QComboBox* game_combo{nullptr};
    QPushButton* btn_refresh_preview{nullptr};
    QLabel* lbl_slots_header{nullptr};
    QListWidget* slot_list{nullptr};
    QLabel* lbl_preview_title{nullptr};
    QLabel* preview_box{nullptr};
    QLabel* lbl_meta_status{nullptr};
    QLabel* lbl_meta_size{nullptr};
    QLabel* lbl_meta_date{nullptr};
    QLabel* lbl_meta_pages{nullptr};
    QPlainTextEdit* edit_note{nullptr};
    QPushButton* btn_save_note{nullptr};
    QPushButton* btn_load_slot{nullptr};
    QPushButton* btn_save_slot{nullptr};
    QPushButton* btn_copy_slot{nullptr};
    QPushButton* btn_swap_slot{nullptr};
    QPushButton* btn_export_slot{nullptr};
    QPushButton* btn_import_slot{nullptr};
    QPushButton* btn_delete_slot{nullptr};
    QPushButton* btn_clear_all{nullptr};
    QLabel* lbl_status_feedback{nullptr};
};

u64 GetSelectedTid(const SaveStateDialogUi& ui) {
    return static_cast<u64>(ui.game_combo->currentData().toULongLong());
}

int GetSelectedSlot(const SaveStateDialogUi& ui) {
    const int row = ui.slot_list->currentRow();
    return (row >= 0 && row < kMaxSlots) ? (row + 1) : 1;
}

std::vector<u64> CollectSaveStateTitleIds(u64 active_tid, u64 addons_tid,
                                          const std::filesystem::path& savestates_dir) {
    std::vector<u64> title_ids;
    auto add_tid = [&title_ids](u64 tid) {
        if (tid != 0 && std::find(title_ids.begin(), title_ids.end(), tid) == title_ids.end()) {
            title_ids.push_back(tid);
        }
    };

    add_tid(active_tid);
    add_tid(addons_tid);

    std::error_code dir_ec;
    if (std::filesystem::exists(savestates_dir, dir_ec)) {
        static const QRegularExpression ses_re(
            QStringLiteral(R"(^([0-9A-Fa-f]{16})_slot(\d+)\.ses$)"));
        for (const auto& entry : std::filesystem::directory_iterator(savestates_dir, dir_ec)) {
            if (!entry.is_regular_file()) {
                continue;
            }
            const QString fname =
                QString::fromStdString(Common::FS::PathToUTF8String(entry.path().filename()));
            const auto m = ses_re.match(fname);
            if (m.hasMatch()) {
                bool ok = false;
                const u64 parsed_tid = m.captured(1).toULongLong(&ok, 16);
                if (ok && parsed_tid != 0) {
                    add_tid(parsed_tid);
                }
            }
        }
    }

    if (QtCommon::system) {
        const auto& cp = QtCommon::system->GetContentProvider();
        for (const auto& e : cp.ListEntriesFilter(FileSys::TitleType::Application,
                                                  FileSys::ContentRecordType::Program)) {
            add_tid(e.title_id);
        }
    }
    return title_ids;
}

QString FormatNoteTwoRows(const QString& raw_note) {
    const QString clean = raw_note.trimmed();
    if (clean.isEmpty()) {
        return {};
    }
    const QStringList lines = clean.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (lines.size() == 1 && lines[0].length() > 54) {
        int split_pos = lines[0].lastIndexOf(QLatin1Char(' '), 54);
        if (split_pos <= 15) {
            split_pos = 54;
        }
        return lines[0].left(split_pos).trimmed() + QStringLiteral("\n   ") +
               lines[0].mid(split_pos).trimmed();
    }
    if (lines.size() >= 2) {
        return lines[0].trimmed() + QStringLiteral("\n   ") + lines[1].trimmed();
    }
    return clean;
}

QString BuildSaveStateDialogStyleSheet() {
    const auto addon_pal = StormTheme::GetThemePalette();
    const QColor addon_acc(addon_pal.accent);
    // A-10: single consolidated dialog stylesheet for all Save State Manager panels, labels,
    // buttons and dynamic slot occupancy status (replaces 19 child setStyleSheet calls).
    return QStringLiteral(
               "QDialog { background-color: %1; color: %2; font-family: 'Segoe UI', sans-serif; }"
               "QLabel { color: %2; }"
               "QLineEdit { background-color: %3; color: %2; border: 1px solid %4; border-radius: 6px; padding: 7px 12px; font-size: 9pt; }"
               "QLineEdit:focus { border: 1.5px solid %5; }"
               "QTableWidget { background-color: %3; color: %2; gridline-color: %4; border: 1px solid %4; border-radius: 8px; selection-background-color: rgba(%6, %7, %8, 0.25); selection-color: #ffffff; font-size: 9pt; }"
               "QHeaderView::section { background-color: %9; color: %5; font-weight: bold; border: 1px solid %4; padding: 7px; font-size: 9pt; }"
               "QPushButton { background-color: %9; color: %2; border: 1px solid %4; border-radius: 6px; padding: 7px 16px; font-weight: bold; font-size: 8.5pt; }"
               "QPushButton:hover { background-color: %5; color: #FFFFFF; border-color: %5; }"
               "QPushButton#CopyBtn { background-color: %9; color: %5; border: 1px solid %5; }"
               "QPushButton#CopyBtn:hover { background-color: %5; color: #FFFFFF; }"
               "QMenu { background-color: %9; color: %2; border: 1px solid %4; padding: 4px; }"
               "QMenu::item:selected { background-color: %5; color: #FFFFFF; font-weight: bold; border-radius: 4px; }"
               "QFrame#SaveStateHeader {"
               "  background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 rgba(%6, %7, %8, 0.14), stop:0.5 rgba(30, 41, 59, 0.65), stop:1 rgba(16, 185, 129, 0.12));"
               "  border: 1px solid rgba(%6, %7, %8, 0.35); border-radius: 12px;"
               "}"
               "QLabel#SaveStateMainTitle { font-size: 12.5pt; font-weight: 800; color: %5; border: none; background: transparent; }"
               "QLabel#SaveStateSubtitle { font-size: 9pt; color: #FFFFFF; border: none; background: transparent; line-height: 1.25; }"
               "QLabel#SaveStateSlotsHeader { font-size: 10pt; font-weight: 700; color: #38BDF8; }"
               "QFrame#RightInspector {"
               "  background-color: rgba(15, 23, 42, 0.82); border: 1px solid rgba(56, 189, 248, 0.30); border-radius: 12px;"
               "}"
               "QLabel#SaveStatePreviewTitle { font-size: 11pt; font-weight: 800; color: #FFFFFF; }"
               "QLabel#SaveStatePreviewBox {"
               "  background-color: #070A10; border: 2px solid rgba(0, 229, 255, 0.45); border-radius: 12px;"
               "}"
               "QFrame#SaveStateMetaFrame {"
               "  background-color: rgba(30, 41, 59, 0.55); border: 1px solid rgba(148, 163, 184, 0.20); border-radius: 8px;"
               "}"
               "QLabel#SaveStateMetaStatus { font-size: 9.5pt; font-weight: 700; color: #FFFFFF; border: none; }"
               "QLabel#SaveStateMetaStatus[stormSlotOccupied=\"true\"] { color: #34D399; }"
               "QLabel#SaveStateMetaInfo { font-size: 9.5pt; color: #FFFFFF; border: none; }"
               "QPushButton#SaveStateLoadBtn {"
               "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #0284C7, stop:1 #0369A1);"
               "  color: #FFFFFF; border: 1px solid #38BDF8; font-size: 10pt; font-weight: 700; padding: 9px 16px;"
               "}"
               "QPushButton#SaveStateLoadBtn:hover {"
               "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #0EA5E9, stop:1 #0284C7); border-color: #38BDF8;"
               "}"
               "QPushButton#SaveStateLoadBtn:disabled { background: rgba(15, 23, 42, 0.5); color: #FFFFFF; border-color: rgba(71, 85, 105, 0.25); }"
               "QPushButton#SaveStateSaveBtn {"
               "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #059669, stop:1 #047857);"
               "  color: #FFFFFF; border: 1px solid #34D399; font-size: 10pt; font-weight: 700; padding: 9px 16px;"
               "}"
               "QPushButton#SaveStateSaveBtn:hover {"
               "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #10B981, stop:1 #059669); border-color: #34D399;"
               "}"
               "QPushButton#SaveStateSaveBtn:disabled { background: rgba(15, 23, 42, 0.5); color: #FFFFFF; border-color: rgba(71, 85, 105, 0.25); }"
               "QPushButton#SaveStateDeleteBtn { color: #FCA5A5; border-color: rgba(239, 68, 68, 0.45); }"
               "QPushButton#SaveStateDeleteBtn:hover { background-color: rgba(185, 28, 28, 0.45); color: #FFFFFF; border-color: #EF4444; }"
               "QPushButton#SaveStateDeleteBtn:disabled { color: #FFFFFF; border-color: rgba(71, 85, 105, 0.2); }"
               "QPushButton#SaveStateClearAllBtn { color: #FCD34D; border-color: rgba(245, 158, 11, 0.45); }"
               "QPushButton#SaveStateClearAllBtn:hover { background-color: rgba(180, 83, 9, 0.40); color: #FFFFFF; border-color: #F59E0B; }"
               "QPushButton#SaveStateClearAllBtn:disabled { color: #FFFFFF; border-color: rgba(71, 85, 105, 0.2); }"
               "QLabel#SaveStateFeedback { font-size: 9.5pt; font-weight: 700; color: #34D399; }")
        .arg(addon_pal.bg, addon_pal.textPrimary, addon_pal.surface, addon_pal.border,
             addon_pal.accent)
        .arg(addon_acc.red())
        .arg(addon_acc.green())
        .arg(addon_acc.blue())
        .arg(addon_pal.card);
}

void PopulateGameCombo(const SaveStateDialogUi& ui, const std::vector<GameComboItem>& items,
                       const QString& filter_text,
                       const std::function<QString(u64)>& resolve_title) {
    const u64 prev_tid = static_cast<u64>(ui.game_combo->currentData().toULongLong());
    ui.game_combo->blockSignals(true);
    ui.game_combo->clear();
    const QString f = filter_text.trimmed();
    int max_px = 540;
    const QFontMetrics fm(ui.game_combo->font());
    int restore_idx = 0;

    for (const auto& gi : items) {
        if (!f.isEmpty() && !gi.label.contains(f, Qt::CaseInsensitive)) {
            continue;
        }
        const int cur_idx = ui.game_combo->count();
        ui.game_combo->addItem(gi.label, QVariant::fromValue<qulonglong>(gi.tid));
        max_px = std::max(max_px, fm.horizontalAdvance(gi.label) + 64);
        if (gi.tid == prev_tid && prev_tid != 0) {
            restore_idx = cur_idx;
        }
    }
    if (ui.game_combo->count() == 0) {
        ui.game_combo->addItem(resolve_title(0), QVariant::fromValue<qulonglong>(0));
    } else {
        ui.game_combo->setCurrentIndex(restore_idx);
    }
    if (ui.game_combo->view()) {
        ui.game_combo->view()->setMinimumWidth(max_px);
    }
    ui.game_combo->blockSignals(false);
}

void BuildSaveStateHeader(QDialog& dlg, SaveStateDialogUi& ui, QVBoxLayout* root_layout,
                          const std::filesystem::path& savestates_dir,
                          const std::vector<GameComboItem>& game_items,
                          const std::function<QString(u64)>& resolve_title) {
    auto* header_frame = new QFrame(&dlg);
    header_frame->setObjectName(QStringLiteral("SaveStateHeader"));
    auto* header_layout = new QHBoxLayout(header_frame);
    header_layout->setContentsMargins(16, 10, 16, 10);
    header_layout->setSpacing(16);

    auto* title_col = new QVBoxLayout();
    title_col->setSpacing(4);
    auto* lbl_main_title = new QLabel(
        StormLang(QStringLiteral("МЕНЕДЖЕР БЫСТРЫХ СОХРАНЕНИЙ SESS 2"),
                  QStringLiteral("STORM SESS 2 SAVE STATE MANAGER"),
                  QStringLiteral("STORM SESS 2 SCHNELLSPEICHER-MANAGER"),
                  QStringLiteral("GESTIONNAIRE DE SAUVEGARDES SESS 2"),
                  QStringLiteral("STORM SESS 2 快速保存管理器"),
                  QStringLiteral("STORM SESS 2 クイックセーブマネージャー")),
        header_frame);
    lbl_main_title->setObjectName(QStringLiteral("SaveStateMainTitle"));
    title_col->addWidget(lbl_main_title);

    auto* lbl_subtitle = new QLabel(
        StormLang(
            QStringLiteral("Мгновенные снимки состояния памяти и GPU:\n• F5 - быстрое сохранение в Слот 1\n• F7 - быстрая загрузка из Слота 1\n• Управление 10 слотами, заметками и превью"),
            QStringLiteral("Instant RAM and GPU state snapshots:\n• F5 - Quick Save to Slot 1\n• F7 - Quick Load from Slot 1\n• Manage 10 slots, custom notes and live previews"),
            QStringLiteral("Sofortige RAM- und GPU-Schnappschüsse:\n• F5 - Schnellspeichern in Slot 1\n• F7 - Schnellladen aus Slot 1\n• Verwaltung von 10 Slots, Notizen und Vorschau"),
            QStringLiteral("Instantanés d'état RAM et GPU :\n• F5 - Sauvegarde rapide dans l'emplacement 1\n• F7 - Chargement rapide depuis l'emplacement 1\n• Gestion de 10 emplacements, notes et aperçus"),
            QStringLiteral("即时内存与 GPU 状态快照：\n• F5 - 快速保存到槽位 1\n• F7 - 从槽位 1 快速读取\n• 管理 10 个槽位、自定义备注与实时预览图"),
            QStringLiteral("高速メモリとGPU状態スナップショット:\n• F5 - スロット 1 にクイックセーブ\n• F7 - スロット 1 からクイックロード\n• 10スロット・メモ・ライブプレビュー管理")),
        header_frame);
    lbl_subtitle->setObjectName(QStringLiteral("SaveStateSubtitle"));
    title_col->addWidget(lbl_subtitle);
    header_layout->addLayout(title_col, 0);

    auto* selector_col = new QVBoxLayout();
    selector_col->setSpacing(6);

    auto* search_and_folder_row = new QHBoxLayout();
    search_and_folder_row->setSpacing(8);

    ui.game_search_edit = new QLineEdit(header_frame);
    ui.game_search_edit->setClearButtonEnabled(true);
    ui.game_search_edit->setMinimumWidth(420);
    ui.game_search_edit->setPlaceholderText(StormLang(
        QStringLiteral("Поиск игры по названию или Title ID (например: Animal Well, 010020D01AD24000)..."),
        QStringLiteral("Search game by title or Title ID (e.g. Animal Well, 010020D01AD24000)..."),
        QStringLiteral("Spiel nach Name oder Title-ID suchen..."),
        QStringLiteral("Rechercher un jeu par titre ou Title ID..."),
        QStringLiteral("按游戏名称或 Title ID 搜索..."),
        QStringLiteral("ゲーム名または Title ID で検索...")));
    search_and_folder_row->addWidget(ui.game_search_edit, 1);

    auto* btn_open_folder = new QPushButton(
        StormLang(QStringLiteral("📂 Папка"), QStringLiteral("📂 Folder"),
                  QStringLiteral("📂 Ordner"), QStringLiteral("📂 Dossier"),
                  QStringLiteral("📂 文件夹"), QStringLiteral("📂 フォルダ")),
        header_frame);
    btn_open_folder->setToolTip(StormLang(
        QStringLiteral("Открыть директорию хранения файлов быстрых сохранений (.ses) в Проводнике"),
        QStringLiteral("Open the save states directory (.ses) in File Explorer"),
        QStringLiteral("Speicherstatus-Ordner (.ses) im Explorer öffnen"),
        QStringLiteral("Ouvrir le dossier des sauvegardes rapides (.ses)"),
        QStringLiteral("在资源管理器中打开快速保存目录 (.ses)"),
        QStringLiteral("エクスプローラーでクイックセーブフォルダ (.ses) を開きます")));
    QObject::connect(btn_open_folder, &QPushButton::clicked, &dlg, [savestates_dir]() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(
            QString::fromStdString(Common::FS::PathToUTF8String(savestates_dir))));
    });
    search_and_folder_row->addWidget(btn_open_folder, 0);

    ui.btn_refresh_preview = new QPushButton(
        StormLang11(QStringLiteral("📷 Превью"), QStringLiteral("📷 Preview"),
                    QStringLiteral("📷 Vorschau"), QStringLiteral("📷 Aperçu"),
                    QStringLiteral("📷 Vista previa"), QStringLiteral("📷 Anteprima"),
                    QStringLiteral("📷 Prévia"), QStringLiteral("📷 刷新预览"),
                    QStringLiteral("📷 プレビュー"), QStringLiteral("📷 미리보기"),
                    QStringLiteral("📷 معاينة")),
        header_frame);
    ui.btn_refresh_preview->setToolTip(StormLang11(
        QStringLiteral("Захватить текущий игровой кадр с экрана и обновить превью выбранного слота"),
        QStringLiteral("Capture the current live game frame and refresh the selected slot's preview image"),
        QStringLiteral("Aktuelles Spielbild erfassen und Vorschau des ausgewählten Slots aktualisieren"),
        QStringLiteral("Capturer l'image actuelle du jeu et actualiser l'aperçu de l'emplacement sélectionné"),
        QStringLiteral("Capturar el fotograma actual del juego y actualizar la vista previa de la ranura"),
        QStringLiteral("Cattura il fotogramma di gioco attuale e aggiorna l'anteprima dello slot"),
        QStringLiteral("Capturar o quadro atual do jogo e atualizar a prévia do espaço selecionado"),
        QStringLiteral("捕获当前实时游戏画面并刷新所选槽位的预览图"),
        QStringLiteral("現在のゲーム画面をキャプチャして選択スロットのプレビューを更新します"),
        QStringLiteral("현재 실행 중인 게임 화면을 캡처하여 선택한 슬롯의 미리보기를 갱신합니다"),
        QStringLiteral("التقاط إطار اللعبة الحالي وتحديث صورة المعاينة للفتحة المحددة")));
    search_and_folder_row->addWidget(ui.btn_refresh_preview, 0);
    selector_col->addLayout(search_and_folder_row);

    ui.game_combo = new QComboBox(header_frame);
    ui.game_combo->setMinimumWidth(560);
    ui.game_combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    ui.game_combo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    if (ui.game_combo->view()) {
        ui.game_combo->view()->setTextElideMode(Qt::ElideNone);
    }
    ui.game_combo->setToolTip(StormLang(
        QStringLiteral("Выберите игру для просмотра и управления её слотами быстрых сохранений (отображаются полные названия и Title ID)"),
        QStringLiteral("Select a game to inspect and manage its save state slots (shows full titles and Title IDs)"),
        QStringLiteral("Wählen Sie ein Spiel aus, um dessen Speicher-Slots zu verwalten"),
        QStringLiteral("Sélectionnez un jeu pour gérer ses emplacements de sauvegarde"),
        QStringLiteral("选择游戏以查看和管理其快速保存槽位（显示完整名称与 ID）"),
        QStringLiteral("クイックセーブスロットを管理するゲームを選択します（フルネームとIDを表示）")));

    PopulateGameCombo(ui, game_items, QString(), resolve_title);
    selector_col->addWidget(ui.game_combo);
    header_layout->addLayout(selector_col, 1);

    root_layout->addWidget(header_frame);
}

QPushButton* CreateActionBtn(QDialog& dlg, const QString& text, const QString& tooltip,
                             const QString& object_name = {}) {
    auto* btn = new QPushButton(text, &dlg);
    if (!object_name.isEmpty()) {
        btn->setObjectName(object_name);
    }
    btn->setToolTip(tooltip);
    return btn;
}

void BuildSaveStateBody(QDialog& dlg, SaveStateDialogUi& ui, QVBoxLayout* root_layout) {
    auto* body_layout = new QHBoxLayout();
    body_layout->setSpacing(16);

    auto* left_col = new QVBoxLayout();
    left_col->setSpacing(8);

    ui.lbl_slots_header = new QLabel(&dlg);
    ui.lbl_slots_header->setObjectName(QStringLiteral("SaveStateSlotsHeader"));
    left_col->addWidget(ui.lbl_slots_header);

    ui.slot_list = new QListWidget(&dlg);
    ui.slot_list->setIconSize(QSize(136, 76));
    ui.slot_list->setSpacing(4);
    ui.slot_list->setWordWrap(true);
    ui.slot_list->setMinimumWidth(540);
    ui.slot_list->setToolTip(StormLang(
        QStringLiteral("Двойной щелчок по занятому слоту мгновенно загружает его в запущенную игру"),
        QStringLiteral("Double-click an occupied slot to immediately load it into the running game"),
        QStringLiteral("Doppelklicken Sie auf einen belegten Slot, um ihn sofort im laufenden Spiel zu laden"),
        QStringLiteral("Double-cliquez sur un emplacement occupé pour le charger immédiatement en jeu"),
        QStringLiteral("双击已占用的槽位可立即在运行中的游戏里加载该状态"),
        QStringLiteral("使用中のスロットをダブルクリックすると、実行中のゲームに即座にロードします")));
    left_col->addWidget(ui.slot_list, 1);
    body_layout->addLayout(left_col, 5);

    auto* right_frame = new QFrame(&dlg);
    right_frame->setMinimumWidth(560);
    right_frame->setObjectName(QStringLiteral("RightInspector"));
    auto* right_layout = new QVBoxLayout(right_frame);
    right_layout->setContentsMargins(16, 12, 16, 12);
    right_layout->setSpacing(8);

    ui.lbl_preview_title = new QLabel(&dlg);
    ui.lbl_preview_title->setObjectName(QStringLiteral("SaveStatePreviewTitle"));
    ui.lbl_preview_title->setWordWrap(true);
    right_layout->addWidget(ui.lbl_preview_title);

    ui.preview_box = new QLabel(&dlg);
    ui.preview_box->setObjectName(QStringLiteral("SaveStatePreviewBox"));
    ui.preview_box->setFixedSize(508, 286);
    ui.preview_box->setAlignment(Qt::AlignCenter);
    right_layout->addWidget(ui.preview_box, 0, Qt::AlignHCenter);

    auto* meta_frame = new QFrame(&dlg);
    meta_frame->setObjectName(QStringLiteral("SaveStateMetaFrame"));
    auto* meta_layout = new QGridLayout(meta_frame);
    meta_layout->setContentsMargins(12, 6, 12, 6);
    meta_layout->setHorizontalSpacing(16);
    meta_layout->setVerticalSpacing(4);

    ui.lbl_meta_status = new QLabel(&dlg);
    ui.lbl_meta_size = new QLabel(&dlg);
    ui.lbl_meta_date = new QLabel(&dlg);
    ui.lbl_meta_pages = new QLabel(&dlg);
    ui.lbl_meta_status->setObjectName(QStringLiteral("SaveStateMetaStatus"));
    ui.lbl_meta_size->setObjectName(QStringLiteral("SaveStateMetaInfo"));
    ui.lbl_meta_date->setObjectName(QStringLiteral("SaveStateMetaInfo"));
    ui.lbl_meta_pages->setObjectName(QStringLiteral("SaveStateMetaInfo"));
    meta_layout->addWidget(ui.lbl_meta_status, 0, 0);
    meta_layout->addWidget(ui.lbl_meta_size, 0, 1);
    meta_layout->addWidget(ui.lbl_meta_date, 1, 0);
    meta_layout->addWidget(ui.lbl_meta_pages, 1, 1);
    right_layout->addWidget(meta_frame);

    auto* note_row = new QHBoxLayout();
    note_row->setSpacing(8);
    ui.edit_note = new QPlainTextEdit(&dlg);
    ui.edit_note->setFixedHeight(58);
    ui.edit_note->setWordWrapMode(QTextOption::WordWrap);
    ui.edit_note->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    ui.edit_note->setPlaceholderText(StormLang(
        QStringLiteral("📝 Заметка к слоту в 2 ряда с переносом строк (например: «Перед боссом - 2-й этаж, все ключи собраны»)..."),
        QStringLiteral("📝 2-row wrapped slot note / label (e.g. 'Before Boss - 2nd floor, all keys collected')..."),
        QStringLiteral("📝 2-zeilige Slot-Notiz mit Zeilenumbruch (z. B. 'Vor dem Boss - alle Schlüssel')..."),
        QStringLiteral("📝 Note d'emplacement sur 2 lignes avec retour à la ligne..."),
        QStringLiteral("📝 双行自动换行槽位备注（例如：“Boss 战前 - 已收集所有钥匙”）..."),
        QStringLiteral("📝 2行折り返し対応スロットメモ（例：「ボス戦前 - 全アイテム回収済み」）...")));
    note_row->addWidget(ui.edit_note, 1);

    ui.btn_save_note = CreateActionBtn(
        dlg,
        StormLang(QStringLiteral("💾 Заметка"), QStringLiteral("💾 Save Note"),
                  QStringLiteral("💾 Notiz"), QStringLiteral("💾 Note"),
                  QStringLiteral("💾 保存备注"), QStringLiteral("💾 メモ保存")),
        StormLang(QStringLiteral("Сохранить текстовую заметку для выбранного слота"),
                  QStringLiteral("Save custom text note for the selected slot"),
                  QStringLiteral("Benutzerdefinierte Notiz für den ausgewählten Slot speichern"),
                  QStringLiteral("Enregistrer la note personnalisée pour l'emplacement sélectionné"),
                  QStringLiteral("为所选槽位保存自定义文本备注"),
                  QStringLiteral("選択したスロットのカスタムメモを保存します")));
    ui.btn_save_note->setFixedHeight(58);
    note_row->addWidget(ui.btn_save_note);
    right_layout->addLayout(note_row);

    auto* primary_row = new QHBoxLayout();
    primary_row->setSpacing(10);
    ui.btn_load_slot = CreateActionBtn(
        dlg,
        StormLang(QStringLiteral("Загрузить выбранный слот"), QStringLiteral("Load Selected Slot"),
                  QStringLiteral("Ausgewählten Slot laden"),
                  QStringLiteral("Charger l'emplacement"), QStringLiteral("加载所选槽位"),
                  QStringLiteral("選択スロットをロード")),
        StormLang(QStringLiteral("Мгновенно загрузить состояние из выбранного слота в запущенную игру"),
                  QStringLiteral("Immediately load the selected save state slot into the running game"),
                  QStringLiteral("Ausgewählten Slot sofort in das laufende Spiel laden"),
                  QStringLiteral("Charger immédiatement l'emplacement sélectionné dans le jeu en cours"),
                  QStringLiteral("立即将所选快速保存槽位加载到当前运行的游戏中"),
                  QStringLiteral("選択したスロットのステートを実行中のゲームに即座にロードします")),
        QStringLiteral("SaveStateLoadBtn"));
    primary_row->addWidget(ui.btn_load_slot, 1);

    ui.btn_save_slot = CreateActionBtn(
        dlg,
        StormLang(QStringLiteral("💾 Сохранить игру в этот слот"),
                  QStringLiteral("💾 Save Current Game to Slot"),
                  QStringLiteral("💾 Spiel in diesen Slot speichern"),
                  QStringLiteral("💾 Sauvegarder le jeu ici"),
                  QStringLiteral("💾 将当前游戏保存到此槽位"),
                  QStringLiteral("💾 現在のゲームをこのスロットに保存")),
        StormLang(QStringLiteral("Создать мгновенное сохранение запущенной игры и сохранить скриншот-превью в выбранный слот"),
                  QStringLiteral("Save the currently running game state and live preview screenshot into the selected slot"),
                  QStringLiteral("Aktuelles Spiel samt Vorschaubild in den ausgewählten Slot speichern"),
                  QStringLiteral("Sauvegarder le jeu en cours avec capture d'aperçu dans l'emplacement sélectionné"),
                  QStringLiteral("将当前运行的游戏状态与实时截图保存到所选槽位"),
                  QStringLiteral("実行中のゲーム状態とプレビュー画像をこのスロットに保存します")),
        QStringLiteral("SaveStateSaveBtn"));
    primary_row->addWidget(ui.btn_save_slot, 1);
    right_layout->addLayout(primary_row);

    auto* mgmt_grid = new QGridLayout();
    mgmt_grid->setHorizontalSpacing(10);
    mgmt_grid->setVerticalSpacing(8);

    ui.btn_copy_slot = CreateActionBtn(
        dlg,
        StormLang(QStringLiteral("Копировать в слот..."), QStringLiteral("Copy to Another Slot..."),
                  QStringLiteral("In anderen Slot kopieren..."),
                  QStringLiteral("Copier vers un emplacement..."),
                  QStringLiteral("复制到其他槽位..."), QStringLiteral("別のスロットにコピー...")),
        StormLang(QStringLiteral("Скопировать это сохранение вместе с превью и заметкой в другой слот (1-10)"),
                  QStringLiteral("Copy this save state, preview image, and note to another slot (1-10)"),
                  QStringLiteral("Diesen Speicherstand samt Vorschau und Notiz in einen anderen Slot (1-10) kopieren"),
                  QStringLiteral("Copier cette sauvegarde, son aperçu et sa note vers un autre emplacement (1-10)"),
                  QStringLiteral("将此保存状态、预览图和备注复制到另一个槽位 (1-10)"),
                  QStringLiteral("このセーブステート・プレビュー・メモを別のスロット (1-10) にコピーします")));

    ui.btn_swap_slot = CreateActionBtn(
        dlg,
        StormLang(QStringLiteral("🔀 Обменять / Переместить..."),
                  QStringLiteral("🔀 Swap / Move to Slot..."),
                  QStringLiteral("🔀 Mit Slot tauschen / verschieben..."),
                  QStringLiteral("🔀 Échanger / Déplacer..."),
                  QStringLiteral("🔀 交换 / 移动到槽位..."),
                  QStringLiteral("🔀 スロット入れ替え / 移動...")),
        StormLang(QStringLiteral("Поменять местами или переместить выбранный слот в другой слот (1-10)"),
                  QStringLiteral("Swap or move the selected slot with another slot (1-10)"),
                  QStringLiteral("Ausgewählten Slot mit einem anderen Slot (1-10) tauschen oder verschieben"),
                  QStringLiteral("Échanger ou déplacer l'emplacement sélectionné avec un autre (1-10)"),
                  QStringLiteral("将所选槽位与另一个槽位 (1-10) 交换或移动"),
                  QStringLiteral("選択したスロットを別のスロット (1-10) と入れ替えまたは移動します")));

    ui.btn_export_slot = CreateActionBtn(
        dlg,
        StormLang(QStringLiteral("📤 Экспорт файла .ses..."),
                  QStringLiteral("📤 Export .ses File..."),
                  QStringLiteral("📤 .ses-Datei exportieren..."),
                  QStringLiteral("📤 Exporter le fichier .ses..."),
                  QStringLiteral("📤 导出 .ses 文件..."),
                  QStringLiteral("📤 .ses ファイルをエクスポート...")),
        StormLang(QStringLiteral("Экспортировать файл сохранения (.ses) в любую внешнюю папку для резервной копии"),
                  QStringLiteral("Export the save state (.ses) file to an external folder for backup or sharing"),
                  QStringLiteral("Speicherstand (.ses) als Backup in einen beliebigen Ordner exportieren"),
                  QStringLiteral("Exporter le fichier de sauvegarde (.ses) vers un dossier externe"),
                  QStringLiteral("将快速保存文件 (.ses) 导出到外部文件夹进行备份"),
                  QStringLiteral("バックアップ用にセーブステート (.ses) を外部フォルダへエクスポートします")));

    ui.btn_import_slot = CreateActionBtn(
        dlg,
        StormLang(QStringLiteral("📥 Импорт файла .ses в слот..."),
                  QStringLiteral("📥 Import .ses into Slot..."),
                  QStringLiteral("📥 .ses in Slot importieren..."),
                  QStringLiteral("📥 Importer un .ses ici..."),
                  QStringLiteral("📥 导入 .ses 到此槽位..."),
                  QStringLiteral("📥 このスロットに .ses をインポート...")),
        StormLang(QStringLiteral("Импортировать внешний файл .ses в выбранный слот"),
                  QStringLiteral("Import an external .ses save state file into the selected slot"),
                  QStringLiteral("Externe .ses-Datei in den ausgewählten Slot importieren"),
                  QStringLiteral("Importer un fichier .ses externe dans l'emplacement sélectionné"),
                  QStringLiteral("将外部 .ses 快速保存文件导入到当前选中的槽位"),
                  QStringLiteral("外部の .ses ファイルをこのスロットにインポートします")));

    ui.btn_delete_slot = CreateActionBtn(
        dlg,
        StormLang(QStringLiteral("🗑️ Удалить из слота"), QStringLiteral("🗑️ Delete Slot"),
                  QStringLiteral("🗑️ Slot löschen"),
                  QStringLiteral("🗑️ Supprimer l'emplacement"),
                  QStringLiteral("🗑️ 删除此槽位"), QStringLiteral("🗑️ このスロットを削除")),
        StormLang(QStringLiteral("Удалить файл сохранения, превью и заметку из выбранного слота"),
                  QStringLiteral("Delete the save state file, preview screenshot, and note from the selected slot"),
                  QStringLiteral("Speicherstand, Vorschaubild und Notiz aus dem ausgewählten Slot löschen"),
                  QStringLiteral("Supprimer la sauvegarde, l'aperçu et la note de l'emplacement sélectionné"),
                  QStringLiteral("删除所选槽位中的快速保存文件、预览图和备注"),
                  QStringLiteral("選択したスロットのセーブデータ・プレビュー・メモを削除します")),
        QStringLiteral("SaveStateDeleteBtn"));

    ui.btn_clear_all = CreateActionBtn(
        dlg,
        StormLang(QStringLiteral("🧹 Очистить все слоты игры"),
                  QStringLiteral("🧹 Clear All Game Slots"),
                  QStringLiteral("🧹 Alle Slots des Spiels leeren"),
                  QStringLiteral("🧹 Vider tous les emplacements"),
                  QStringLiteral("🧹 清空该游戏所有槽位"),
                  QStringLiteral("🧹 このゲームの全スロットを消去")),
        StormLang(QStringLiteral("Удалить все быстрые сохранения (слоты 1-10) для выбранной игры"),
                  QStringLiteral("Delete all save state slots (1-10) for the currently selected game"),
                  QStringLiteral("Alle Speicher-Slots (1-10) für das ausgewählte Spiel löschen"),
                  QStringLiteral("Supprimer tous les emplacements (1-10) pour le jeu sélectionné"),
                  QStringLiteral("删除当前所选游戏的所有快速保存槽位 (1-10)"),
                  QStringLiteral("選択されているゲームの全スロット (1-10) を一括削除します")),
        QStringLiteral("SaveStateClearAllBtn"));

    mgmt_grid->addWidget(ui.btn_copy_slot, 0, 0);
    mgmt_grid->addWidget(ui.btn_swap_slot, 0, 1);
    mgmt_grid->addWidget(ui.btn_export_slot, 1, 0);
    mgmt_grid->addWidget(ui.btn_import_slot, 1, 1);
    mgmt_grid->addWidget(ui.btn_delete_slot, 2, 0);
    mgmt_grid->addWidget(ui.btn_clear_all, 2, 1);
    right_layout->addLayout(mgmt_grid);

    auto* footer_row = new QHBoxLayout();
    ui.lbl_status_feedback = new QLabel(&dlg);
    ui.lbl_status_feedback->setObjectName(QStringLiteral("SaveStateFeedback"));
    footer_row->addWidget(ui.lbl_status_feedback, 1);

    auto* btn_close = new QPushButton(
        StormLang(QStringLiteral("Закрыть"), QStringLiteral("Close"),
                  QStringLiteral("Schließen"), QStringLiteral("Fermer"),
                  QStringLiteral("关闭"), QStringLiteral("閉じる")),
        &dlg);
    QObject::connect(btn_close, &QPushButton::clicked, &dlg, &QDialog::accept);
    footer_row->addWidget(btn_close);
    right_layout->addLayout(footer_row);

    body_layout->addWidget(right_frame, 5);
    root_layout->addLayout(body_layout, 1);
}

} // namespace

void MainWindow::OnSaveStateManager() {
    const auto savestates_dir =
        Common::FS::GetEdenPath(Common::FS::EdenPath::SaveDir) / "savestates";
    std::error_code dir_ec;
    std::filesystem::create_directories(savestates_dir, dir_ec);

    u64 active_tid = 0;
    if (emulation_running && QtCommon::system && QtCommon::system->IsPoweredOn()) {
        active_tid = QtCommon::system->GetApplicationProcessProgramID();
    }
    const std::vector<u64> title_ids =
        CollectSaveStateTitleIds(active_tid, m_current_addons_title_id, savestates_dir);

    if (emulation_running) {
        CaptureMissingSaveStatePreviews(active_tid, render_window);
    }

    std::vector<GameComboItem> all_game_items;
    all_game_items.reserve(title_ids.size() + 1);
    for (u64 tid : title_ids) {
        all_game_items.push_back({tid, ResolveSaveStateGameTitle(tid)});
    }
    if (all_game_items.empty()) {
        all_game_items.push_back({0, ResolveSaveStateGameTitle(0)});
    }

    SaveStateDialogUi ui_state;
    QDialog dlg(this);
    dlg.setWindowTitle(StormLang(
        QStringLiteral("Менеджер быстрых сохранений (STORM SESS 2)"),
        QStringLiteral("Save State Manager (STORM SESS 2)"),
        QStringLiteral("Schnellspeicher-Manager (STORM SESS 2)"),
        QStringLiteral("Gestionnaire de sauvegardes rapides (STORM SESS 2)"),
        QStringLiteral("快速保存管理器 (STORM SESS 2)"),
        QStringLiteral("クイックセーブマネージャー (STORM SESS 2)")));
    dlg.setWindowFlags(dlg.windowFlags() & ~Qt::WindowContextHelpButtonHint);
    dlg.setMinimumSize(1140, 720);
    dlg.resize(1220, 770);
    dlg.setStyleSheet(BuildSaveStateDialogStyleSheet());

    auto* root_layout = new QVBoxLayout(&dlg);
    root_layout->setContentsMargins(18, 14, 18, 14);
    root_layout->setSpacing(10);

    BuildSaveStateHeader(dlg, ui_state, root_layout, savestates_dir, all_game_items,
                         &MainWindow::ResolveSaveStateGameTitle);
    BuildSaveStateBody(dlg, ui_state, root_layout);

    auto refresh_list = [&ui_state]() {
        const u64 tid = GetSelectedTid(ui_state);
        const int prev_row = std::clamp(ui_state.slot_list->currentRow(), 0, kMaxSlots - 1);
        ui_state.slot_list->blockSignals(true);
        ui_state.slot_list->clear();

        int occupied_count = 0;
        double total_mb = 0.0;
        for (int s = 1; s <= kMaxSlots; ++s) {
            const SaveStateSlotViewInfo snap = LoadSaveStateSlotViewInfo(tid, s);
            if (snap.exists) {
                ++occupied_count;
                total_mb += snap.mb;
            }
            const QString slot_badge =
                (s == 1)
                    ? StormLang(QStringLiteral("Слот 1  [Быстрое сохранение F5 / F7]"),
                                QStringLiteral("Slot 1  [Quick Save F5 / F7]"),
                                QStringLiteral("Slot 1  [Schnellspeichern F5 / F7]"),
                                QStringLiteral("Emplacement 1  [Sauvegarde rapide F5 / F7]"),
                                QStringLiteral("槽位 1  [快速保存 F5 / F7]"),
                                QStringLiteral("スロット 1  [クイックセーブ F5 / F7]"))
                    : StormLang(QStringLiteral("Слот %1").arg(s), QStringLiteral("Slot %1").arg(s),
                                QStringLiteral("Slot %1").arg(s),
                                QStringLiteral("Emplacement %1").arg(s),
                                QStringLiteral("槽位 %1").arg(s),
                                QStringLiteral("スロット %1").arg(s));

            QString item_text = slot_badge + QStringLiteral("\n");
            if (snap.exists) {
                item_text += QObject::tr("%1 МБ  -  %2  -  %3 страниц 4КБ")
                                 .arg(QString::number(snap.mb, 'f', 2), snap.dt_str)
                                 .arg(snap.num_stored_pages);
                if (!snap.note_str.isEmpty()) {
                    item_text += QStringLiteral("\n") + FormatNoteTwoRows(snap.note_str);
                }
            } else {
                item_text += StormLang(
                    QStringLiteral("[Пусто - доступно для сохранения или копирования]"),
                    QStringLiteral("[Empty - available for saving or copying]"),
                    QStringLiteral("[Leer - verfügbar zum Speichern oder Kopieren]"),
                    QStringLiteral("[Vide - disponible pour sauvegarder ou copier]"),
                    QStringLiteral("[空 - 可用于保存或复制]"),
                    QStringLiteral("[空 - 保存またはコピー可能]"));
            }

            const QPixmap scaled_thumb =
                snap.preview.scaled(136, 76, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            QIcon slot_icon;
            slot_icon.addPixmap(scaled_thumb, QIcon::Normal);
            slot_icon.addPixmap(scaled_thumb, QIcon::Selected);
            slot_icon.addPixmap(scaled_thumb, QIcon::Active);
            auto* item = new QListWidgetItem(slot_icon, item_text);
            item->setSizeHint(QSize(500, !snap.note_str.isEmpty() ? 104 : 88));
            ui_state.slot_list->addItem(item);
        }

        ui_state.lbl_slots_header->setText(StormLang(
            QStringLiteral("Слоты сохранений (занято: %1 из %2 - общий объём: %3 МБ):")
                .arg(occupied_count).arg(kMaxSlots).arg(QString::number(total_mb, 'f', 2)),
            QStringLiteral("Save State Slots (used: %1 of %2 - total size: %3 MB):")
                .arg(occupied_count).arg(kMaxSlots).arg(QString::number(total_mb, 'f', 2)),
            QStringLiteral("Speicher-Slots (belegt: %1 von %2 - Gesamtgröße: %3 MB):")
                .arg(occupied_count).arg(kMaxSlots).arg(QString::number(total_mb, 'f', 2)),
            QStringLiteral("Emplacements (utilisés : %1 sur %2 - taille totale : %3 Mo) :")
                .arg(occupied_count).arg(kMaxSlots).arg(QString::number(total_mb, 'f', 2)),
            QStringLiteral("保存槽位（已用：%1 / %2 - 总大小：%3 MB）：")
                .arg(occupied_count).arg(kMaxSlots).arg(QString::number(total_mb, 'f', 2)),
            QStringLiteral("セーブスロット（使用中: %1 / %2 - 合計サイズ: %3 MB）:")
                .arg(occupied_count).arg(kMaxSlots).arg(QString::number(total_mb, 'f', 2))));

        ui_state.btn_clear_all->setEnabled(occupied_count > 0);
        ui_state.slot_list->setCurrentRow(prev_row);
        ui_state.slot_list->blockSignals(false);
    };

    auto update_inspector = [this, &ui_state, active_tid]() {
        const u64 tid = GetSelectedTid(ui_state);
        const int s = GetSelectedSlot(ui_state);
        const SaveStateSlotViewInfo snap = LoadSaveStateSlotViewInfo(tid, s);
        const QString game_title = ResolveSaveStateGameTitle(tid);

        ui_state.lbl_preview_title->setText(StormLang(
            QStringLiteral("🎯 Слот #%1 - %2").arg(s).arg(game_title),
            QStringLiteral("🎯 Slot #%1 - %2").arg(s).arg(game_title),
            QStringLiteral("🎯 Slot #%1 - %2").arg(s).arg(game_title),
            QStringLiteral("🎯 Emplacement #%1 - %2").arg(s).arg(game_title),
            QStringLiteral("🎯 槽位 #%1 - %2").arg(s).arg(game_title),
            QStringLiteral("🎯 スロット #%1 - %2").arg(s).arg(game_title)));
        ui_state.preview_box->setPixmap(
            snap.preview.scaled(504, 282, Qt::KeepAspectRatio, Qt::SmoothTransformation));

        if (snap.exists) {
            ui_state.lbl_meta_status->setText(StormLang(
                QStringLiteral("🟢 Статус: Готов (SESS %1)").arg(snap.version),
                QStringLiteral("🟢 Status: Ready (SESS %1)").arg(snap.version),
                QStringLiteral("🟢 Status: Bereit (SESS %1)").arg(snap.version),
                QStringLiteral("🟢 Statut : Prêt (SESS %1)").arg(snap.version),
                QStringLiteral("🟢 状态：就绪 (SESS %1)").arg(snap.version),
                QStringLiteral("🟢 状態: 準備完了 (SESS %1)").arg(snap.version)));
            StormDesign::ApplyDynamicProperty(ui_state.lbl_meta_status, "stormSlotOccupied", true);
            ui_state.lbl_meta_size->setText(StormLang(
                QStringLiteral("Размер: %1 МБ").arg(QString::number(snap.mb, 'f', 2)),
                QStringLiteral("Size: %1 MB").arg(QString::number(snap.mb, 'f', 2)),
                QStringLiteral("Größe: %1 MB").arg(QString::number(snap.mb, 'f', 2)),
                QStringLiteral("Taille : %1 Mo").arg(QString::number(snap.mb, 'f', 2)),
                QStringLiteral("大小：%1 MB").arg(QString::number(snap.mb, 'f', 2)),
                QStringLiteral("サイズ: %1 MB").arg(QString::number(snap.mb, 'f', 2))));
            ui_state.lbl_meta_date->setText(StormLang(
                QStringLiteral("Создан: %1").arg(snap.dt_str),
                QStringLiteral("Created: %1").arg(snap.dt_str),
                QStringLiteral("Erstellt: %1").arg(snap.dt_str),
                QStringLiteral("Créé : %1").arg(snap.dt_str),
                QStringLiteral("创建时间：%1").arg(snap.dt_str),
                QStringLiteral("作成日時: %1").arg(snap.dt_str)));
            ui_state.lbl_meta_pages->setText(StormLang(
                QStringLiteral("Страниц 4 КБ: %1 - Потоков: %2")
                    .arg(snap.num_stored_pages).arg(snap.num_threads),
                QStringLiteral("4KB Pages: %1 - Threads: %2")
                    .arg(snap.num_stored_pages).arg(snap.num_threads),
                QStringLiteral("4KB-Seiten: %1 - Threads: %2")
                    .arg(snap.num_stored_pages).arg(snap.num_threads),
                QStringLiteral("Pages 4 Ko : %1 - Threads : %2")
                    .arg(snap.num_stored_pages).arg(snap.num_threads),
                QStringLiteral("4KB 页面：%1 - 线程：%2")
                    .arg(snap.num_stored_pages).arg(snap.num_threads),
                QStringLiteral("4KBページ: %1 - スレッド: %2")
                    .arg(snap.num_stored_pages).arg(snap.num_threads)));
        } else {
            ui_state.lbl_meta_status->setText(StormLang(
                QStringLiteral("Статус: Слот пуст"), QStringLiteral("Status: Slot is Empty"),
                QStringLiteral("Status: Slot ist leer"), QStringLiteral("Statut : Emplacement vide"),
                QStringLiteral("状态：槽位为空"), QStringLiteral("状態: 空きスロット")));
            StormDesign::ApplyDynamicProperty(ui_state.lbl_meta_status, "stormSlotOccupied", false);
            ui_state.lbl_meta_size->setText(QStringLiteral("-"));
            ui_state.lbl_meta_date->setText(QStringLiteral("-"));
            ui_state.lbl_meta_pages->setText(QStringLiteral("-"));
        }

        ui_state.edit_note->setPlainText(snap.note_str);
        ui_state.edit_note->setEnabled(tid != 0);
        ui_state.btn_save_note->setEnabled(tid != 0);

        const bool game_matches_running = emulation_running && QtCommon::system &&
                                          QtCommon::system->IsPoweredOn() &&
                                          (active_tid != 0 && active_tid == tid);
        ui_state.btn_load_slot->setEnabled(snap.exists && game_matches_running);
        ui_state.btn_save_slot->setEnabled(game_matches_running);
        ui_state.btn_copy_slot->setEnabled(snap.exists);
        ui_state.btn_swap_slot->setEnabled(snap.exists);
        ui_state.btn_export_slot->setEnabled(snap.exists);
        ui_state.btn_import_slot->setEnabled(tid != 0);
        ui_state.btn_delete_slot->setEnabled(snap.exists);
    };

    auto sync_ui = [this, &refresh_list, &update_inspector](bool refresh_menus) {
        refresh_list();
        update_inspector();
        if (refresh_menus) {
            RefreshSaveStateMenus();
        }
    };

    connect(ui_state.game_search_edit, &QLineEdit::textChanged, &dlg,
            [&ui_state, &all_game_items, sync_ui](const QString& txt) {
                PopulateGameCombo(ui_state, all_game_items, txt,
                                  &MainWindow::ResolveSaveStateGameTitle);
                sync_ui(false);
            });
    connect(ui_state.game_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), &dlg,
            [sync_ui]() { sync_ui(false); });
    connect(ui_state.slot_list, &QListWidget::currentRowChanged, &dlg,
            [&update_inspector](int) { update_inspector(); });
    connect(ui_state.slot_list, &QListWidget::itemDoubleClicked, &dlg,
            [&ui_state](QListWidgetItem*) {
                if (ui_state.btn_load_slot->isEnabled()) {
                    ui_state.btn_load_slot->click();
                }
            });

    connect(ui_state.btn_save_note, &QPushButton::clicked, &dlg, [&ui_state, sync_ui]() {
        const u64 tid = GetSelectedTid(ui_state);
        const int s = GetSelectedSlot(ui_state);
        if (tid == 0) {
            return;
        }
        WriteSaveStateSlotNote(tid, s, ui_state.edit_note->toPlainText());
        sync_ui(false);
        ui_state.lbl_status_feedback->setText(StormLang(
            QStringLiteral("Заметка для Слота %1 сохранена").arg(s),
            QStringLiteral("Note saved for Slot %1").arg(s),
            QStringLiteral("Notiz für Slot %1 gespeichert").arg(s),
            QStringLiteral("Note enregistrée pour l'emplacement %1").arg(s),
            QStringLiteral("槽位 %1 的备注已保存").arg(s),
            QStringLiteral("スロット %1 のメモを保存しました").arg(s)));
    });

    connect(ui_state.btn_load_slot, &QPushButton::clicked, &dlg, [this, &dlg, &ui_state]() {
        const int s = GetSelectedSlot(ui_state);
        dlg.accept();
        OnLoadStateSlot(s);
    });

    connect(ui_state.btn_save_slot, &QPushButton::clicked, &dlg,
            [this, &dlg, &ui_state, sync_ui]() {
                const int s = GetSelectedSlot(ui_state);
                const u64 tid = GetSelectedTid(ui_state);
                OnSaveStateSlot(s);
                if (!ui_state.edit_note->toPlainText().trimmed().isEmpty() && tid != 0) {
                    WriteSaveStateSlotNote(tid, s, ui_state.edit_note->toPlainText());
                }
                ui_state.btn_save_slot->setEnabled(false);
                auto* watcher = new QFutureWatcher<void>(&dlg);
                connect(watcher, &QFutureWatcher<void>::finished, &dlg,
                        [&ui_state, sync_ui, watcher]() {
                            watcher->deleteLater();
                            ui_state.btn_save_slot->setEnabled(true);
                            sync_ui(true);
                            const int cur_s = GetSelectedSlot(ui_state);
                            ui_state.lbl_status_feedback->setText(StormLang(
                                QStringLiteral("Состояние игры и превью сохранены в Слот %1!")
                                    .arg(cur_s),
                                QStringLiteral("Game state and preview saved to Slot %1!")
                                    .arg(cur_s),
                                QStringLiteral("Spielstatus und Vorschau in Slot %1 gespeichert!")
                                    .arg(cur_s),
                                QStringLiteral("État du jeu et aperçu enregistrés dans l'emplacement %1 !")
                                    .arg(cur_s),
                                QStringLiteral("游戏状态与预览图已保存到槽位 %1！").arg(cur_s),
                                QStringLiteral("スロット %1 にゲーム状態とプレビューを保存しました！")
                                    .arg(cur_s)));
                        });
                watcher->setFuture(
                    QtConcurrent::run([]() { Core::WaitForPendingSaveStateFlush(); }));
            });

    connect(ui_state.btn_refresh_preview, &QPushButton::clicked, &dlg,
            [this, &ui_state, sync_ui]() {
                const u64 tid = GetSelectedTid(ui_state);
                const int s = GetSelectedSlot(ui_state);
                if (tid == 0 || !emulation_running || !render_window || !QtCommon::system ||
                    !QtCommon::system->IsPoweredOn()) {
                    ui_state.lbl_status_feedback->setText(StormLang11(
                        QStringLiteral("⚠️ Запустите игру, чтобы захватить живой скриншот-превью"),
                        QStringLiteral("⚠️ Launch the game first to capture a live preview screenshot"),
                        QStringLiteral("⚠️ Starten Sie zuerst das Spiel, um ein Live-Vorschaubild aufzunehmen"),
                        QStringLiteral("⚠️ Lancez d'abord le jeu pour capturer un aperçu en direct"),
                        QStringLiteral("⚠️ Inicie el juego primero para capturar una vista previa en vivo"),
                        QStringLiteral("⚠️ Avvia prima il gioco per catturare un'anteprima dal vivo"),
                        QStringLiteral("⚠️ Inicie o jogo primeiro para capturar uma prévia ao vivo"),
                        QStringLiteral("⚠️ 请先运行游戏以捕获实时预览截图"),
                        QStringLiteral("⚠️ ライブプレビューを撮影するには先にゲームを起動してください"),
                        QStringLiteral("⚠️ 실시간 미리보기를 캡처하려면 먼저 게임을 실행하세요"),
                        QStringLiteral("⚠️ يرجى تشغيل اللعبة أولاً لالتقاط معاينة حية")));
                    return;
                }
                auto png_p = Core::GetSaveStatePath(tid, static_cast<u32>(s));
                png_p.replace_extension(".png");
                const QString qpreview =
                    QString::fromStdString(Common::FS::PathToUTF8String(png_p));
                QFile::remove(qpreview);
                render_window->CaptureScreenshot(qpreview);
                sync_ui(false);
                ui_state.lbl_status_feedback->setText(StormLang11(
                    QStringLiteral("📷 Превью Слота %1 успешно обновлено из кадра игры!").arg(s),
                    QStringLiteral("📷 Slot %1 preview refreshed from live game frame!").arg(s),
                    QStringLiteral("📷 Vorschau für Slot %1 aus aktuellem Spielbild aktualisiert!").arg(s),
                    QStringLiteral("📷 Aperçu de l'emplacement %1 actualisé !").arg(s),
                    QStringLiteral("📷 ¡Vista previa de la ranura %1 actualizada!").arg(s),
                    QStringLiteral("📷 Anteprima dello Slot %1 aggiornata!").arg(s),
                    QStringLiteral("📷 Prévia do Espaço %1 atualizada!").arg(s),
                    QStringLiteral("📷 槽位 %1 的预览图已从实时画面更新！").arg(s),
                    QStringLiteral("📷 スロット %1 のプレビューを更新しました！").arg(s),
                    QStringLiteral("📷 슬롯 %1 미리보기가 갱신되었습니다!").arg(s),
                    QStringLiteral("📷 تم تحديث معاينة الفتحة %1 بنجاح!").arg(s)));
            });

    connect(ui_state.btn_copy_slot, &QPushButton::clicked, &dlg, [&dlg, &ui_state, sync_ui]() {
        const u64 tid = GetSelectedTid(ui_state);
        const int src = GetSelectedSlot(ui_state);
        int dst = 0;
        if (!CopyOrSwapSaveStateSlot(&dlg, tid, src, false, &dst)) {
            return;
        }
        ui_state.slot_list->setCurrentRow(dst - 1);
        sync_ui(true);
        ui_state.lbl_status_feedback->setText(StormLang(
            QStringLiteral("Слот %1 успешно скопирован в Слот %2!").arg(src).arg(dst),
            QStringLiteral("Slot %1 copied to Slot %2!").arg(src).arg(dst),
            QStringLiteral("Slot %1 in Slot %2 kopiert!").arg(src).arg(dst),
            QStringLiteral("Emplacement %1 copié vers %2 !").arg(src).arg(dst),
            QStringLiteral("槽位 %1 已复制到槽位 %2！").arg(src).arg(dst),
            QStringLiteral("スロット %1 をスロット %2 にコピーしました！").arg(src).arg(dst)));
    });

    connect(ui_state.btn_swap_slot, &QPushButton::clicked, &dlg, [&dlg, &ui_state, sync_ui]() {
        const u64 tid = GetSelectedTid(ui_state);
        const int src = GetSelectedSlot(ui_state);
        int dst = 0;
        if (!CopyOrSwapSaveStateSlot(&dlg, tid, src, true, &dst)) {
            return;
        }
        ui_state.slot_list->setCurrentRow(dst - 1);
        sync_ui(true);
        ui_state.lbl_status_feedback->setText(StormLang(
            QStringLiteral("🔀 Слот %1 и Слот %2 успешно обменялись местами!").arg(src).arg(dst),
            QStringLiteral("🔀 Slot %1 and Slot %2 swapped!").arg(src).arg(dst),
            QStringLiteral("🔀 Slot %1 und Slot %2 getauscht!").arg(src).arg(dst),
            QStringLiteral("🔀 Emplacements %1 et %2 échangés !").arg(src).arg(dst),
            QStringLiteral("🔀 槽位 %1 与槽位 %2 已交换！").arg(src).arg(dst),
            QStringLiteral("🔀 スロット %1 とスロット %2 を入れ替えました！").arg(src).arg(dst)));
    });

    connect(ui_state.btn_export_slot, &QPushButton::clicked, &dlg, [&dlg, &ui_state]() {
        const u64 tid = GetSelectedTid(ui_state);
        const int s = GetSelectedSlot(ui_state);
        if (ExportSaveStateSlot(&dlg, tid, s)) {
            ui_state.lbl_status_feedback->setText(StormLang(
                QStringLiteral("📤 Слот %1 экспортирован!").arg(s),
                QStringLiteral("📤 Slot %1 exported!").arg(s),
                QStringLiteral("📤 Slot %1 exportiert!").arg(s),
                QStringLiteral("📤 Emplacement %1 exporté !").arg(s),
                QStringLiteral("📤 槽位 %1 已导出！").arg(s),
                QStringLiteral("📤 スロット %1 をエクスポートしました！").arg(s)));
        }
    });

    connect(ui_state.btn_import_slot, &QPushButton::clicked, &dlg, [&dlg, &ui_state, sync_ui]() {
        const u64 tid = GetSelectedTid(ui_state);
        const int s = GetSelectedSlot(ui_state);
        if (!ImportSaveStateSlot(&dlg, tid, s)) {
            return;
        }
        sync_ui(true);
        ui_state.lbl_status_feedback->setText(StormLang(
            QStringLiteral("📥 Файл успешно импортирован в Слот %1!").arg(s),
            QStringLiteral("📥 File imported into Slot %1!").arg(s),
            QStringLiteral("📥 Datei in Slot %1 importiert!").arg(s),
            QStringLiteral("📥 Fichier importé dans l'emplacement %1 !").arg(s),
            QStringLiteral("📥 文件已导入到槽位 %1！").arg(s),
            QStringLiteral("📥 スロット %1 にインポートしました！").arg(s)));
    });

    connect(ui_state.btn_delete_slot, &QPushButton::clicked, &dlg, [&dlg, &ui_state, sync_ui]() {
        const u64 tid = GetSelectedTid(ui_state);
        const int s = GetSelectedSlot(ui_state);
        if (!DeleteSaveStateSlot(&dlg, tid, s, false)) {
            return;
        }
        sync_ui(true);
        ui_state.lbl_status_feedback->setText(StormLang(
            QStringLiteral("🗑️ Слот %1 очищен").arg(s), QStringLiteral("🗑️ Slot %1 deleted").arg(s),
            QStringLiteral("🗑️ Slot %1 gelöscht").arg(s),
            QStringLiteral("🗑️ Emplacement %1 supprimé").arg(s),
            QStringLiteral("🗑️ 槽位 %1 已删除").arg(s),
            QStringLiteral("🗑️ スロット %1 を削除しました").arg(s)));
    });

    connect(ui_state.btn_clear_all, &QPushButton::clicked, &dlg, [&dlg, &ui_state, sync_ui]() {
        const u64 tid = GetSelectedTid(ui_state);
        if (!DeleteSaveStateSlot(&dlg, tid, 0, true)) {
            return;
        }
        sync_ui(true);
        ui_state.lbl_status_feedback->setText(StormLang(
            QStringLiteral("🧹 Все слоты выбранной игры очищены"),
            QStringLiteral("🧹 All slots for the selected game cleared"),
            QStringLiteral("🧹 Alle Slots für das Spiel wurden geleert"),
            QStringLiteral("🧹 Tous les emplacements du jeu ont été vidés"),
            QStringLiteral("🧹 所选游戏的所有槽位已清空"),
            QStringLiteral("🧹 選択したゲームの全スロットを消去しました")));
    });

    sync_ui(false);
    if (active_tid != 0 && render_window) {
        QTimer::singleShot(280, &dlg, [sync_ui]() { sync_ui(false); });
    }
    dlg.exec();
    RefreshSaveStateMenus();
}
