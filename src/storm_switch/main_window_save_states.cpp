// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

// Z-17: Core save/load state slots, preview rendering, and slot file operations.
// Save State Manager dialog UI lives in main_window_save_states_dialog.cpp.

#include "storm_switch/main_window_internal.h"

namespace {

constexpr int kMaxSaveStateSlots = 10;

bool ValidateSaveStateModeAllowed(u64 title_id, QStatusBar* status_bar,
                                  InGameNotificationOverlay* notification) {
    const auto save_mode = Settings::values.save_states_mode.GetValue();
    if (save_mode == Settings::SaveStatesMode::Off) {
        const QString off_msg = StormLang11(
            QStringLiteral("Быстрые сохранения отключены в настройках (Параметры -> Система)."),
            QStringLiteral("Save states are disabled in settings (Configure -> System)."),
            QStringLiteral("Schnellspeichern ist in den Einstellungen deaktiviert (Einstellungen -> System)."),
            QStringLiteral("Les sauvegardes rapides sont désactivées dans les paramètres (Paramètres -> Système)."),
            QStringLiteral("El guardado rápido está desactivado en la configuración (Configuración -> Sistema)."),
            QStringLiteral("I salvataggi rapidi sono disattivati nelle impostazioni (Impostazioni -> Sistema)."),
            QStringLiteral("Os salvamentos rápidos estão desativados nas configurações (Configurações -> Sistema)."),
            QStringLiteral("快速保存在设置中已禁用 (设置 -> 系统)。"),
            QStringLiteral("クイックセーブは設定で無効化されています (設定 -> システム)。"),
            QStringLiteral("설정에서 빠른 저장이 비활성화되었습니다 (설정 -> 시스템)."),
            QStringLiteral("الحفظ السريع معطل في الإعدادات (الإعدادات -> النظام)."));
        status_bar->showMessage(off_msg, 4000);
        if (notification) {
            notification->ShowNotification(QStringLiteral("STORM SWITCH"), off_msg,
                                           QColor(245, 158, 11), QString{}, 3000);
        }
        return false;
    }

    if (save_mode == Settings::SaveStatesMode::VerifiedOnly &&
        !Core::IsTitleSaveStateVerified(title_id)) {
        const QString unsupp_msg = StormLang11(
            QStringLiteral("Быстрые сохранения для этой игры не поддерживаются. Используйте сохранения внутри игры. Включить экспериментальный режим можно в Параметры -> Система."),
            QStringLiteral("Save states are not supported for this game. Use in-game saves. Experimental mode can be enabled in Configure -> System."),
            QStringLiteral("Schnellspeichern wird für dieses Spiel nicht unterstützt. Nutzen Sie Speicherstände im Spiel. Der experimentelle Modus kann unter Einstellungen -> System aktiviert werden."),
            QStringLiteral("Les sauvegardes rapides ne sont pas prises en charge pour ce jeu. Utilisez les sauvegardes en jeu. Le mode expérimental peut être activé dans Paramètres -> Système."),
            QStringLiteral("El guardado rápido no es compatible con este juego. Usa el guardado del juego. El modo experimental se puede activar en Configuración -> Sistema."),
            QStringLiteral("I salvataggi rapidi non sono supportati per questo gioco. Usa i salvataggi in-game. La modalità sperimentale può essere attivata in Impostazioni -> Sistema."),
            QStringLiteral("Os salvamentos rápidos não são suportados para este jogo. Use os salvamentos internos do jogo. O modo experimental pode ser ativado em Configurações -> Sistema."),
            QStringLiteral("此游戏不支持快速保存。请使用游戏内正常存档。可在“设置 -> 系统”中启用实验性模式。"),
            QStringLiteral("このゲームはクイックセーブに対応していません。ゲーム内のセーブ機能をご利用ください。「設定 -> システム」で実験的モードを有効化できます。"),
            QStringLiteral("이 게임은 빠른 저장을 지원하지 않습니다. 게임 내 저장을 사용하세요. 설정 -> 시스템에서 실험적 모드를 켤 수 있습니다."),
            QStringLiteral("الحفظ السريع غير مدعوم لهذه اللعبة. استخدم الحفظ داخل اللعبة. يمكن تفعيل الوضع التجريبي من الإعدادات -> النظام."));
        status_bar->showMessage(unsupp_msg, 5000);
        if (notification) {
            notification->ShowNotification(QStringLiteral("STORM SWITCH"), unsupp_msg,
                                           QColor(245, 158, 11), QString{}, 4000);
        }
        return false;
    }

    return true;
}

void WarnExperimentalLoadOnce(QStatusBar* status_bar, InGameNotificationOverlay* notification) {
    static bool s_warned_experimental_load = false;
    if (Settings::values.save_states_mode.GetValue() != Settings::SaveStatesMode::AllGames ||
        s_warned_experimental_load) {
        return;
    }
    s_warned_experimental_load = true;
    const QString warn_msg = StormLang11(
        QStringLiteral("Внимание: быстрые сохранения экспериментальны! Загрузка может вызвать зависание игры. Сохраняйтесь внутри игры."),
        QStringLiteral("Warning: Save states are experimental! Loading may freeze or crash the game. Keep regular in-game saves."),
        QStringLiteral("Warnung: Schnellspeichern ist experimentell! Das Laden kann zum Einfrieren führen. Bitte regulär im Spiel speichern."),
        QStringLiteral("Attention : les sauvegardes rapides sont expérimentales ! Le chargement peut figer le jeu. Sauvegardez dans le jeu."),
        QStringLiteral("Advertencia: ¡El guardado rápido es experimental! La carga puede congelar el juego. Guarda dentro del juego."),
        QStringLiteral("Attenzione: i salvataggi rapidi sono sperimentali! Il caricamento può bloccare il gioco. Salva normalmente nel gioco."),
        QStringLiteral("Aviso: os salvamentos rápidos são experimentais! O carregamento pode travar o jogo. Salve dentro do jogo."),
        QStringLiteral("警告：快速保存为实验性功能！读取存档可能导致游戏卡死。请务必使用游戏内存档。"),
        QStringLiteral("警告: クイックセーブは実験的機能です。ロード時にフリーズする可能性があります。ゲーム内セーブを併用してください。"),
        QStringLiteral("경고: 빠른 저장은 실험적 기능입니다! 불러오기 시 게임이 멈출 수 있습니다. 게임 내 저장을 권장합니다."),
        QStringLiteral("تحذير: الحفظ السريع ميزة تجريبية! قد يؤدي التحميل إلى تجميد اللعبة. احفظ دائماً داخل اللعبة."));
    status_bar->showMessage(warn_msg, 5000);
    if (notification) {
        notification->ShowNotification(QStringLiteral("STORM SWITCH"), warn_msg,
                                       QColor(239, 68, 68), QString{}, 4000);
    }
}

void ShowStatusAndInGameNotification(QStatusBar* status_bar,
                                     InGameNotificationOverlay* notification, const QString& title,
                                     const QString& message, const QColor& color, int status_ms,
                                     int notif_ms, bool combined_status = true) {
    status_bar->showMessage(combined_status ? (title + QStringLiteral(" - ") + message) : message,
                            status_ms);
    if (notification) {
        notification->ShowNotification(title, message, color, QString{}, notif_ms);
    }
}

bool IsBlankOrSolidPreview(const QPixmap& px) {
    if (px.isNull() || px.width() < 16 || px.height() < 16) {
        return true;
    }
    const QImage img = px.scaled(64, 36, Qt::IgnoreAspectRatio, Qt::FastTransformation)
                           .toImage()
                           .convertToFormat(QImage::Format_RGB32);
    if (img.isNull()) {
        return true;
    }
    const QRgb first = img.pixel(4, 4);
    const int r0 = qRed(first), g0 = qGreen(first), b0 = qBlue(first);
    int max_diff = 0;
    int bright_pixels = 0;
    for (int y = 2; y < img.height() - 2; y += 3) {
        for (int x = 2; x < img.width() - 2; x += 4) {
            const QRgb c = img.pixel(x, y);
            const int r = qRed(c), g = qGreen(c), b = qBlue(c);
            max_diff = std::max({max_diff, std::abs(r - r0), std::abs(g - g0), std::abs(b - b0)});
            if (r > 18 || g > 18 || b > 22) {
                ++bright_pixels;
            }
        }
    }
    return (max_diff < 8) || (bright_pixels == 0);
}

QPixmap ResolveSaveStateGameIcon(u64 tid) {
    if (tid == 0 || !QtCommon::system) {
        return {};
    }
    const FileSys::PatchManager pm(tid, QtCommon::system->GetFileSystemController(),
                                   QtCommon::system->GetContentProvider());
    const auto control = pm.GetControlMetadata();
    if (control.second != nullptr) {
        const auto bytes = control.second->ReadAllBytes();
        if (!bytes.empty()) {
            QPixmap icon_px;
            if (icon_px.loadFromData(bytes.data(), static_cast<uint>(bytes.size()))) {
                return icon_px;
            }
        }
    }
    return {};
}

QPixmap MakePlaceholderPreview(u64 tid, int slot_num, bool exists,
                               const QString& resolved_game_title,
                               const Core::SaveStateHeader& hdr, double size_mb,
                               const QString& dt_str, const QString& note_str) {
    QPixmap px(640, 360);
    px.fill(Qt::transparent);
    QPainter p(&px);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing |
                     QPainter::SmoothPixmapTransform);

    QLinearGradient bg(0, 0, 640, 360);
    if (exists) {
        bg.setColorAt(0.0, QColor(14, 27, 46));
        bg.setColorAt(0.5, QColor(18, 38, 64));
        bg.setColorAt(1.0, QColor(10, 18, 32));
    } else {
        bg.setColorAt(0.0, QColor(15, 19, 28));
        bg.setColorAt(1.0, QColor(10, 13, 20));
    }
    p.setBrush(bg);
    p.setPen(Qt::NoPen);
    p.drawRoundedRect(0, 0, 640, 360, 14, 14);

    p.setPen(QPen(exists ? QColor(0, 229, 255, 18) : QColor(148, 163, 184, 10), 1));
    for (int x = 32; x < 640; x += 32) {
        p.drawLine(x, 0, x, 360);
    }
    for (int y = 32; y < 360; y += 32) {
        p.drawLine(0, y, 640, y);
    }

    if (exists) {
        QRadialGradient glow(320, 165, 180);
        glow.setColorAt(0.0, QColor(0, 229, 255, 55));
        glow.setColorAt(0.6, QColor(56, 189, 248, 18));
        glow.setColorAt(1.0, Qt::transparent);
        p.setBrush(glow);
        p.drawEllipse(140, 10, 360, 310);
    }

    p.setBrush(exists ? QColor(0, 229, 255, 35) : QColor(51, 65, 85, 80));
    p.setPen(QPen(exists ? QColor(0, 229, 255, 140) : QColor(100, 116, 139, 100), 1.5));
    p.drawRoundedRect(24, 22, 168, 34, 8, 8);

    p.setFont(QFont(QStringLiteral("Segoe UI"), 10, QFont::Bold));
    p.setPen(exists ? QColor(0, 229, 255) : QColor(148, 163, 184));
    p.drawText(QRect(24, 22, 168, 34), Qt::AlignCenter,
               QStringLiteral("SLOT #%1 - SESS 2").arg(slot_num));

    const QPixmap game_icon = exists ? ResolveSaveStateGameIcon(tid) : QPixmap{};
    if (!game_icon.isNull()) {
        const QPixmap scaled_icon =
            game_icon.scaled(84, 84, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        p.drawPixmap((640 - scaled_icon.width()) / 2, 54, scaled_icon);
    } else {
        p.setFont(QFont(QStringLiteral("Segoe UI Emoji"), 36, QFont::Bold));
        p.setPen(exists ? QColor(56, 189, 248) : QColor(71, 85, 105));
        p.drawText(QRect(0, 78, 640, 60), Qt::AlignCenter, QString{});
    }

    p.setFont(QFont(QStringLiteral("Segoe UI"), 14, QFont::Bold));
    p.setPen(exists ? QColor(241, 245, 249) : QColor(100, 116, 139));
    p.drawText(QRect(24, 146, 592, 32), Qt::AlignCenter,
               exists ? resolved_game_title
                      : StormLang(QStringLiteral("Слот %1 пуст").arg(slot_num),
                                  QStringLiteral("Slot %1 is Empty").arg(slot_num),
                                  QStringLiteral("Slot %1 ist leer").arg(slot_num),
                                  QStringLiteral("Emplacement %1 vide").arg(slot_num),
                                  QStringLiteral("槽位 %1 为空").arg(slot_num),
                                  QStringLiteral("スロット %1 は空です").arg(slot_num)));

    p.setFont(QFont(QStringLiteral("Segoe UI"), 10, QFont::DemiBold));
    p.setPen(exists ? QColor(52, 211, 153) : QColor(100, 116, 139));
    if (exists) {
        p.drawText(QRect(30, 184, 580, 26), Qt::AlignCenter,
                   QStringLiteral("%1 MB  -  %2 4KB Pages  -  %3 Threads")
                       .arg(QString::number(size_mb, 'f', 2))
                       .arg(hdr.num_stored_pages)
                       .arg(hdr.num_threads));
        p.setPen(QColor(148, 163, 184));
        p.drawText(QRect(30, 214, 580, 24), Qt::AlignCenter, dt_str);
        if (!note_str.isEmpty()) {
            p.setPen(QColor(251, 191, 36));
            p.drawText(QRect(40, 244, 560, 44), Qt::AlignCenter | Qt::TextWordWrap,
                       QStringLiteral("📝 %1").arg(note_str));
        }
        p.setPen(QColor(125, 211, 252, 190));
        p.setFont(QFont(QStringLiteral("Segoe UI"), 9));
        p.drawText(
            QRect(30, 316, 580, 24), Qt::AlignCenter,
            StormLang(
                QStringLiteral("Скриншот-превью создаётся автоматически при сохранении или загрузке слота в игре"),
                QStringLiteral("Live gameplay preview is captured automatically on save/load"),
                QStringLiteral("Live-Vorschau wird beim Speichern/Laden automatisch aufgenommen"),
                QStringLiteral("L'aperçu en direct est capturé automatiquement lors de la sauvegarde/du chargement"),
                QStringLiteral("保存或加载时自动捕获实时游戏预览图"),
                QStringLiteral("セーブ・ロード時にゲーム画面のプレビューが自動保存されます")));
    } else {
        p.drawText(
            QRect(40, 196, 560, 28), Qt::AlignCenter,
            StormLang(
                QStringLiteral("Нажмите «Сохранить в слот» во время игры или скопируйте сюда другое сохранение"),
                QStringLiteral("Click 'Save to Slot' during gameplay or copy another slot here"),
                QStringLiteral("Klicken Sie im Spiel auf 'In Slot speichern' oder kopieren Sie einen Slot hierher"),
                QStringLiteral("Cliquez sur « Sauvegarder » en jeu ou copiez un autre emplacement ici"),
                QStringLiteral("在游戏过程中点击“保存到槽位”或将其他槽位复制到此处"),
                QStringLiteral("ゲーム中に「スロットに保存」を押すか、他のスロットからコピーしてください")));
    }
    p.end();
    return px;
}

int AskTargetSlot(QWidget* parent, u64 tid, int src_slot, const QString& title_text) {
    QStringList items;
    for (int i = 1; i <= kMaxSaveStateSlots; ++i) {
        if (i == src_slot) {
            continue;
        }
        const auto p = Core::GetSaveStatePath(tid, static_cast<u32>(i));
        std::error_code ec;
        const bool occ = std::filesystem::exists(p, ec);
        items << (occ ? StormLang(QStringLiteral("Слот %1 (Занят - перезаписать/обменять)").arg(i),
                                  QStringLiteral("Slot %1 (Occupied)").arg(i),
                                  QStringLiteral("Slot %1 (Belegt)").arg(i),
                                  QStringLiteral("Emplacement %1 (Occupé)").arg(i),
                                  QStringLiteral("槽位 %1（已占用）").arg(i),
                                  QStringLiteral("スロット %1（使用中）").arg(i))
                      : StormLang(QStringLiteral("Слот %1 (Пусто)").arg(i),
                                  QStringLiteral("Slot %1 (Empty)").arg(i),
                                  QStringLiteral("Slot %1 (Leer)").arg(i),
                                  QStringLiteral("Emplacement %1 (Vide)").arg(i),
                                  QStringLiteral("槽位 %1（空）").arg(i),
                                  QStringLiteral("スロット %1（空）").arg(i)));
    }
    bool ok = false;
    const QString chosen = QInputDialog::getItem(
        parent, title_text,
        StormLang(QStringLiteral("Выберите целевой слот (из Слота %1):").arg(src_slot),
                  QStringLiteral("Select target slot (from Slot %1):").arg(src_slot),
                  QStringLiteral("Ziel-Slot auswählen (von Slot %1):").arg(src_slot),
                  QStringLiteral("Sélectionnez l'emplacement cible (depuis %1) :").arg(src_slot),
                  QStringLiteral("选择目标槽位（来自槽位 %1）：").arg(src_slot),
                  QStringLiteral("対象スロットを選択（スロット %1 から）:").arg(src_slot)),
        items, 0, false, &ok);
    if (!ok || chosen.isEmpty()) {
        return 0;
    }
    static const QRegularExpression num_re(QStringLiteral(R"((\d+))"));
    const auto m = num_re.match(chosen);
    return m.hasMatch() ? m.captured(1).toInt() : 0;
}

void RemoveSlotFileSet(u64 tid, int slot) {
    const auto ses_path = Core::GetSaveStatePath(tid, static_cast<u32>(slot));
    std::error_code ec;
    for (const char* ext : {".ses", ".png", ".txt"}) {
        auto p = ses_path;
        p.replace_extension(ext);
        std::filesystem::remove(p, ec);
    }
}

} // namespace

QString MainWindow::ResolveSaveStateGameTitle(u64 tid) {
    if (tid == 0) {
        return StormLang(QStringLiteral("Игра не выбрана"), QStringLiteral("No Game Selected"),
                         QStringLiteral("Kein Spiel ausgewählt"),
                         QStringLiteral("Aucun jeu sélectionné"), QStringLiteral("未选择游戏"),
                         QStringLiteral("ゲーム未選択"));
    }
    const QString hex_id = QStringLiteral("%1").arg(tid, 16, 16, QLatin1Char('0')).toUpper();
    if (QtCommon::system) {
        const FileSys::PatchManager pm(tid, QtCommon::system->GetFileSystemController(),
                                       QtCommon::system->GetContentProvider());
        const auto control = pm.GetControlMetadata();
        if (control.first != nullptr) {
            const std::string name = control.first->GetApplicationName();
            if (!name.empty()) {
                return QStringLiteral("%1 [%2]").arg(QString::fromStdString(name), hex_id);
            }
        }
    }
    if (const auto* prof = Core::GameFixDatabase::GetProfile(tid)) {
        if (!prof->game_name.empty()) {
            return QStringLiteral("%1 [%2]").arg(QString::fromStdString(prof->game_name), hex_id);
        }
    }
    if (tid == 0x010020D01AD24000ULL) {
        return QStringLiteral("ANIMAL WELL [010020D01AD24000]");
    }
    return QStringLiteral("Title ID: %1 [%1]").arg(hex_id);
}

void MainWindow::CaptureMissingSaveStatePreviews(u64 active_tid, GRenderWindow* render_window) {
    if (active_tid == 0 || !render_window) {
        return;
    }
    for (int s = 1; s <= kMaxSaveStateSlots; ++s) {
        const auto ses_p = Core::GetSaveStatePath(active_tid, static_cast<u32>(s));
        auto png_p = ses_p;
        png_p.replace_extension(".png");
        std::error_code ec;
        if (!std::filesystem::exists(ses_p, ec)) {
            continue;
        }
        const QString qpreview = QString::fromStdString(Common::FS::PathToUTF8String(png_p));
        bool need_capture = !std::filesystem::exists(png_p, ec);
        if (!need_capture) {
            QPixmap test_px;
            if (!test_px.load(qpreview) || IsBlankOrSolidPreview(test_px)) {
                QFile::remove(qpreview);
                need_capture = true;
            }
        }
        if (need_capture) {
            render_window->CaptureScreenshot(qpreview);
        }
    }
}

QString MainWindow::ReadSaveStateSlotNote(u64 tid, int slot) {
    if (tid == 0) {
        return {};
    }
    auto note_path = Core::GetSaveStatePath(tid, static_cast<u32>(slot));
    note_path.replace_extension(".txt");
    QFile f(QString::fromStdString(Common::FS::PathToUTF8String(note_path)));
    if (f.exists() && f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return QString::fromUtf8(f.readAll()).trimmed();
    }
    return {};
}

void MainWindow::WriteSaveStateSlotNote(u64 tid, int slot, const QString& text) {
    if (tid == 0) {
        return;
    }
    auto note_path = Core::GetSaveStatePath(tid, static_cast<u32>(slot));
    note_path.replace_extension(".txt");
    QFile f(QString::fromStdString(Common::FS::PathToUTF8String(note_path)));
    if (text.trimmed().isEmpty()) {
        if (f.exists()) {
            f.remove();
        }
        return;
    }
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        f.write(text.trimmed().toUtf8());
    }
}

MainWindow::SaveStateSlotViewInfo MainWindow::LoadSaveStateSlotViewInfo(u64 tid, int slot) {
    SaveStateSlotViewInfo info;
    const auto ses_path = (tid != 0) ? Core::GetSaveStatePath(tid, static_cast<u32>(slot))
                                     : std::filesystem::path{};
    Core::SaveStateHeader hdr{};
    std::error_code ec;
    info.exists = (tid != 0) && std::filesystem::exists(ses_path, ec) &&
                  Core::GetSaveStateInfo(ses_path, hdr);
    info.dt_str = QStringLiteral("-");

    if (info.exists) {
        info.version = hdr.version;
        info.num_stored_pages = hdr.num_stored_pages;
        info.num_threads = hdr.num_threads;
        const auto fsize = std::filesystem::file_size(ses_path, ec);
        info.mb = static_cast<double>(fsize) / (1024.0 * 1024.0);
        const QFileInfo fi(QString::fromStdString(Common::FS::PathToUTF8String(ses_path)));
        info.dt_str = (hdr.timestamp > 0)
                          ? QDateTime::fromSecsSinceEpoch(static_cast<qint64>(hdr.timestamp))
                                .toString(QStringLiteral("dd.MM.yyyy HH:mm:ss"))
                          : fi.lastModified().toString(QStringLiteral("dd.MM.yyyy HH:mm:ss"));
        info.note_str = ReadSaveStateSlotNote(tid, slot);

        auto png_path = ses_path;
        png_path.replace_extension(".png");
        if (std::filesystem::exists(png_path, ec)) {
            const QString qpng = QString::fromStdString(Common::FS::PathToUTF8String(png_path));
            info.preview.load(qpng);
            if (IsBlankOrSolidPreview(info.preview)) {
                QFile::remove(qpng);
                info.preview = QPixmap{};
            }
        }
    }

    if (info.preview.isNull()) {
        const QString title_str = info.exists ? ResolveSaveStateGameTitle(tid) : QString{};
        info.preview = MakePlaceholderPreview(tid, slot, info.exists, title_str, hdr, info.mb,
                                              info.dt_str, info.note_str);
    }
    return info;
}

bool MainWindow::CopyOrSwapSaveStateSlot(QWidget* parent, u64 tid, int src_slot, bool is_swap,
                                         int* out_dst_slot) {
    if (tid == 0) {
        return false;
    }
    const QString title =
        is_swap ? StormLang(QStringLiteral("Обмен / Перемещение слота"),
                            QStringLiteral("Swap / Move Slot"),
                            QStringLiteral("Slot tauschen / verschieben"),
                            QStringLiteral("Échanger / Déplacer"), QStringLiteral("交换 / 移动槽位"),
                            QStringLiteral("スロットの入れ替え・移動"))
                : StormLang(QStringLiteral("Копирование слота"), QStringLiteral("Copy Slot"),
                            QStringLiteral("Slot kopieren"),
                            QStringLiteral("Copier l'emplacement"), QStringLiteral("复制槽位"),
                            QStringLiteral("スロットのコピー"));
    const int dst = AskTargetSlot(parent, tid, src_slot, title);
    if (dst <= 0 || dst == src_slot) {
        return false;
    }

    Core::FlushPendingSaveStates();
    const auto src_ses = Core::GetSaveStatePath(tid, static_cast<u32>(src_slot));
    const auto dst_ses = Core::GetSaveStatePath(tid, static_cast<u32>(dst));
    std::error_code ec;

    if (!is_swap) {
        std::filesystem::copy_file(src_ses, dst_ses,
                                   std::filesystem::copy_options::overwrite_existing, ec);
        for (const char* ext : {".png", ".txt"}) {
            auto sp = src_ses;
            sp.replace_extension(ext);
            auto dp = dst_ses;
            dp.replace_extension(ext);
            if (std::filesystem::exists(sp, ec)) {
                std::filesystem::copy_file(sp, dp,
                                           std::filesystem::copy_options::overwrite_existing, ec);
            } else if (std::filesystem::exists(dp, ec)) {
                std::filesystem::remove(dp, ec);
            }
        }
    } else {
        for (const char* ext : {".ses", ".png", ".txt"}) {
            auto sp = src_ses;
            sp.replace_extension(ext);
            auto dp = dst_ses;
            dp.replace_extension(ext);
            auto tp = src_ses;
            tp.replace_extension(std::string(ext) + ".tmp_swap");
            std::filesystem::remove(tp, ec);
            const bool has_s = std::filesystem::exists(sp, ec);
            const bool has_d = std::filesystem::exists(dp, ec);
            if (has_s && has_d) {
                std::filesystem::rename(sp, tp, ec);
                std::filesystem::rename(dp, sp, ec);
                std::filesystem::rename(tp, dp, ec);
            } else if (has_s) {
                std::filesystem::rename(sp, dp, ec);
            } else if (has_d) {
                std::filesystem::rename(dp, sp, ec);
            }
        }
    }

    if (out_dst_slot) {
        *out_dst_slot = dst;
    }
    return true;
}

bool MainWindow::ExportSaveStateSlot(QWidget* parent, u64 tid, int slot) {
    if (tid == 0) {
        return false;
    }
    const auto src_ses = Core::GetSaveStatePath(tid, static_cast<u32>(slot));
    const QString default_name =
        QStringLiteral("%1_slot%2.ses").arg(tid, 16, 16, QLatin1Char('0')).toUpper().arg(slot);
    const QString target = QFileDialog::getSaveFileName(
        parent,
        StormLang(QStringLiteral("Экспорт быстрого сохранения SESS 2"),
                  QStringLiteral("Export SESS 2 Save State"),
                  QStringLiteral("SESS 2 Speicherstand exportieren"),
                  QStringLiteral("Exporter la sauvegarde SESS 2"),
                  QStringLiteral("导出 SESS 2 快速保存"),
                  QStringLiteral("SESS 2 クイックセーブをエクスポート")),
        default_name, QStringLiteral("STORM Save State (*.ses)"));
    if (target.isEmpty()) {
        return false;
    }
    Core::FlushPendingSaveStates();
    std::error_code ec;
    std::filesystem::copy_file(src_ses, Common::FS::ToU8String(target.toStdString()),
                               std::filesystem::copy_options::overwrite_existing, ec);
    return !ec;
}

bool MainWindow::ImportSaveStateSlot(QWidget* parent, u64 tid, int slot) {
    if (tid == 0) {
        return false;
    }
    const QString source = QFileDialog::getOpenFileName(
        parent,
        StormLang(QStringLiteral("Импорт быстрого сохранения SESS 2 в Слот %1").arg(slot),
                  QStringLiteral("Import SESS 2 Save State into Slot %1").arg(slot),
                  QStringLiteral("SESS 2 in Slot %1 importieren").arg(slot),
                  QStringLiteral("Importer une sauvegarde SESS 2 dans l'emplacement %1").arg(slot),
                  QStringLiteral("将 SESS 2 导入到槽位 %1").arg(slot),
                  QStringLiteral("スロット %1 に SESS 2 をインポート").arg(slot)),
        QString(), QStringLiteral("STORM Save State (*.ses)"));
    if (source.isEmpty()) {
        return false;
    }
    const std::filesystem::path src_p(Common::FS::ToU8String(source.toStdString()));
    Core::SaveStateHeader hdr{};
    if (!Core::GetSaveStateInfo(src_p, hdr)) {
        QMessageBox::warning(
            parent, QStringLiteral("SESS 2"),
            StormLang(
                QStringLiteral("Выбранный файл не является корректным сохранением SESS 2."),
                QStringLiteral("The selected file is not a valid SESS 2 save state."),
                QStringLiteral("Die ausgewählte Datei ist kein gültiger SESS 2-Speicherstand."),
                QStringLiteral("Le fichier sélectionné n'est pas une sauvegarde SESS 2 valide."),
                QStringLiteral("所选文件不是有效的 SESS 2 快速保存文件。"),
                QStringLiteral("選択されたファイルは有効な SESS 2 セーブデータではありません。")));
        return false;
    }
    const auto dst_ses = Core::GetSaveStatePath(tid, static_cast<u32>(slot));
    std::error_code ec;
    std::filesystem::copy_file(src_p, dst_ses, std::filesystem::copy_options::overwrite_existing,
                               ec);
    return true;
}

bool MainWindow::DeleteSaveStateSlot(QWidget* parent, u64 tid, int slot, bool clear_all) {
    if (tid == 0) {
        return false;
    }
    if (!clear_all) {
        const auto ans = QMessageBox::question(
            parent,
            StormLang(QStringLiteral("Удаление сохранения"), QStringLiteral("Delete Save State"),
                      QStringLiteral("Speicherstand löschen"),
                      QStringLiteral("Supprimer la sauvegarde"), QStringLiteral("删除快速保存"),
                      QStringLiteral("セーブステートの削除")),
            StormLang(
                QStringLiteral("Вы действительно хотите удалить быстрое сохранение из Слота %1?")
                    .arg(slot),
                QStringLiteral("Are you sure you want to delete the save state in Slot %1?")
                    .arg(slot),
                QStringLiteral("Möchten Sie den Speicherstand in Slot %1 wirklich löschen?")
                    .arg(slot),
                QStringLiteral("Voulez-vous vraiment supprimer la sauvegarde de l'emplacement %1 ?")
                    .arg(slot),
                QStringLiteral("确定要删除槽位 %1 中的快速保存吗？").arg(slot),
                QStringLiteral("スロット %1 のクイックセーブを削除してもよろしいですか？")
                    .arg(slot)));
        if (ans != QMessageBox::Yes) {
            return false;
        }
        Core::FlushPendingSaveStates();
        RemoveSlotFileSet(tid, slot);
        return true;
    }

    const QString title = ResolveSaveStateGameTitle(tid);
    const auto ans = QMessageBox::warning(
        parent,
        StormLang(QStringLiteral("Очистка всех слотов игры"),
                  QStringLiteral("Clear All Game Slots"), QStringLiteral("Alle Slots leeren"),
                  QStringLiteral("Vider tous les emplacements"), QStringLiteral("清空所有槽位"),
                  QStringLiteral("全スロットの消去")),
        StormLang(
            QStringLiteral("Удалить ВСЕ быстрые сохранения (слоты 1-10) для игры «%1»?").arg(title),
            QStringLiteral("Delete ALL save state slots (1-10) for '%1'?").arg(title),
            QStringLiteral("ALLE Speicher-Slots (1-10) für '%1' löschen?").arg(title),
            QStringLiteral("Supprimer TOUS les emplacements (1-10) pour « %1 » ?").arg(title),
            QStringLiteral("确定要删除“%1”的所有快速保存槽位 (1-10) 吗？").arg(title),
            QStringLiteral("「%1」の全セーブスロット (1-10) を削除しますか？").arg(title)),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (ans != QMessageBox::Yes) {
        return false;
    }
    Core::FlushPendingSaveStates();
    for (int s = 1; s <= kMaxSaveStateSlots; ++s) {
        RemoveSlotFileSet(tid, s);
    }
    return true;
}

void MainWindow::OnSaveStateSlot(int slot) {
    if (!emulation_running || !QtCommon::system || !QtCommon::system->IsPoweredOn()) {
        QMessageBox::information(
            this,
            StormLang(QStringLiteral("Быстрое сохранение SESS 2"),
                      QStringLiteral("Quick Save SESS 2"),
                      QStringLiteral("Schnellspeichern SESS 2"),
                      QStringLiteral("Sauvegarde rapide SESS 2"),
                      QStringLiteral("快速保存 SESS 2"),
                      QStringLiteral("クイックセーブ SESS 2")),
            StormLang(
                QStringLiteral("Запустите игру, чтобы создать мгновенное быстрое сохранение (Слот %1).\nВо время игры вы также можете нажать клавишу F5 (или настроить удобную клавишу/кнопку геймпада в меню «Эмуляция -> Параметры -> Управление -> Горячие клавиши»).").arg(slot),
                QStringLiteral("Launch a game first to create an instant Quick Save (Slot %1).\nDuring gameplay you can also press F5 (or customize the hotkey in Emulation -> Configure -> Controls -> Hotkeys).").arg(slot),
                QStringLiteral("Starten Sie zuerst ein Spiel, um eine Schnell-Speicherung (Slot %1) zu erstellen.").arg(slot),
                QStringLiteral("Lancez d'abord un jeu pour créer une sauvegarde rapide (Emplacement %1).").arg(slot),
                QStringLiteral("请先启动游戏以创建快速保存 (槽位 %1)。").arg(slot),
                QStringLiteral("クイックセーブ (スロット %1) を作成するには、まずゲームを起動してください。").arg(slot)));
        return;
    }
    const u64 title_id = QtCommon::system->GetApplicationProcessProgramID();
    if (title_id == 0 ||
        !ValidateSaveStateModeAllowed(title_id, statusBar(), in_game_notification)) {
        return;
    }

    const auto path = Core::GetSaveStatePath(title_id, static_cast<u32>(slot));
    const auto res = Core::CreateSaveState(*QtCommon::system, path);
    if (res != Core::SaveStateResult::Success) {
        const QString err_title = StormLang11(
            QStringLiteral("ОШИБКА БЫСТРОГО СОХРАНЕНИЯ"), QStringLiteral("QUICK SAVE FAILED"),
            QStringLiteral("FEHLER BEIM SCHNELLSPEICHERN"),
            QStringLiteral("ÉCHEC DE LA SAUVEGARDE RAPIDE"),
            QStringLiteral("ERROR DE GUARDADO RÁPIDO"),
            QStringLiteral("ERRORE SALVATAGGIO RAPIDO"),
            QStringLiteral("FALHA AO GUARDAR RAPIDAMENTE"), QStringLiteral("快速保存失败"),
            QStringLiteral("クイックセーブ失敗"), QStringLiteral("빠른 저장 실패"),
            QStringLiteral("فشل الحفظ السريع"));
        const QString err_msg = StormLang11(
            QStringLiteral("Не удалось сохранить состояние в Слот %1"),
            QStringLiteral("Failed to save game state to Slot %1"),
            QStringLiteral("Fehler beim Speichern in Slot %1"),
            QStringLiteral("Échec de la sauvegarde dans l'emplacement %1"),
            QStringLiteral("Error al guardar el estado en la ranura %1"),
            QStringLiteral("Impossibile salvare lo stato nello Slot %1"),
            QStringLiteral("Falha ao guardar o estado no Espaço %1"),
            QStringLiteral("保存到槽位 %1 失败"),
            QStringLiteral("スロット %1 へのセーブに失敗しました"),
            QStringLiteral("슬롯 %1에 상태를 저장하지 못했습니다"),
            QStringLiteral("فشل حفظ الحالة في الفتحة %1")).arg(slot);
        ShowStatusAndInGameNotification(statusBar(), in_game_notification, err_title, err_msg,
                                        QColor(239, 68, 68), 4000, 3000, false);
        return;
    }
    if (perf_overlay) {
        perf_overlay->RefreshSaveSlots();
    }

    const QString notif_title = StormLang11(
        QStringLiteral("БЫСТРОЕ СОХРАНЕНИЕ - СЛОТ %1"),
        QStringLiteral("QUICK SAVE COMPLETE - SLOT %1"),
        QStringLiteral("SCHNELLSPEICHERN - SLOT %1"),
        QStringLiteral("SAUVEGARDE RAPIDE - EMPLACEMENT %1"),
        QStringLiteral("GUARDADO RÁPIDO - RANURA %1"),
        QStringLiteral("SALVATAGGIO RAPIDO - SLOT %1"),
        QStringLiteral("GRAVAÇÃO RÁPIDA - ESPAÇO %1"),
        QStringLiteral("快速保存成功 - 槽位 %1"),
        QStringLiteral("クイックセーブ完了 - スロット %1"),
        QStringLiteral("빠른 저장 완료 - 슬롯 %1"),
        QStringLiteral("اكتمل الحفظ السريع - الفتحة %1")).arg(slot);
    const QString notif_sub = StormLang11(
        QStringLiteral("Мгновенный снимок памяти SESS 2 успешно сохранён"),
        QStringLiteral("Instant memory snapshot SESS 2 saved successfully"),
        QStringLiteral("Sofortiger Speicher-Snapshot SESS 2 erfolgreich gespeichert"),
        QStringLiteral("Instantané mémoire SESS 2 enregistré avec succès"),
        QStringLiteral("Instantánea de memoria SESS 2 guardada con éxito"),
        QStringLiteral("Istantanea di memoria SESS 2 salvata con successo"),
        QStringLiteral("Instantâneo de memória SESS 2 guardado com sucesso"),
        QStringLiteral("SESS 2 内存快照已成功保存"),
        QStringLiteral("SESS 2 メモリスナップショットを保存しました"),
        QStringLiteral("SESS 2 메모리 스냅샷이 성공적으로 저장되었습니다"),
        QStringLiteral("تم حفظ لقطة الذاكرة الفورية SESS 2 بنجاح"));
    ShowStatusAndInGameNotification(statusBar(), in_game_notification, notif_title, notif_sub,
                                    QColor(0, 229, 255), 4000, 3000);

    if (render_window) {
        auto preview_path = Core::GetSaveStatePath(title_id, static_cast<u32>(slot));
        preview_path.replace_extension(".png");
        const QString qpreview = QString::fromStdString(Common::FS::PathToUTF8String(preview_path));
        render_window->CaptureScreenshot(qpreview);
    }

    auto* flush_watcher = new QFutureWatcher<void>(this);
    connect(flush_watcher, &QFutureWatcher<void>::finished, this, [this, flush_watcher]() {
        flush_watcher->deleteLater();
        if (perf_overlay) {
            perf_overlay->RefreshSaveSlots();
        }
        RefreshSaveStateMenus();
    });
    flush_watcher->setFuture(QtConcurrent::run([]() { Core::WaitForPendingSaveStateFlush(); }));

    QSettings settings;
    const QString slot_key =
        QStringLiteral("last_save_slot_%1").arg(title_id, 16, 16, QLatin1Char('0')).toUpper();
    settings.setValue(slot_key, slot);
    RefreshSaveStateMenus();
}

void MainWindow::OnLoadStateSlot(int slot) {
    if (!emulation_running || !QtCommon::system || !QtCommon::system->IsPoweredOn()) {
        QMessageBox::information(
            this,
            StormLang(QStringLiteral("Быстрая загрузка SESS 2"),
                      QStringLiteral("Quick Load SESS 2"),
                      QStringLiteral("Schnellladen SESS 2"),
                      QStringLiteral("Chargement rapide SESS 2"),
                      QStringLiteral("快速读取 SESS 2"),
                      QStringLiteral("クイックロード SESS 2")),
            StormLang(
                QStringLiteral("Запустите игру, чтобы загрузить быстрое сохранение из Слота %1.\nВо время игры вы можете нажать клавишу F7 (или настроить удобную клавишу/кнопку геймпада в меню «Эмуляция -> Параметры -> Управление -> Горячие клавиши»).").arg(slot),
                QStringLiteral("Launch a game first to load a Quick Save from Slot %1.\nDuring gameplay you can press F7 (or customize the hotkey in Emulation -> Configure -> Controls -> Hotkeys).").arg(slot),
                QStringLiteral("Starten Sie zuerst ein Spiel, um aus Slot %1 zu laden.").arg(slot),
                QStringLiteral("Lancez d'abord un jeu pour charger depuis l'emplacement %1.").arg(slot),
                QStringLiteral("请先启动游戏以从槽位 %1 读取快速保存。").arg(slot),
                QStringLiteral("スロット %1 からクイックロードするには、まずゲームを起動してください。").arg(slot)));
        return;
    }
    const u64 title_id = QtCommon::system->GetApplicationProcessProgramID();
    if (title_id == 0 ||
        !ValidateSaveStateModeAllowed(title_id, statusBar(), in_game_notification)) {
        return;
    }

    WarnExperimentalLoadOnce(statusBar(), in_game_notification);

    const auto path = Core::GetSaveStatePath(title_id, static_cast<u32>(slot));
    if (!std::filesystem::exists(path)) {
        const QString empty_title = StormLang11(
            QStringLiteral("СЛОТ %1 ПУСТ"), QStringLiteral("SLOT %1 IS EMPTY"),
            QStringLiteral("SLOT %1 IST LEER"), QStringLiteral("EMPLACEMENT %1 VIDE"),
            QStringLiteral("RANURA %1 VACÍA"), QStringLiteral("SLOT %1 VUOTO"),
            QStringLiteral("ESPAÇO %1 VAZIO"), QStringLiteral("槽位 %1 为空"),
            QStringLiteral("スロット %1 は空です"), QStringLiteral("슬롯 %1 비어 있음"),
            QStringLiteral("الفتحة %1 فارغة")).arg(slot);
        const QString empty_msg = StormLang11(
            QStringLiteral("Сначала создайте быстрое сохранение клавишей F5"),
            QStringLiteral("Create a Quick Save first by pressing F5"),
            QStringLiteral("Bitte zuerst mit F5 eine Schnell-Speicherung erstellen"),
            QStringLiteral("Créez d'abord une sauvegarde rapide avec F5"),
            QStringLiteral("Cree primero un guardado rápido pulsando F5"),
            QStringLiteral("Crea prima un salvataggio rapido premendo F5"),
            QStringLiteral("Crie primeiro uma gravação rápida premindo F5"),
            QStringLiteral("请先按 F5 创建快速保存"),
            QStringLiteral("先に F5 キーでクイックセーブを作成してください"),
            QStringLiteral("먼저 F5 키를 눌러 빠른 저장을 생성하세요"),
            QStringLiteral("يرجى إنشاء حفظ سريع أولاً بالضغط على F5"));
        ShowStatusAndInGameNotification(statusBar(), in_game_notification, empty_title, empty_msg,
                                        QColor(245, 158, 11), 4000, 3000);
        return;
    }

    const auto res = Core::LoadSaveState(*QtCommon::system, path);
    if (res != Core::SaveStateResult::Success) {
        const QString err_title = StormLang11(
            QStringLiteral("ОШИБКА БЫСТРОЙ ЗАГРУЗКИ"), QStringLiteral("QUICK LOAD FAILED"),
            QStringLiteral("FEHLER BEIM SCHNELLLADEN"),
            QStringLiteral("ÉCHEC DU CHARGEMENT RAPIDE"),
            QStringLiteral("ERROR DE CARGA RÁPIDA"),
            QStringLiteral("ERRORE CARICAMENTO RAPIDO"),
            QStringLiteral("FALHA NO CARREGAMENTO RÁPIDO"), QStringLiteral("快速读取失败"),
            QStringLiteral("クイックロード失敗"), QStringLiteral("빠른 불러오기 실패"),
            QStringLiteral("فشل التحميل السريع"));
        const QString err_msg = StormLang11(
            QStringLiteral("Не удалось загрузить состояние из Слота %1"),
            QStringLiteral("Failed to load state from Slot %1"),
            QStringLiteral("Fehler beim Laden aus Slot %1"),
            QStringLiteral("Échec du chargement depuis l'emplacement %1"),
            QStringLiteral("Error al cargar el estado desde la ranura %1"),
            QStringLiteral("Impossibile caricare lo stato dallo Slot %1"),
            QStringLiteral("Falha ao carregar o estado do Espaço %1"),
            QStringLiteral("从槽位 %1 读取失败"),
            QStringLiteral("スロット %1 からのロードに失敗しました"),
            QStringLiteral("슬롯 %1에서 상태를 불러오지 못했습니다"),
            QStringLiteral("فشل تحميل الحالة من الفتحة %1")).arg(slot);
        ShowStatusAndInGameNotification(statusBar(), in_game_notification, err_title, err_msg,
                                        QColor(239, 68, 68), 4000, 3000, false);
        return;
    }
    if (perf_overlay) {
        perf_overlay->RefreshSaveSlots();
    }

    const QString notif_title = StormLang11(
        QStringLiteral("БЫСТРАЯ ЗАГРУЗКА - СЛОТ %1"),
        QStringLiteral("QUICK LOAD COMPLETE - SLOT %1"),
        QStringLiteral("SCHNELLLADEN - SLOT %1"),
        QStringLiteral("CHARGEMENT RAPIDE - EMPLACEMENT %1"),
        QStringLiteral("CARGA RÁPIDA - RANURA %1"),
        QStringLiteral("CARICAMENTO RAPIDO - SLOT %1"),
        QStringLiteral("CARREGAMENTO RÁPIDO - ESPAÇO %1"),
        QStringLiteral("快速读取成功 - 槽位 %1"),
        QStringLiteral("クイックロード完了 - スロット %1"),
        QStringLiteral("빠른 불러오기 완료 - 슬롯 %1"),
        QStringLiteral("اكتمل التحميل السريع - الفتحة %1")).arg(slot);
    const QString notif_sub = StormLang11(
        QStringLiteral("Состояние игры SESS 2 мгновенно восстановлено"),
        QStringLiteral("Game state SESS 2 restored instantaneously"),
        QStringLiteral("Spielstatus SESS 2 sofort wiederhergestellt"),
        QStringLiteral("État du jeu SESS 2 restauré instantanément"),
        QStringLiteral("Estado del juego SESS 2 restaurado al instante"),
        QStringLiteral("Stato del gioco SESS 2 ripristinato istantaneamente"),
        QStringLiteral("Estado do jogo SESS 2 restaurado instantaneamente"),
        QStringLiteral("SESS 2 游戏状态已瞬间恢复"),
        QStringLiteral("SESS 2 ゲーム状態を瞬時に復元しました"),
        QStringLiteral("SESS 2 게임 상태가 즉시 복원되었습니다"),
        QStringLiteral("تمت استعادة حالة اللعبة SESS 2 فوراً"));
    ShowStatusAndInGameNotification(statusBar(), in_game_notification, notif_title, notif_sub,
                                    QColor(52, 211, 153), 4000, 2800);

    if (render_window) {
        auto preview_path = Core::GetSaveStatePath(title_id, static_cast<u32>(slot));
        preview_path.replace_extension(".png");
        const QString qpreview = QString::fromStdString(Common::FS::PathToUTF8String(preview_path));
        QPixmap test_px;
        const bool missing_or_tiny = !QFile::exists(qpreview) ||
                                     QFileInfo(qpreview).size() < 2000 || !test_px.load(qpreview);
        if (missing_or_tiny) {
            QTimer::singleShot(350, this, [this, qpreview]() {
                if (emulation_running && render_window && QtCommon::system &&
                    QtCommon::system->IsPoweredOn()) {
                    render_window->CaptureScreenshot(qpreview);
                }
            });
        }
    }
}

void MainWindow::RefreshSaveStateMenus() {
    u64 title_id = 0;
    if (emulation_running && QtCommon::system && QtCommon::system->IsPoweredOn()) {
        title_id = QtCommon::system->GetApplicationProcessProgramID();
    }
    if (title_id == 0) {
        title_id = m_current_addons_title_id;
    }
    for (int i = 0; i < kMaxSaveStateSlots; ++i) {
        const int slot_num = i + 1;
        QString suffix = StormLang(QStringLiteral(" (Пусто)"), QStringLiteral(" (Empty)"),
                                   QStringLiteral(" (Leer)"), QStringLiteral(" (Vide)"),
                                   QStringLiteral(" (空)"), QStringLiteral(" (空)"));
        bool has_file = false;
        if (title_id != 0) {
            const auto path = Core::GetSaveStatePath(title_id, static_cast<u32>(slot_num));
            std::error_code ec;
            if (std::filesystem::exists(path, ec)) {
                has_file = true;
                const auto fsize = std::filesystem::file_size(path, ec);
                const double mb = static_cast<double>(fsize) / (1024.0 * 1024.0);
                QFileInfo fi(QString::fromStdString(Common::FS::PathToUTF8String(path)));
                const QString dt =
                    fi.lastModified().toString(QStringLiteral("dd.MM.yyyy HH:mm:ss"));
                suffix = QStringLiteral("  [%1 MB - %2]").arg(QString::number(mb, 'f', 2), dt);
            }
        }
        const QString slot_prefix = StormLang(
            QStringLiteral("Слот %1").arg(slot_num), QStringLiteral("Slot %1").arg(slot_num),
            QStringLiteral("Slot %1").arg(slot_num), QStringLiteral("Emplacement %1").arg(slot_num),
            QStringLiteral("槽位 %1").arg(slot_num), QStringLiteral("スロット %1").arg(slot_num));
        if (save_slot_actions[i]) {
            save_slot_actions[i]->setText(slot_prefix + suffix);
        }
        if (load_slot_actions[i]) {
            load_slot_actions[i]->setText(slot_prefix + suffix);
            load_slot_actions[i]->setEnabled(emulation_running && has_file);
        }
    }
}
