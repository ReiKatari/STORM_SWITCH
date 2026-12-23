// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/main_window_internal.h"
#include <cmath>
#include <QApplication>
#include <QScreen>
#include "storm_switch/common/storm_icons.h"
#include "storm_switch/common/storm_theme.h"
#include "storm_switch/post_processing_dialog.h"
#include "video_core/gpu.h"
#include "video_core/renderer_base.h"

void MainWindow::InitializeRecentFileMenuActions() {
    for (int i = 0; i < max_recent_files_item; ++i) {
        actions_recent_files[i] = new QAction(this);
        actions_recent_files[i]->setVisible(false);
        connect(actions_recent_files[i], &QAction::triggered, this, &MainWindow::OnMenuRecentFile);

        ui->menu_recent_files->addAction(actions_recent_files[i]);
    }
    ui->menu_recent_files->addSeparator();
    QAction* action_clear_recent_files = new QAction(this);
    action_clear_recent_files->setText(tr("&Clear Recent Files"));
    connect(action_clear_recent_files, &QAction::triggered, this, [this] {
        UISettings::values.recent_files.clear();
        UpdateRecentFiles();
    });
    ui->menu_recent_files->addAction(action_clear_recent_files);

    UpdateRecentFiles();
}

namespace MainWindowInternal {

QIcon CreateVectorMenuIcon(const QString& icon_type, const QColor& accent_color) {
    // Delegate shared vector glyphs to crisp HiDPI StormIcons
    if (icon_type == QStringLiteral("play")) return StormIcons::Get(StormIcons::IconId::Play, 18);
    if (icon_type == QStringLiteral("pause")) return StormIcons::Get(StormIcons::IconId::Pause, 18);
    if (icon_type == QStringLiteral("stop")) return StormIcons::Get(StormIcons::IconId::Stop, 18);
    if (icon_type == QStringLiteral("restart")) return StormIcons::Get(StormIcons::IconId::Refresh, 18);
    if (icon_type == QStringLiteral("gear")) return StormIcons::Get(StormIcons::IconId::CustomizeGear, 18);
    if (icon_type == QStringLiteral("sliders")) return StormIcons::Get(StormIcons::IconId::Sliders, 18);
    if (icon_type == QStringLiteral("search")) return StormIcons::Get(StormIcons::IconId::Search, 18);
    if (icon_type == QStringLiteral("cloud_sync")) return StormIcons::Get(StormIcons::IconId::CloudSync, 18);
    if (icon_type == QStringLiteral("camera")) return StormIcons::Get(StormIcons::IconId::Camera, 18);
    if (icon_type == QStringLiteral("translate")) return StormIcons::Get(StormIcons::IconId::TranslateGlobe, 18);
    if (icon_type == QStringLiteral("terminal_log")) return StormIcons::Get(StormIcons::IconId::TerminalLog, 18);
    if (icon_type == QStringLiteral("verify_shield")) return StormIcons::Get(StormIcons::IconId::ShieldCheck, 18);
    if (icon_type == QStringLiteral("store_download")) return StormIcons::Get(StormIcons::IconId::DownloadArrow, 18);
    if (icon_type == QStringLiteral("clear_shaders")) return StormIcons::Get(StormIcons::IconId::TrashDelete, 18);
    if (icon_type == QStringLiteral("about_info")) return StormIcons::Get(StormIcons::IconId::InfoCircle, 18);
    if (icon_type == QStringLiteral("key")) return StormIcons::Get(StormIcons::IconId::KeyLock, 18);
    if (icon_type == QStringLiteral("firmware_chip")) return StormIcons::Get(StormIcons::IconId::Firmware, 18);
    if (icon_type == QStringLiteral("puzzle")) return StormIcons::Get(StormIcons::IconId::Mods, 18);
    if (icon_type == QStringLiteral("cheats_wand")) return StormIcons::Get(StormIcons::IconId::Cheats, 18);
    if (icon_type == QStringLiteral("joycon")) return StormIcons::Get(StormIcons::IconId::Gamepad, 18);
    if (icon_type == QStringLiteral("lobby_globe")) return StormIcons::Get(StormIcons::IconId::NetworkOnline, 18);
    if (icon_type == QStringLiteral("check_updates")) return StormIcons::Get(StormIcons::IconId::UpdateArrow, 18);

    const qreal dpr = QApplication::primaryScreen() ? QApplication::primaryScreen()->devicePixelRatio() : 1.0;
    const int px = static_cast<int>(std::ceil(18.0 * dpr));
    QPixmap pixmap(px, px);
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    const auto fill_alpha = [&](int alpha) {
        QColor c = accent_color;
        c.setAlpha(alpha);
        return c;
    };

    QPen pen(accent_color, 1.55, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);

    // Dynamic Save/Load numbered slots (save_slot_1..10, load_slot_1..10)
    if (icon_type.startsWith(QStringLiteral("save_slot_")) ||
        icon_type.startsWith(QStringLiteral("load_slot_"))) {
        const bool is_save = icon_type.startsWith(QStringLiteral("save_slot_"));
        const QString num = icon_type.mid(icon_type.lastIndexOf(QLatin1Char('_')) + 1);
        painter.setBrush(fill_alpha(45));
        painter.drawRoundedRect(QRectF(2.0, 2.5, 14.0, 13.0), 2.5, 2.5);
        painter.setBrush(Qt::NoBrush);
        // Tiny directional arrow on left
        if (is_save) {
            painter.drawLine(QPointF(5.0, 6.0), QPointF(5.0, 12.0));
            painter.drawLine(QPointF(3.5, 10.0), QPointF(5.0, 12.0));
            painter.drawLine(QPointF(6.5, 10.0), QPointF(5.0, 12.0));
        } else {
            painter.drawLine(QPointF(5.0, 12.0), QPointF(5.0, 6.0));
            painter.drawLine(QPointF(3.5, 8.0), QPointF(5.0, 6.0));
            painter.drawLine(QPointF(6.5, 8.0), QPointF(5.0, 6.0));
        }
        QFont f = painter.font();
        f.setPixelSize(num.size() > 1 ? 7 : 9);
        f.setBold(true);
        painter.setFont(f);
        painter.drawText(num.size() > 1 ? QRect(7, 3, 9, 12) : QRect(8, 3, 7, 12), Qt::AlignCenter, num);
        return QIcon(pixmap);
    }

    // ==================== FILE MENU ====================
    if (icon_type == QStringLiteral("nand_install")) {
        // NAND package box with downward install arrow
        painter.setBrush(fill_alpha(40));
        painter.drawRoundedRect(QRectF(2.5, 9.0, 13.0, 6.5), 1.5, 1.5);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(9.0, 2.0), QPointF(9.0, 11.5));
        painter.drawLine(QPointF(6.2, 8.8), QPointF(9.0, 11.5));
        painter.drawLine(QPointF(11.8, 8.8), QPointF(9.0, 11.5));
        painter.drawLine(QPointF(5.0, 13.2), QPointF(13.0, 13.2));
    } else if (icon_type == QStringLiteral("load_file")) {
        // Document with folded corner & small play/open arrow
        QPainterPath path;
        path.moveTo(3.5, 2.0);
        path.lineTo(10.5, 2.0);
        path.lineTo(14.5, 6.0);
        path.lineTo(14.5, 16.0);
        path.lineTo(3.5, 16.0);
        path.closeSubpath();
        painter.setBrush(fill_alpha(38));
        painter.drawPath(path);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(10.5, 2.0), QPointF(10.5, 6.0));
        painter.drawLine(QPointF(10.5, 6.0), QPointF(14.5, 6.0));
        QPolygonF tri;
        tri << QPointF(7.2, 8.5) << QPointF(11.6, 11.2) << QPointF(7.2, 13.8);
        painter.setBrush(accent_color);
        painter.drawPolygon(tri);
    } else if (icon_type == QStringLiteral("load_folder")) {
        // Folder with plus inside
        QPainterPath path;
        path.moveTo(2.0, 4.0);
        path.lineTo(6.5, 4.0);
        path.lineTo(8.2, 6.0);
        path.lineTo(16.0, 6.0);
        path.lineTo(16.0, 15.0);
        path.lineTo(2.0, 15.0);
        path.closeSubpath();
        painter.setBrush(fill_alpha(55));
        painter.drawPath(path);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(9.0, 8.2), QPointF(9.0, 12.8));
        painter.drawLine(QPointF(6.7, 10.5), QPointF(11.3, 10.5));
    } else if (icon_type == QStringLiteral("clock")) {
        // Recent files clock
        painter.setBrush(fill_alpha(35));
        painter.drawEllipse(QRectF(2.2, 2.2, 13.6, 13.6));
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(9.0, 9.0), QPointF(9.0, 5.0));
        painter.drawLine(QPointF(9.0, 9.0), QPointF(12.5, 10.8));
    } else if (icon_type == QStringLiteral("quick_save")) {
        // Floppy disk
        QPainterPath path;
        path.moveTo(3.0, 2.2);
        path.lineTo(12.2, 2.2);
        path.lineTo(15.2, 5.2);
        path.lineTo(15.2, 15.6);
        path.lineTo(3.0, 15.6);
        path.closeSubpath();
        painter.setBrush(fill_alpha(40));
        painter.drawPath(path);
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(QRectF(5.5, 2.2, 5.5, 4.0));
        painter.fillRect(QRectF(5.2, 9.5, 7.6, 5.0), accent_color);
    } else if (icon_type == QStringLiteral("quick_load")) {
        // Upward upload/load from tray
        painter.drawLine(QPointF(9.0, 12.5), QPointF(9.0, 3.0));
        painter.drawLine(QPointF(5.5, 6.5), QPointF(9.0, 3.0));
        painter.drawLine(QPointF(12.5, 6.5), QPointF(9.0, 3.0));
        painter.drawLine(QPointF(3.0, 11.5), QPointF(3.0, 15.2));
        painter.drawLine(QPointF(3.0, 15.2), QPointF(15.0, 15.2));
        painter.drawLine(QPointF(15.0, 15.2), QPointF(15.0, 11.5));
    } else if (icon_type == QStringLiteral("save_slots")) {
        // Stacked slots with down-arrow badge
        painter.setBrush(fill_alpha(45));
        painter.drawRoundedRect(QRectF(2.0, 2.5, 9.5, 3.4), 1.0, 1.0);
        painter.drawRoundedRect(QRectF(2.0, 7.3, 9.5, 3.4), 1.0, 1.0);
        painter.drawRoundedRect(QRectF(2.0, 12.1, 9.5, 3.4), 1.0, 1.0);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(14.5, 4.0), QPointF(14.5, 13.5));
        painter.drawLine(QPointF(12.5, 11.2), QPointF(14.5, 13.5));
        painter.drawLine(QPointF(16.3, 11.2), QPointF(14.5, 13.5));
    } else if (icon_type == QStringLiteral("load_slots")) {
        // Stacked slots with up-arrow badge
        painter.setBrush(fill_alpha(45));
        painter.drawRoundedRect(QRectF(2.0, 2.5, 9.5, 3.4), 1.0, 1.0);
        painter.drawRoundedRect(QRectF(2.0, 7.3, 9.5, 3.4), 1.0, 1.0);
        painter.drawRoundedRect(QRectF(2.0, 12.1, 9.5, 3.4), 1.0, 1.0);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(14.5, 14.0), QPointF(14.5, 4.5));
        painter.drawLine(QPointF(12.5, 6.8), QPointF(14.5, 4.5));
        painter.drawLine(QPointF(16.3, 6.8), QPointF(14.5, 4.5));
    } else if (icon_type == QStringLiteral("save_manager")) {
        // Two-drawer filing cabinet
        painter.setBrush(fill_alpha(38));
        painter.drawRoundedRect(QRectF(3.0, 2.0, 12.0, 14.0), 1.6, 1.6);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(3.0, 9.0), QPointF(15.0, 9.0));
        painter.drawLine(QPointF(7.2, 5.5), QPointF(10.8, 5.5));
        painter.drawLine(QPointF(7.2, 12.5), QPointF(10.8, 12.5));
    } else if (icon_type == QStringLiteral("amiibo")) {
        // NFC tag with hole & radio waves
        QPainterPath path;
        path.moveTo(2.5, 8.0);
        path.lineTo(8.0, 2.5);
        path.lineTo(15.2, 2.5);
        path.lineTo(15.2, 9.8);
        path.lineTo(9.8, 15.2);
        path.closeSubpath();
        painter.setBrush(fill_alpha(42));
        painter.drawPath(path);
        painter.setBrush(accent_color);
        painter.drawEllipse(QPointF(11.6, 6.2), 1.3, 1.3);
    } else if (icon_type == QStringLiteral("amiibo_db")) {
        // Cloud with small NFC dot waves
        QPainterPath cloud;
        cloud.moveTo(4.5, 13.5);
        cloud.lineTo(13.5, 13.5);
        cloud.quadTo(16.2, 13.5, 16.0, 10.8);
        cloud.quadTo(16.0, 8.5, 13.5, 8.2);
        cloud.quadTo(12.8, 4.5, 9.0, 4.5);
        cloud.quadTo(5.6, 4.5, 5.0, 8.2);
        cloud.quadTo(2.2, 8.5, 2.2, 11.0);
        cloud.quadTo(2.2, 13.5, 4.5, 13.5);
        painter.setBrush(fill_alpha(40));
        painter.drawPath(cloud);
        painter.setBrush(Qt::NoBrush);
        painter.drawArc(QRectF(6.5, 7.2, 5.0, 5.0), 30 * 16, 120 * 16);
        painter.drawPoint(QPointF(9.0, 11.2));
    } else if (icon_type == QStringLiteral("open_folders")) {
        // Classic open folder with tilted front flap
        QPainterPath back;
        back.moveTo(2.0, 4.0);
        back.lineTo(6.5, 4.0);
        back.lineTo(8.0, 6.0);
        back.lineTo(14.5, 6.0);
        back.lineTo(14.5, 8.5);
        painter.drawPath(back);
        QPainterPath front;
        front.moveTo(2.0, 4.0);
        front.lineTo(2.0, 14.8);
        front.lineTo(14.2, 14.8);
        front.lineTo(16.4, 8.5);
        front.lineTo(4.6, 8.5);
        front.lineTo(2.0, 14.8);
        painter.setBrush(fill_alpha(60));
        painter.drawPath(front);
    } else if (icon_type == QStringLiteral("folder_root")) {
        // Root folder with roof chevron inside
        QPainterPath path;
        path.moveTo(2.0, 4.0);
        path.lineTo(6.5, 4.0);
        path.lineTo(8.0, 6.0);
        path.lineTo(16.0, 6.0);
        path.lineTo(16.0, 15.0);
        path.lineTo(2.0, 15.0);
        path.closeSubpath();
        painter.setBrush(fill_alpha(45));
        painter.drawPath(path);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(6.0, 11.5), QPointF(9.0, 8.5));
        painter.drawLine(QPointF(9.0, 8.5), QPointF(12.0, 11.5));
        painter.drawLine(QPointF(7.2, 13.0), QPointF(10.8, 13.0));
    } else if (icon_type == QStringLiteral("folder_nand")) {
        // Folder with microchip square inside
        QPainterPath path;
        path.moveTo(2.0, 4.0);
        path.lineTo(6.5, 4.0);
        path.lineTo(8.0, 6.0);
        path.lineTo(16.0, 6.0);
        path.lineTo(16.0, 15.0);
        path.lineTo(2.0, 15.0);
        path.closeSubpath();
        painter.setBrush(fill_alpha(42));
        painter.drawPath(path);
        painter.setBrush(accent_color);
        painter.drawRect(QRectF(7.2, 8.8, 3.6, 3.6));
    } else if (icon_type == QStringLiteral("sd_card")) {
        // MicroSD card silhouette with notched side
        QPainterPath sd;
        sd.moveTo(4.5, 2.2);
        sd.lineTo(13.5, 2.2);
        sd.lineTo(13.5, 7.2);
        sd.lineTo(12.2, 8.5);
        sd.lineTo(13.5, 9.8);
        sd.lineTo(13.5, 15.8);
        sd.lineTo(4.5, 15.8);
        sd.closeSubpath();
        painter.setBrush(fill_alpha(42));
        painter.drawPath(sd);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(6.8, 4.0), QPointF(6.8, 6.8));
        painter.drawLine(QPointF(9.0, 4.0), QPointF(9.0, 6.8));
        painter.drawLine(QPointF(11.2, 4.0), QPointF(11.2, 6.8));
    } else if (icon_type == QStringLiteral("folder_mods")) {
        // Folder with diamond mod emblem inside
        QPainterPath path;
        path.moveTo(2.0, 4.0);
        path.lineTo(6.5, 4.0);
        path.lineTo(8.0, 6.0);
        path.lineTo(16.0, 6.0);
        path.lineTo(16.0, 15.0);
        path.lineTo(2.0, 15.0);
        path.closeSubpath();
        painter.setBrush(fill_alpha(42));
        painter.drawPath(path);
        QPolygonF dia;
        dia << QPointF(9.0, 8.0) << QPointF(11.6, 10.6) << QPointF(9.0, 13.2) << QPointF(6.4, 10.6);
        painter.setBrush(accent_color);
        painter.drawPolygon(dia);
    } else if (icon_type == QStringLiteral("folder_logs")) {
        // Log page with text lines
        painter.setBrush(fill_alpha(35));
        painter.drawRoundedRect(QRectF(3.2, 2.0, 11.6, 14.0), 1.5, 1.5);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(5.6, 5.5), QPointF(12.4, 5.5));
        painter.drawLine(QPointF(5.6, 8.8), QPointF(12.4, 8.8));
        painter.drawLine(QPointF(5.6, 12.1), QPointF(10.0, 12.1));
    } else if (icon_type == QStringLiteral("exit")) {
        // Exit door with right arrow
        painter.drawLine(QPointF(9.5, 2.5), QPointF(3.0, 2.5));
        painter.drawLine(QPointF(3.0, 2.5), QPointF(3.0, 15.5));
        painter.drawLine(QPointF(3.0, 15.5), QPointF(9.5, 15.5));
        painter.drawLine(QPointF(7.5, 9.0), QPointF(15.5, 9.0));
        painter.drawLine(QPointF(12.5, 6.0), QPointF(15.5, 9.0));
        painter.drawLine(QPointF(12.5, 12.0), QPointF(15.5, 9.0));

    // ==================== EMULATION MENU ====================
    } else if (icon_type == QStringLiteral("pause")) {
        painter.setBrush(accent_color);
        painter.drawRoundedRect(QRectF(4.0, 3.0, 3.2, 12.0), 1.0, 1.0);
        painter.drawRoundedRect(QRectF(10.8, 3.0, 3.2, 12.0), 1.0, 1.0);
    } else if (icon_type == QStringLiteral("stop")) {
        painter.setBrush(accent_color);
        painter.drawRoundedRect(QRectF(3.5, 3.5, 11.0, 11.0), 1.8, 1.8);
    } else if (icon_type == QStringLiteral("restart")) {
        painter.drawArc(QRectF(2.5, 2.5, 13.0, 13.0), 40 * 16, 265 * 16);
        painter.drawLine(QPointF(13.8, 4.2), QPointF(15.5, 8.0));
        painter.drawLine(QPointF(11.4, 7.5), QPointF(15.5, 8.0));
    } else if (icon_type == QStringLiteral("gear")) {
        painter.setBrush(fill_alpha(45));
        painter.drawEllipse(QPointF(9.0, 9.0), 4.8, 4.8);
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(QPointF(9.0, 9.0), 2.1, 2.1);
        for (int i = 0; i < 8; ++i) {
            painter.save();
            painter.translate(9.0, 9.0);
            painter.rotate(i * 45.0);
            painter.fillRect(QRectF(-1.0, -7.6, 2.0, 2.7), accent_color);
            painter.restore();
        }
    } else if (icon_type == QStringLiteral("game_settings")) {
        // Controller with wrench/config ring
        painter.setBrush(fill_alpha(40));
        painter.drawRoundedRect(QRectF(2.0, 4.2, 14.0, 9.6), 3.2, 3.2);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(4.8, 9.0), QPointF(7.8, 9.0));
        painter.drawLine(QPointF(6.3, 7.5), QPointF(6.3, 10.5));
        painter.setBrush(accent_color);
        painter.drawEllipse(QPointF(12.2, 7.7), 1.0, 1.0);
        painter.drawEllipse(QPointF(12.2, 10.4), 1.0, 1.0);
        painter.drawEllipse(QPointF(10.8, 9.0), 1.0, 1.0);
        painter.drawEllipse(QPointF(13.6, 9.0), 1.0, 1.0);
    } else if (icon_type == QStringLiteral("sliders")) {
        // 3 horizontal equalizer sliders with offset knobs (Settings Profiles)
        painter.drawLine(QPointF(2.2, 4.2), QPointF(15.8, 4.2));
        painter.drawLine(QPointF(2.2, 9.0), QPointF(15.8, 9.0));
        painter.drawLine(QPointF(2.2, 13.8), QPointF(15.8, 13.8));
        painter.setBrush(accent_color);
        painter.drawEllipse(QPointF(6.2, 4.2), 2.0, 2.0);
        painter.drawEllipse(QPointF(12.0, 9.0), 2.0, 2.0);
        painter.drawEllipse(QPointF(7.6, 13.8), 2.0, 2.0);
    } else if (icon_type == QStringLiteral("shield_bolt")) {
        // Protective shield with optimization lightning bolt inside (STORM GameFix)
        QPainterPath shield;
        shield.moveTo(9.0, 2.0);
        shield.lineTo(15.0, 4.2);
        shield.lineTo(15.0, 9.2);
        shield.quadTo(15.0, 14.4, 9.0, 16.2);
        shield.quadTo(3.0, 14.4, 3.0, 9.2);
        shield.lineTo(3.0, 4.2);
        shield.closeSubpath();
        painter.setBrush(fill_alpha(45));
        painter.drawPath(shield);
        QPolygonF bolt;
        bolt << QPointF(9.8, 4.8) << QPointF(6.6, 9.5) << QPointF(9.0, 9.5)
             << QPointF(8.2, 13.4) << QPointF(11.6, 8.4) << QPointF(9.2, 8.4);
        painter.setBrush(accent_color);
        painter.setPen(Qt::NoPen);
        painter.drawPolygon(bolt);

    // ==================== VIEW MENU ====================
    } else if (icon_type == QStringLiteral("fullscreen")) {
        painter.drawLine(QPointF(2.2, 6.2), QPointF(2.2, 2.2));
        painter.drawLine(QPointF(2.2, 2.2), QPointF(6.2, 2.2));
        painter.drawLine(QPointF(15.8, 6.2), QPointF(15.8, 2.2));
        painter.drawLine(QPointF(15.8, 2.2), QPointF(11.8, 2.2));
        painter.drawLine(QPointF(2.2, 11.8), QPointF(2.2, 15.8));
        painter.drawLine(QPointF(2.2, 15.8), QPointF(6.2, 15.8));
        painter.drawLine(QPointF(15.8, 11.8), QPointF(15.8, 15.8));
        painter.drawLine(QPointF(15.8, 15.8), QPointF(11.8, 15.8));
    } else if (icon_type == QStringLiteral("single_window")) {
        painter.setBrush(fill_alpha(35));
        painter.drawRoundedRect(QRectF(2.2, 3.0, 13.6, 12.0), 1.8, 1.8);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(2.2, 6.5), QPointF(15.8, 6.5));
        painter.drawPoint(QPointF(4.6, 4.8));
        painter.drawPoint(QPointF(6.8, 4.8));
    } else if (icon_type == QStringLiteral("window_resize")) {
        // Monitor with diagonal resize arrow inside
        painter.setBrush(fill_alpha(35));
        painter.drawRoundedRect(QRectF(2.0, 2.5, 14.0, 10.2), 1.5, 1.5);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(9.0, 12.7), QPointF(9.0, 15.5));
        painter.drawLine(QPointF(6.0, 15.5), QPointF(12.0, 15.5));
        painter.drawLine(QPointF(6.0, 9.8), QPointF(12.0, 5.2));
        painter.drawLine(QPointF(9.5, 5.2), QPointF(12.0, 5.2));
        painter.drawLine(QPointF(12.0, 5.2), QPointF(12.0, 7.6));
    } else if (icon_type == QStringLiteral("res_720") ||
               icon_type == QStringLiteral("res_900") ||
               icon_type == QStringLiteral("res_1080")) {
        // Crisp rounded resolution badge with distinct text label (720 / 900 / FHD)
        painter.setBrush(fill_alpha(45));
        painter.drawRoundedRect(QRectF(1.5, 3.5, 15.0, 11.0), 2.5, 2.5);
        QFont f = painter.font();
        f.setPixelSize(7);
        f.setBold(true);
        painter.setFont(f);
        const QString label = (icon_type == QStringLiteral("res_720"))  ? QStringLiteral("720")
                            : (icon_type == QStringLiteral("res_900"))  ? QStringLiteral("900")
                                                                        : QStringLiteral("FHD");
        painter.drawText(QRect(1, 3, 16, 12), Qt::AlignCenter, label);
    } else if (icon_type == QStringLiteral("bug_debug")) {
        // Debug beetle silhouette
        painter.setBrush(fill_alpha(48));
        painter.drawEllipse(QRectF(5.2, 5.5, 7.6, 9.2));
        painter.setBrush(Qt::NoBrush);
        painter.drawArc(QRectF(6.5, 3.0, 5.0, 4.0), 0, 180 * 16);
        painter.drawLine(QPointF(9.0, 6.0), QPointF(9.0, 14.5));
        painter.drawLine(QPointF(2.5, 8.0), QPointF(5.2, 8.5));
        painter.drawLine(QPointF(2.2, 11.0), QPointF(5.2, 11.0));
        painter.drawLine(QPointF(2.8, 14.0), QPointF(5.6, 13.0));
        painter.drawLine(QPointF(15.5, 8.0), QPointF(12.8, 8.5));
        painter.drawLine(QPointF(15.8, 11.0), QPointF(12.8, 11.0));
        painter.drawLine(QPointF(15.2, 14.0), QPointF(12.4, 13.0));
    } else if (icon_type == QStringLiteral("layout_mode")) {
        // Split layout frame (sidebar + 2 right panes)
        painter.setBrush(fill_alpha(38));
        painter.drawRoundedRect(QRectF(2.2, 2.5, 13.6, 13.0), 1.6, 1.6);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(6.8, 2.5), QPointF(6.8, 15.5));
        painter.drawLine(QPointF(6.8, 9.0), QPointF(15.8, 9.0));
    } else if (icon_type == QStringLiteral("tree_view")) {
        // Hierarchical indented tree branches
        painter.drawLine(QPointF(3.5, 3.0), QPointF(3.5, 13.5));
        painter.drawLine(QPointF(3.5, 4.5), QPointF(7.5, 4.5));
        painter.drawLine(QPointF(3.5, 9.0), QPointF(9.5, 9.0));
        painter.drawLine(QPointF(3.5, 13.5), QPointF(9.5, 13.5));
        painter.setBrush(accent_color);
        painter.drawRect(QRectF(7.5, 3.2, 7.5, 2.6));
        painter.drawRect(QRectF(9.5, 7.7, 5.5, 2.6));
        painter.drawRect(QRectF(9.5, 12.2, 5.5, 2.6));
    } else if (icon_type == QStringLiteral("grid_view")) {
        painter.setBrush(fill_alpha(55));
        painter.drawRect(QRectF(2.4, 2.4, 5.2, 5.2));
        painter.drawRect(QRectF(10.4, 2.4, 5.2, 5.2));
        painter.drawRect(QRectF(2.4, 10.4, 5.2, 5.2));
        painter.drawRect(QRectF(10.4, 10.4, 5.2, 5.2));
    } else if (icon_type == QStringLiteral("carousel")) {
        painter.setBrush(fill_alpha(45));
        painter.drawRoundedRect(QRectF(5.2, 2.5, 7.6, 13.0), 1.4, 1.4);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(2.2, 4.5), QPointF(2.2, 13.5));
        painter.drawLine(QPointF(15.8, 4.5), QPointF(15.8, 13.5));
    } else if (icon_type == QStringLiteral("icon_size")) {
        // Small-to-large scale squares with diagonal arrow
        painter.setBrush(fill_alpha(40));
        painter.drawRect(QRectF(2.5, 9.5, 5.8, 5.8));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(QRectF(7.5, 2.5, 8.0, 8.0));
        painter.drawLine(QPointF(9.5, 8.5), QPointF(13.5, 4.5));
        painter.drawLine(QPointF(11.0, 4.5), QPointF(13.5, 4.5));
        painter.drawLine(QPointF(13.5, 4.5), QPointF(13.5, 7.0));
    } else if (icon_type == QStringLiteral("search")) {
        painter.setBrush(fill_alpha(38));
        painter.drawEllipse(QRectF(2.8, 2.8, 8.4, 8.4));
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(10.2, 10.2), QPointF(15.2, 15.2));
    } else if (icon_type == QStringLiteral("status_bar")) {
        // Window with highlighted solid bottom bar
        painter.drawRoundedRect(QRectF(2.2, 2.8, 13.6, 12.4), 1.6, 1.6);
        painter.fillRect(QRectF(2.8, 11.4, 12.4, 3.2), accent_color);
    } else if (icon_type == QStringLiteral("perf_gauge")) {
        // Live FPS pulse waveform inside frame
        painter.setBrush(fill_alpha(35));
        painter.drawRoundedRect(QRectF(2.0, 3.0, 14.0, 12.0), 1.8, 1.8);
        painter.setBrush(Qt::NoBrush);
        QPainterPath pulse;
        pulse.moveTo(3.5, 10.2);
        pulse.lineTo(6.2, 10.2);
        pulse.lineTo(7.8, 5.5);
        pulse.lineTo(10.2, 12.5);
        pulse.lineTo(11.8, 8.2);
        pulse.lineTo(14.5, 8.2);
        painter.drawPath(pulse);
    } else if (icon_type == QStringLiteral("nand_manager")) {
        // Hard drive / storage unit with activity LED
        painter.setBrush(fill_alpha(42));
        painter.drawRoundedRect(QRectF(2.2, 4.0, 13.6, 10.0), 2.0, 2.0);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(2.2, 10.0), QPointF(15.8, 10.0));
        painter.setBrush(accent_color);
        painter.drawEllipse(QPointF(12.6, 12.0), 1.0, 1.0);
        painter.drawLine(QPointF(5.0, 12.0), QPointF(9.0, 12.0));
    } else if (icon_type == QStringLiteral("title_label")) {
        // Typography Aa label badge (Show Game Name)
        painter.setBrush(fill_alpha(38));
        painter.drawRoundedRect(QRectF(2.0, 3.2, 14.0, 11.6), 2.0, 2.0);
        QFont f = painter.font();
        f.setPixelSize(8);
        f.setBold(true);
        painter.setFont(f);
        painter.drawText(QRect(2, 3, 14, 12), Qt::AlignCenter, QStringLiteral("Aa"));

    // ==================== TOOLS MENU ====================
    } else if (icon_type == QStringLiteral("store_download")) {
        // Shopping bag / catalog store with downward download arrow
        painter.setBrush(fill_alpha(40));
        painter.drawRoundedRect(QRectF(3.0, 6.0, 12.0, 9.8), 1.8, 1.8);
        painter.setBrush(Qt::NoBrush);
        painter.drawArc(QRectF(6.0, 2.5, 6.0, 6.5), 0, 180 * 16);
        painter.drawLine(QPointF(9.0, 8.2), QPointF(9.0, 13.4));
        painter.drawLine(QPointF(6.8, 11.4), QPointF(9.0, 13.4));
        painter.drawLine(QPointF(11.2, 11.4), QPointF(9.0, 13.4));
    } else if (icon_type == QStringLiteral("user_profiles")) {
        // Dual user avatars
        painter.setBrush(fill_alpha(45));
        painter.drawEllipse(QRectF(4.8, 2.8, 5.2, 5.2));
        painter.setBrush(Qt::NoBrush);
        painter.drawArc(QRectF(2.2, 9.2, 10.4, 7.2), 0, 180 * 16);
        painter.drawEllipse(QRectF(11.2, 4.8, 4.0, 4.0));
        painter.drawArc(QRectF(10.0, 10.2, 6.4, 5.8), 0, 180 * 16);
    } else if (icon_type == QStringLiteral("clear_shaders")) {
        // Trash bin with sparkle/flame clear mark
        painter.drawLine(QPointF(2.5, 4.5), QPointF(15.5, 4.5));
        painter.drawLine(QPointF(6.5, 2.2), QPointF(11.5, 2.2));
        painter.setBrush(fill_alpha(42));
        painter.drawRoundedRect(QRectF(4.2, 4.5, 9.6, 11.2), 1.2, 1.2);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(7.2, 7.4), QPointF(10.8, 12.6));
        painter.drawLine(QPointF(10.8, 7.4), QPointF(7.2, 12.6));
    } else if (icon_type == QStringLiteral("cloud_sync")) {
        // Cloud with bidirectional sync arrows
        QPainterPath cloud;
        cloud.moveTo(4.2, 11.8);
        cloud.lineTo(13.8, 11.8);
        cloud.quadTo(16.0, 11.8, 16.0, 9.4);
        cloud.quadTo(16.0, 7.2, 13.6, 6.8);
        cloud.quadTo(12.8, 3.2, 9.0, 3.2);
        cloud.quadTo(5.4, 3.2, 4.8, 6.8);
        cloud.quadTo(2.0, 7.2, 2.0, 9.5);
        cloud.quadTo(2.0, 11.8, 4.2, 11.8);
        painter.setBrush(fill_alpha(38));
        painter.drawPath(cloud);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(6.5, 11.5), QPointF(6.5, 15.8));
        painter.drawLine(QPointF(4.8, 13.8), QPointF(6.5, 15.8));
        painter.drawLine(QPointF(8.2, 13.8), QPointF(6.5, 15.8));
        painter.drawLine(QPointF(11.5, 15.8), QPointF(11.5, 11.5));
        painter.drawLine(QPointF(9.8, 13.5), QPointF(11.5, 11.5));
        painter.drawLine(QPointF(13.2, 13.5), QPointF(11.5, 11.5));
    } else if (icon_type == QStringLiteral("key")) {
        // Classic key
        painter.setBrush(fill_alpha(42));
        painter.drawEllipse(QRectF(2.4, 6.0, 5.6, 5.6));
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(8.0, 8.8), QPointF(15.6, 8.8));
        painter.drawLine(QPointF(12.4, 8.8), QPointF(12.4, 12.2));
        painter.drawLine(QPointF(15.2, 8.8), QPointF(15.2, 11.6));
    } else if (icon_type == QStringLiteral("key_cloud")) {
        // Cloud download with key ring (Install Keys Online)
        QPainterPath cloud;
        cloud.moveTo(4.2, 10.8);
        cloud.lineTo(13.8, 10.8);
        cloud.quadTo(16.0, 10.8, 16.0, 8.6);
        cloud.quadTo(16.0, 6.4, 13.6, 6.0);
        cloud.quadTo(12.8, 2.8, 9.0, 2.8);
        cloud.quadTo(5.4, 2.8, 4.8, 6.0);
        cloud.quadTo(2.0, 6.4, 2.0, 8.6);
        cloud.quadTo(2.0, 10.8, 4.2, 10.8);
        painter.setBrush(fill_alpha(40));
        painter.drawPath(cloud);
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(QRectF(4.0, 12.2, 3.4, 3.4));
        painter.drawLine(QPointF(7.4, 13.9), QPointF(13.8, 13.9));
        painter.drawLine(QPointF(11.8, 13.9), QPointF(11.8, 15.8));
    } else if (icon_type == QStringLiteral("key_zip")) {
        // Zip archive with central zipper teeth
        painter.setBrush(fill_alpha(40));
        painter.drawRoundedRect(QRectF(3.0, 2.2, 12.0, 13.6), 1.8, 1.8);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(9.0, 2.2), QPointF(9.0, 11.0));
        painter.drawLine(QPointF(7.2, 4.6), QPointF(9.0, 4.6));
        painter.drawLine(QPointF(9.0, 6.8), QPointF(10.8, 6.8));
        painter.drawLine(QPointF(7.2, 9.0), QPointF(9.0, 9.0));
        painter.setBrush(accent_color);
        painter.drawRect(QRectF(7.5, 11.2, 3.0, 2.8));
    } else if (icon_type == QStringLiteral("key_file")) {
        // Document file with key lock glyph (Install Keys from File)
        QPainterPath doc;
        doc.moveTo(3.2, 2.0);
        doc.lineTo(10.8, 2.0);
        doc.lineTo(14.8, 6.0);
        doc.lineTo(14.8, 16.0);
        doc.lineTo(3.2, 16.0);
        doc.closeSubpath();
        painter.setBrush(fill_alpha(38));
        painter.drawPath(doc);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(10.8, 2.0), QPointF(10.8, 6.0));
        painter.drawLine(QPointF(10.8, 6.0), QPointF(14.8, 6.0));
        painter.drawEllipse(QRectF(5.5, 9.5, 3.2, 3.2));
        painter.drawLine(QPointF(8.7, 11.1), QPointF(12.6, 11.1));
        painter.drawLine(QPointF(11.4, 11.1), QPointF(11.4, 13.0));
    } else if (icon_type == QStringLiteral("firmware_chip")) {
        // CPU / Firmware microchip with pins on all 4 sides
        painter.setBrush(fill_alpha(45));
        painter.drawRoundedRect(QRectF(4.6, 4.6, 8.8, 8.8), 1.4, 1.4);
        painter.setBrush(accent_color);
        painter.drawRect(QRectF(7.4, 7.4, 3.2, 3.2));
        painter.setBrush(Qt::NoBrush);
        for (qreal p : {6.8, 11.2}) {
            painter.drawLine(QPointF(p, 2.0), QPointF(p, 4.4));
            painter.drawLine(QPointF(p, 13.6), QPointF(p, 16.0));
            painter.drawLine(QPointF(2.0, p), QPointF(4.4, p));
            painter.drawLine(QPointF(13.6, p), QPointF(16.0, p));
        }
    } else if (icon_type == QStringLiteral("firmware_cloud")) {
        // Network/online download arrow into cloud (Install Firmware Online)
        painter.setBrush(fill_alpha(35));
        painter.drawEllipse(QRectF(2.4, 2.4, 10.6, 10.6));
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(2.4, 7.7), QPointF(13.0, 7.7));
        painter.drawEllipse(QRectF(5.2, 2.4, 5.0, 10.6));
        // Download arrow bottom-right
        painter.drawLine(QPointF(13.8, 9.5), QPointF(13.8, 15.8));
        painter.drawLine(QPointF(11.6, 13.6), QPointF(13.8, 15.8));
        painter.drawLine(QPointF(16.0, 13.6), QPointF(13.8, 15.8));
    } else if (icon_type == QStringLiteral("firmware_folder")) {
        // Folder with downward arrow inside (Install Firmware from Folder)
        QPainterPath path;
        path.moveTo(2.0, 4.0);
        path.lineTo(6.5, 4.0);
        path.lineTo(8.0, 6.0);
        path.lineTo(16.0, 6.0);
        path.lineTo(16.0, 15.0);
        path.lineTo(2.0, 15.0);
        path.closeSubpath();
        painter.setBrush(fill_alpha(45));
        painter.drawPath(path);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(9.0, 8.0), QPointF(9.0, 13.0));
        painter.drawLine(QPointF(6.8, 10.8), QPointF(9.0, 13.0));
        painter.drawLine(QPointF(11.2, 10.8), QPointF(9.0, 13.0));
    } else if (icon_type == QStringLiteral("firmware_zip")) {
        // Sealed package box (Install Firmware from ZIP)
        painter.setBrush(fill_alpha(42));
        painter.drawRoundedRect(QRectF(2.5, 4.0, 13.0, 11.5), 1.5, 1.5);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(2.5, 7.5), QPointF(15.5, 7.5));
        painter.drawLine(QPointF(9.0, 4.0), QPointF(9.0, 15.5));
        painter.drawLine(QPointF(6.5, 2.2), QPointF(11.5, 2.2));
    } else if (icon_type == QStringLiteral("verify_shield")) {
        // Shield with checkmark inside
        QPainterPath shield;
        shield.moveTo(9.0, 2.0);
        shield.lineTo(15.0, 4.2);
        shield.lineTo(15.0, 9.4);
        shield.quadTo(15.0, 14.5, 9.0, 16.2);
        shield.quadTo(3.0, 14.5, 3.0, 9.4);
        shield.lineTo(3.0, 4.2);
        shield.closeSubpath();
        painter.setBrush(fill_alpha(42));
        painter.drawPath(shield);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(6.0, 9.2), QPointF(8.2, 11.6));
        painter.drawLine(QPointF(8.2, 11.6), QPointF(12.4, 6.6));
    } else if (icon_type == QStringLiteral("data_storage")) {
        // 3-tier database cylinder
        painter.setBrush(fill_alpha(40));
        painter.drawEllipse(QRectF(3.0, 2.6, 12.0, 4.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawArc(QRectF(3.0, 6.8, 12.0, 4.0), 180 * 16, 180 * 16);
        painter.drawArc(QRectF(3.0, 11.0, 12.0, 4.0), 180 * 16, 180 * 16);
        painter.drawLine(QPointF(3.0, 4.6), QPointF(3.0, 13.0));
        painter.drawLine(QPointF(15.0, 4.6), QPointF(15.0, 13.0));
    } else if (icon_type == QStringLiteral("amiibo_cabinet")) {
        // Amiibo pedestal/figure stand
        painter.setBrush(fill_alpha(45));
        painter.drawEllipse(QRectF(6.2, 2.4, 5.6, 5.6));
        painter.drawRoundedRect(QRectF(3.0, 12.2, 12.0, 3.4), 1.4, 1.4);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(9.0, 8.0), QPointF(9.0, 12.2));
    } else if (icon_type == QStringLiteral("pencil")) {
        // Diagonal editing pencil
        painter.drawLine(QPointF(3.0, 15.0), QPointF(5.6, 15.0));
        painter.drawLine(QPointF(3.0, 15.0), QPointF(3.0, 12.4));
        painter.drawLine(QPointF(3.6, 12.0), QPointF(12.0, 3.6));
        painter.drawLine(QPointF(6.0, 14.4), QPointF(14.4, 6.0));
        painter.drawLine(QPointF(12.0, 3.6), QPointF(14.4, 6.0));
    } else if (icon_type == QStringLiteral("eraser")) {
        // Angled rubber eraser block
        QPolygonF block;
        block << QPointF(9.5, 3.0) << QPointF(15.2, 8.2) << QPointF(9.2, 14.5) << QPointF(3.5, 9.3);
        painter.setBrush(fill_alpha(45));
        painter.drawPolygon(block);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(6.5, 6.2), QPointF(12.0, 11.4));
        painter.drawLine(QPointF(3.0, 15.2), QPointF(14.5, 15.2));
    } else if (icon_type == QStringLiteral("restore_undo")) {
        // Counter-clockwise restore arrow with center dot
        painter.drawArc(QRectF(2.6, 2.6, 12.8, 12.8), 140 * 16, -260 * 16);
        painter.drawLine(QPointF(4.2, 4.4), QPointF(2.6, 8.2));
        painter.drawLine(QPointF(6.6, 7.6), QPointF(2.6, 8.2));
        painter.setBrush(accent_color);
        painter.drawEllipse(QPointF(9.0, 9.0), 1.6, 1.6);
    } else if (icon_type == QStringLiteral("format_wipe")) {
        // Disk/card with diagonal wipe slash
        painter.setBrush(fill_alpha(38));
        painter.drawEllipse(QRectF(2.6, 2.6, 12.8, 12.8));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(QPointF(9.0, 9.0), 2.2, 2.2);
        painter.drawLine(QPointF(3.4, 14.6), QPointF(14.6, 3.4));
    } else if (icon_type == QStringLiteral("applets")) {
        // 3 rounded squares + 1 top-right rotated diamond (System Applets)
        painter.setBrush(fill_alpha(45));
        painter.drawRoundedRect(QRectF(2.2, 2.2, 5.2, 5.2), 1.2, 1.2);
        painter.drawRoundedRect(QRectF(2.2, 10.6, 5.2, 5.2), 1.2, 1.2);
        painter.drawRoundedRect(QRectF(10.6, 10.6, 5.2, 5.2), 1.2, 1.2);
        QPolygonF dia;
        dia << QPointF(13.2, 1.8) << QPointF(16.2, 4.8) << QPointF(13.2, 7.8) << QPointF(10.2, 4.8);
        painter.setBrush(accent_color);
        painter.drawPolygon(dia);
    } else if (icon_type == QStringLiteral("photo")) {
        // Landscape photo frame
        painter.setBrush(fill_alpha(35));
        painter.drawRoundedRect(QRectF(2.2, 2.5, 13.6, 13.0), 1.5, 1.5);
        painter.setBrush(accent_color);
        painter.drawEllipse(QPointF(5.8, 6.0), 1.3, 1.3);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(3.0, 13.5), QPointF(7.2, 9.2));
        painter.drawLine(QPointF(7.2, 9.2), QPointF(10.6, 12.2));
        painter.drawLine(QPointF(10.6, 12.2), QPointF(14.8, 8.0));
    } else if (icon_type == QStringLiteral("mii_avatar")) {
        // Smiling Mii face in circle
        painter.setBrush(fill_alpha(38));
        painter.drawEllipse(QRectF(2.4, 2.4, 13.2, 13.2));
        painter.setBrush(accent_color);
        painter.drawEllipse(QPointF(6.8, 7.4), 0.9, 0.9);
        painter.drawEllipse(QPointF(11.2, 7.4), 0.9, 0.9);
        painter.setBrush(Qt::NoBrush);
        painter.drawArc(QRectF(5.8, 7.8, 6.4, 4.8), 200 * 16, 140 * 16);
    } else if (icon_type == QStringLiteral("joycon")) {
        // Dual vertical Switch Joy-Con halves
        painter.setBrush(fill_alpha(45));
        painter.drawRoundedRect(QRectF(2.5, 2.5, 5.2, 13.0), 2.2, 2.2);
        painter.drawRoundedRect(QRectF(10.3, 2.5, 5.2, 13.0), 2.2, 2.2);
        painter.setBrush(accent_color);
        painter.drawEllipse(QPointF(5.1, 6.2), 1.1, 1.1);
        painter.drawEllipse(QPointF(12.9, 11.4), 1.1, 1.1);
    } else if (icon_type == QStringLiteral("home")) {
        QPainterPath house;
        house.moveTo(9.0, 2.5);
        house.lineTo(15.6, 8.2);
        house.lineTo(13.6, 8.2);
        house.lineTo(13.6, 15.4);
        house.lineTo(4.4, 15.4);
        house.lineTo(4.4, 8.2);
        house.lineTo(2.4, 8.2);
        house.closeSubpath();
        painter.setBrush(fill_alpha(40));
        painter.drawPath(house);
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(QRectF(7.2, 10.6, 3.6, 4.8));
    } else if (icon_type == QStringLiteral("overlay_layers")) {
        // Two overlapping offset overlay windows
        painter.drawRoundedRect(QRectF(2.2, 2.4, 9.6, 8.6), 1.4, 1.4);
        painter.setBrush(fill_alpha(55));
        painter.drawRoundedRect(QRectF(6.2, 6.8, 9.6, 8.6), 1.4, 1.4);
    } else if (icon_type == QStringLiteral("shortcut_arrow")) {
        // Box with launch arrow jumping top-right
        painter.drawLine(QPointF(9.5, 3.0), QPointF(3.0, 3.0));
        painter.drawLine(QPointF(3.0, 3.0), QPointF(3.0, 15.0));
        painter.drawLine(QPointF(3.0, 15.0), QPointF(15.0, 15.0));
        painter.drawLine(QPointF(15.0, 15.0), QPointF(15.0, 8.5));
        painter.drawLine(QPointF(8.2, 9.8), QPointF(15.2, 2.8));
        painter.drawLine(QPointF(11.0, 2.8), QPointF(15.2, 2.8));
        painter.drawLine(QPointF(15.2, 2.8), QPointF(15.2, 7.0));
    } else if (icon_type == QStringLiteral("desktop_screen")) {
        // Desktop monitor on stand
        painter.setBrush(fill_alpha(40));
        painter.drawRoundedRect(QRectF(2.0, 2.6, 14.0, 9.8), 1.4, 1.4);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(9.0, 12.4), QPointF(9.0, 15.4));
        painter.drawLine(QPointF(5.5, 15.4), QPointF(12.5, 15.4));
    } else if (icon_type == QStringLiteral("app_launcher")) {
        // 3x3 application launcher grid dots
        painter.setBrush(accent_color);
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                painter.drawEllipse(QPointF(4.2 + c * 4.8, 4.2 + r * 4.8), 1.25, 1.25);
            }
        }
    } else if (icon_type == QStringLiteral("camera")) {
        painter.setBrush(fill_alpha(40));
        painter.drawRoundedRect(QRectF(2.0, 5.2, 14.0, 10.2), 2.0, 2.0);
        painter.drawRect(QRectF(6.2, 3.0, 5.6, 2.2));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(QPointF(9.0, 10.3), 2.8, 2.8);
    } else if (icon_type == QStringLiteral("translate")) {
        painter.setBrush(fill_alpha(38));
        painter.drawRoundedRect(QRectF(2.0, 2.0, 9.0, 9.0), 1.8, 1.8);
        painter.drawRoundedRect(QRectF(7.0, 7.0, 9.0, 9.0), 1.8, 1.8);
        QFont f = painter.font();
        f.setPixelSize(7);
        f.setBold(true);
        painter.setFont(f);
        painter.drawText(QRect(2, 2, 9, 9), Qt::AlignCenter, QStringLiteral("A"));
        painter.drawText(QRect(7, 7, 9, 9), Qt::AlignCenter, QStringLiteral("文"));
    } else if (icon_type == QStringLiteral("puzzle")) {
        painter.setBrush(fill_alpha(45));
        painter.drawRoundedRect(QRectF(3.5, 4.5, 10.5, 10.5), 1.8, 1.8);
        painter.drawEllipse(QPointF(8.8, 4.2), 2.1, 2.1);
        painter.drawEllipse(QPointF(14.2, 9.8), 2.1, 2.1);
    } else if (icon_type == QStringLiteral("cheats_wand")) {
        // 4-point magic star sparkle (Cheats)
        QPainterPath star;
        star.moveTo(9.0, 2.0);
        star.quadTo(9.0, 9.0, 16.0, 9.0);
        star.quadTo(9.0, 9.0, 9.0, 16.0);
        star.quadTo(9.0, 9.0, 2.0, 9.0);
        star.quadTo(9.0, 9.0, 9.0, 2.0);
        painter.setBrush(fill_alpha(120));
        painter.drawPath(star);
    } else if (icon_type == QStringLiteral("tas_bolt")) {
        QPolygonF poly;
        poly << QPointF(10.2, 2.0) << QPointF(4.2, 9.4) << QPointF(8.8, 9.4)
             << QPointF(7.8, 16.0) << QPointF(13.8, 8.4) << QPointF(9.2, 8.4);
        painter.setBrush(accent_color);
        painter.drawPolygon(poly);
    } else if (icon_type == QStringLiteral("play")) {
        QPolygonF poly;
        poly << QPointF(5.0, 3.0) << QPointF(14.5, 9.0) << QPointF(5.0, 15.0);
        painter.setBrush(accent_color);
        painter.drawPolygon(poly);
    } else if (icon_type == QStringLiteral("record")) {
        painter.drawEllipse(QRectF(2.2, 2.2, 13.6, 13.6));
        painter.setBrush(QColor(239, 68, 68));
        painter.drawEllipse(QRectF(5.4, 5.4, 7.2, 7.2));
    } else if (icon_type == QStringLiteral("rewind_reset")) {
        // Double rewind << with stop bar |
        painter.drawLine(QPointF(3.2, 4.2), QPointF(3.2, 13.8));
        QPolygonF t1, t2;
        t1 << QPointF(9.4, 4.6) << QPointF(4.6, 9.0) << QPointF(9.4, 13.4);
        t2 << QPointF(15.2, 4.6) << QPointF(10.4, 9.0) << QPointF(15.2, 13.4);
        painter.setBrush(fill_alpha(90));
        painter.drawPolygon(t1);
        painter.drawPolygon(t2);
    } else if (icon_type == QStringLiteral("tas_tune")) {
        // Diagonal wrench tool (Configure TAS)
        painter.drawLine(QPointF(4.0, 14.0), QPointF(11.4, 6.6));
        painter.drawArc(QRectF(10.0, 2.2, 5.6, 5.6), 45 * 16, 250 * 16);
        painter.setBrush(accent_color);
        painter.drawEllipse(QPointF(4.2, 13.8), 1.4, 1.4);
    } else if (icon_type == QStringLiteral("terminal_log")) {
        // Console terminal window with >_ prompt (Log Viewer)
        painter.setBrush(fill_alpha(38));
        painter.drawRoundedRect(QRectF(2.0, 2.8, 14.0, 12.4), 1.8, 1.8);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(4.8, 6.8), QPointF(7.6, 9.0));
        painter.drawLine(QPointF(7.6, 9.0), QPointF(4.8, 11.2));
        painter.drawLine(QPointF(9.2, 11.4), QPointF(13.2, 11.4));

    // ==================== MULTIPLAYER MENU ====================
    } else if (icon_type == QStringLiteral("lobby_globe")) {
        painter.setBrush(fill_alpha(32));
        painter.drawEllipse(QRectF(2.2, 2.2, 13.6, 13.6));
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(2.2, 9.0), QPointF(15.8, 9.0));
        painter.drawEllipse(QRectF(5.5, 2.2, 7.0, 13.6));
    } else if (icon_type == QStringLiteral("create_room")) {
        painter.setBrush(fill_alpha(38));
        painter.drawEllipse(QRectF(2.2, 2.2, 13.6, 13.6));
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(9.0, 5.4), QPointF(9.0, 12.6));
        painter.drawLine(QPointF(5.4, 9.0), QPointF(12.6, 9.0));
    } else if (icon_type == QStringLiteral("connect_link")) {
        painter.drawRoundedRect(QRectF(2.5, 6.2, 7.4, 5.6), 2.8, 2.8);
        painter.drawRoundedRect(QRectF(8.1, 6.2, 7.4, 5.6), 2.8, 2.8);
    } else if (icon_type == QStringLiteral("room_members")) {
        // Speech/room bubble with 3 member dots
        QPainterPath bubble;
        bubble.addRoundedRect(QRectF(2.2, 2.6, 13.6, 10.0), 2.5, 2.5);
        painter.setBrush(fill_alpha(40));
        painter.drawPath(bubble);
        painter.drawLine(QPointF(5.5, 12.6), QPointF(4.0, 15.6));
        painter.drawLine(QPointF(4.0, 15.6), QPointF(8.6, 12.6));
        painter.setBrush(accent_color);
        painter.drawEllipse(QPointF(5.8, 7.6), 1.0, 1.0);
        painter.drawEllipse(QPointF(9.0, 7.6), 1.0, 1.0);
        painter.drawEllipse(QPointF(12.2, 7.6), 1.0, 1.0);
    } else if (icon_type == QStringLiteral("leave_room")) {
        // Broken/disconnected link with slash
        painter.drawRoundedRect(QRectF(2.2, 6.4, 6.2, 5.2), 2.4, 2.4);
        painter.drawRoundedRect(QRectF(9.6, 6.4, 6.2, 5.2), 2.4, 2.4);
        painter.drawLine(QPointF(5.0, 14.5), QPointF(13.0, 3.5));

    // ==================== HELP MENU ====================
    } else if (icon_type == QStringLiteral("check_updates")) {
        // Circular badge with upward update arrow
        painter.setBrush(fill_alpha(38));
        painter.drawEllipse(QRectF(2.2, 2.2, 13.6, 13.6));
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(9.0, 12.6), QPointF(9.0, 5.4));
        painter.drawLine(QPointF(6.2, 8.2), QPointF(9.0, 5.4));
        painter.drawLine(QPointF(11.8, 8.2), QPointF(9.0, 5.4));
    } else if (icon_type == QStringLiteral("guide_book")) {
        // Open handbook
        painter.drawLine(QPointF(9.0, 3.8), QPointF(9.0, 14.8));
        painter.drawArc(QRectF(2.4, 2.6, 6.6, 3.2), 0, 180 * 16);
        painter.drawArc(QRectF(9.0, 2.6, 6.6, 3.2), 0, 180 * 16);
        painter.drawLine(QPointF(2.4, 4.2), QPointF(2.4, 14.2));
        painter.drawLine(QPointF(15.6, 4.2), QPointF(15.6, 14.2));
        painter.drawArc(QRectF(2.4, 12.8, 6.6, 3.2), 0, 180 * 16);
        painter.drawArc(QRectF(9.0, 12.8, 6.6, 3.2), 0, 180 * 16);
    } else if (icon_type == QStringLiteral("faq_question")) {
        painter.setBrush(fill_alpha(35));
        painter.drawEllipse(QRectF(2.2, 2.2, 13.6, 13.6));
        QFont f = painter.font();
        f.setPixelSize(11);
        f.setBold(true);
        painter.setFont(f);
        painter.drawText(QRect(0, 0, 18, 18), Qt::AlignCenter, QStringLiteral("?"));
    } else if (icon_type == QStringLiteral("mods_web")) {
        // Cube with outward web spark
        painter.setBrush(fill_alpha(40));
        painter.drawRoundedRect(QRectF(2.6, 6.2, 9.2, 9.2), 1.6, 1.6);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(9.4, 8.6), QPointF(15.4, 2.6));
        painter.drawLine(QPointF(11.6, 2.6), QPointF(15.4, 2.6));
        painter.drawLine(QPointF(15.4, 2.6), QPointF(15.4, 6.4));
    } else if (icon_type == QStringLiteral("dependencies_cubes")) {
        // Stacked library layers / diamond blocks
        QPainterPath top;
        top.moveTo(9.0, 2.2);
        top.lineTo(15.4, 5.6);
        top.lineTo(9.0, 9.0);
        top.lineTo(2.6, 5.6);
        top.closeSubpath();
        painter.setBrush(fill_alpha(55));
        painter.drawPath(top);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(2.6, 9.2), QPointF(9.0, 12.6));
        painter.drawLine(QPointF(9.0, 12.6), QPointF(15.4, 9.2));
        painter.drawLine(QPointF(2.6, 12.4), QPointF(9.0, 15.8));
        painter.drawLine(QPointF(9.0, 15.8), QPointF(15.4, 12.4));
    } else if (icon_type == QStringLiteral("about_info")) {
        painter.setBrush(fill_alpha(35));
        painter.drawEllipse(QRectF(2.2, 2.2, 13.6, 13.6));
        QFont f = painter.font();
        f.setPixelSize(11);
        f.setBold(true);
        painter.setFont(f);
        painter.drawText(QRect(0, 0, 18, 18), Qt::AlignCenter, QStringLiteral("i"));
    } else {
        // Fallback star (should never be hit - audited to 0 fallbacks)
        painter.drawEllipse(QRectF(4.0, 4.0, 10.0, 10.0));
    }

    return QIcon(pixmap);
}

} // namespace MainWindowInternal

void MainWindow::SetupMenuIcons() {
    QFont menu_font = ui->menubar->font();
    menu_font.setBold(true);
    ui->menubar->setFont(menu_font);

    auto clean_action_text = [](QAction* act) {
        if (!act) return;
        QString text = act->text();
        static const QRegularExpression emoji_re(QStringLiteral(R"(^[\p{So}\p{Sk}\x{FE0E}\x{FE0F}\x{200D}\s]+)"), QRegularExpression::UseUnicodePropertiesOption);
        text.remove(emoji_re);
        act->setText(text.trimmed());
    };

    auto make_checked_icon = [&](const QString& icon_type, const QColor& color, bool checked) -> QIcon {
        const QIcon base = CreateVectorMenuIcon(icon_type, color);
        if (!checked) {
            return base;
        }
        const qreal dpr = QApplication::primaryScreen() ? QApplication::primaryScreen()->devicePixelRatio() : 1.0;
        QPixmap pm = base.pixmap(QSize(18, 18), dpr);
        if (pm.isNull()) {
            return base;
        }
        const auto pal = StormTheme::GetThemePalette();
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setBrush(QColor(pal.accent));
        p.setPen(QPen(QColor(pal.surface), 1.2));
        p.drawEllipse(QRectF(11.5, 11.5, 6.0, 6.0));
        return QIcon(pm);
    };

    auto apply_action = [&](QAction* act, const QString& icon_type, const QColor& color) {
        if (!act) return;
        clean_action_text(act);
        if (act->isCheckable()) {
            act->setProperty("_stormIconType", icon_type);
            act->setProperty("_stormIconColor", color.name());
            act->setIcon(make_checked_icon(icon_type, color, act->isChecked()));
            if (!act->property("_stormCheckBadgeBound").toBool()) {
                act->setProperty("_stormCheckBadgeBound", true);
                connect(act, &QAction::toggled, this, [act, make_checked_icon](bool checked) {
                    const QString itype = act->property("_stormIconType").toString();
                    const QColor icol(act->property("_stormIconColor").toString());
                    act->setIcon(make_checked_icon(itype, icol.isValid() ? icol : QColor(QStringLiteral("#38BDF8")), checked));
                });
            }
        } else {
            act->setIcon(CreateVectorMenuIcon(icon_type, color));
        }
    };

    auto apply_menu = [&](QMenu* menu, const QString& icon_type, const QColor& color) {
        if (!menu) return;
        clean_action_text(menu->menuAction());
        menu->menuAction()->setIcon(CreateVectorMenuIcon(icon_type, color));
    };

    // Color definitions (vibrant standalone palette matching Screenshot 1)
    const QColor col_yellow(255, 193, 7);
    const QColor col_amber(255, 167, 38);
    const QColor col_blue(66, 165, 245);
    const QColor col_cyan(0, 229, 255);
    const QColor col_teal(38, 198, 218);
    const QColor col_green(102, 187, 106);
    const QColor col_lime(156, 204, 101);
    const QColor col_red(239, 83, 80);
    const QColor col_pink(236, 64, 122);
    const QColor col_purple(171, 71, 188);
    const QColor col_indigo(92, 107, 192);
    const QColor col_grey(176, 190, 197);

    // File Menu
    if (!quick_save_action) {
        ui->menu_File->insertSeparator(ui->action_Load_Amiibo);

        quick_save_action = new QAction(StormLang(
            QStringLiteral("Быстрое сохранение (Слот 1) (эксперимент.)"),
            QStringLiteral("Quick Save (Slot 1) (experimental)"),
            QStringLiteral("Schnellspeichern (Slot 1) (experimentell)"),
            QStringLiteral("Sauvegarde rapide (Emplacement 1) (expérimental)"),
            QStringLiteral("快速保存 (槽位 1) (实验性)"),
            QStringLiteral("クイックセーブ (スロット 1) (実験的)")
        ), this);
        connect(quick_save_action, &QAction::triggered, this, &MainWindow::OnQuickSave);
        ui->menu_File->insertAction(ui->action_Load_Amiibo, quick_save_action);

        quick_load_action = new QAction(StormLang(
            QStringLiteral("Быстрая загрузка (Слот 1) (эксперимент.)"),
            QStringLiteral("Quick Load (Slot 1) (experimental)"),
            QStringLiteral("Schnellladen (Slot 1) (experimentell)"),
            QStringLiteral("Chargement rapide (Emplacement 1) (expérimental)"),
            QStringLiteral("快速读取 (槽位 1) (实验性)"),
            QStringLiteral("クイックロード (スロット 1) (実験的)")
        ), this);
        connect(quick_load_action, &QAction::triggered, this, &MainWindow::OnQuickLoad);
        ui->menu_File->insertAction(ui->action_Load_Amiibo, quick_load_action);

        save_state_slots_menu = new QMenu(StormLang(
            QStringLiteral("Сохранить состояние в слот (эксперимент.)"),
            QStringLiteral("Save State to Slot (experimental)"),
            QStringLiteral("Status in Slot speichern (experimentell)"),
            QStringLiteral("Sauvegarder l'état dans l'emplacement (expérimental)"),
            QStringLiteral("保存状态到槽位 (实验性)"),
            QStringLiteral("スロットにステートを保存 (実験的)")
        ), ui->menu_File);
        ui->menu_File->insertMenu(ui->action_Load_Amiibo, save_state_slots_menu);

        load_state_slots_menu = new QMenu(StormLang(
            QStringLiteral("Загрузить состояние из слота (эксперимент.)"),
            QStringLiteral("Load State from Slot (experimental)"),
            QStringLiteral("Status aus Slot laden (experimentell)"),
            QStringLiteral("Charger l'état depuis l'emplacement (expérimental)"),
            QStringLiteral("从槽位读取状态 (实验性)"),
            QStringLiteral("スロットからステートをロード (実験的)")
        ), ui->menu_File);
        ui->menu_File->insertMenu(ui->action_Load_Amiibo, load_state_slots_menu);

        for (int i = 0; i < 10; ++i) {
            const int slot_num = i + 1;
            save_slot_actions[i] = save_state_slots_menu->addAction(
                tr("Слот %1").arg(slot_num), this, [this, slot_num]() {
                    OnSaveStateSlot(slot_num);
                });
            save_slot_actions[i]->setIcon(
                CreateVectorMenuIcon(QStringLiteral("save_slot_%1").arg(slot_num), col_teal));
            load_slot_actions[i] = load_state_slots_menu->addAction(
                tr("Слот %1").arg(slot_num), this, [this, slot_num]() {
                    OnLoadStateSlot(slot_num);
                });
            load_slot_actions[i]->setIcon(
                CreateVectorMenuIcon(QStringLiteral("load_slot_%1").arg(slot_num), col_blue));
        }
        save_state_slots_menu->addSeparator();
        load_state_slots_menu->addSeparator();
        QAction* save_sub_mgr = save_state_slots_menu->addAction(
            StormLang(QStringLiteral("Менеджер быстрых сохранений..."),
                      QStringLiteral("Save State Manager..."),
                      QStringLiteral("Schnellspeicher-Manager..."),
                      QStringLiteral("Gestionnaire de sauvegardes rapides..."),
                      QStringLiteral("快速保存管理器..."),
                      QStringLiteral("クイックセーブマネージャー...")),
            this, &MainWindow::OnSaveStateManager);
        save_sub_mgr->setIcon(CreateVectorMenuIcon(QStringLiteral("save_manager"), col_amber));
        QAction* load_sub_mgr = load_state_slots_menu->addAction(
            StormLang(QStringLiteral("Менеджер быстрых сохранений..."),
                      QStringLiteral("Save State Manager..."),
                      QStringLiteral("Schnellspeicher-Manager..."),
                      QStringLiteral("Gestionnaire de sauvegardes rapides..."),
                      QStringLiteral("快速保存管理器..."),
                      QStringLiteral("クイックセーブマネージャー...")),
            this, &MainWindow::OnSaveStateManager);
        load_sub_mgr->setIcon(CreateVectorMenuIcon(QStringLiteral("save_manager"), col_amber));

        connect(save_state_slots_menu, &QMenu::aboutToShow, this, &MainWindow::RefreshSaveStateMenus);
        connect(load_state_slots_menu, &QMenu::aboutToShow, this, &MainWindow::RefreshSaveStateMenus);

        save_state_manager_action = new QAction(StormLang(
            QStringLiteral("Менеджер быстрых сохранений..."),
            QStringLiteral("Save State Manager..."),
            QStringLiteral("Schnellspeicher-Manager..."),
            QStringLiteral("Gestionnaire de sauvegardes rapides..."),
            QStringLiteral("快速保存管理器..."),
            QStringLiteral("クイックセーブマネージャー...")
        ), this);
        save_state_manager_action->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+M")));
        connect(save_state_manager_action, &QAction::triggered, this, &MainWindow::OnSaveStateManager);
        ui->menu_File->insertAction(ui->action_Load_Amiibo, save_state_manager_action);

        ui->menu_File->insertSeparator(ui->action_Load_Amiibo);
        RefreshSaveStateMenus();
    }

    apply_action(ui->action_Install_File_NAND, QStringLiteral("nand_install"), col_blue);
    apply_action(ui->action_Load_File, QStringLiteral("load_file"), col_yellow);
    apply_action(ui->action_Load_Folder, QStringLiteral("load_folder"), col_yellow);
    apply_menu(ui->menu_recent_files, QStringLiteral("clock"), col_teal);
    apply_action(quick_save_action, QStringLiteral("quick_save"), col_green);
    apply_action(quick_load_action, QStringLiteral("quick_load"), col_cyan);
    apply_menu(save_state_slots_menu, QStringLiteral("save_slots"), col_teal);
    apply_menu(load_state_slots_menu, QStringLiteral("load_slots"), col_blue);
    apply_action(save_state_manager_action, QStringLiteral("save_manager"), col_amber);
    apply_action(ui->action_Load_Amiibo, QStringLiteral("amiibo"), col_amber);
    apply_action(ui->action_Amiibo_Online_Database, QStringLiteral("amiibo_db"), col_cyan);
    apply_menu(ui->menuOpen_Eden_Folders, QStringLiteral("open_folders"), col_yellow);
    apply_action(ui->action_Root_Data_Folder, QStringLiteral("folder_root"), col_yellow);
    apply_action(ui->action_NAND_Folder, QStringLiteral("folder_nand"), col_blue);
    apply_action(ui->action_SDMC_Folder, QStringLiteral("sd_card"), col_amber);
    apply_action(ui->action_Mod_Folder, QStringLiteral("folder_mods"), col_purple);
    apply_action(ui->action_Log_Folder, QStringLiteral("folder_logs"), col_grey);
    apply_action(ui->action_Exit, QStringLiteral("exit"), col_red);

    // Emulation Menu
    apply_action(ui->action_Pause, QStringLiteral("pause"), col_amber);
    apply_action(ui->action_Stop, QStringLiteral("stop"), col_red);
    apply_action(ui->action_Restart, QStringLiteral("restart"), col_cyan);
    apply_action(ui->action_Configure, QStringLiteral("gear"), col_yellow);
    apply_action(ui->action_Configure_Current_Game, QStringLiteral("game_settings"), col_green);

    // View Menu
    apply_action(ui->action_Fullscreen, QStringLiteral("fullscreen"), col_indigo);
    apply_action(ui->action_Single_Window_Mode, QStringLiteral("single_window"), col_blue);
    apply_menu(ui->menu_Reset_Window_Size, QStringLiteral("window_resize"), col_blue);
    apply_action(ui->action_Reset_Window_Size_720, QStringLiteral("res_720"), col_blue);
    apply_action(ui->action_Reset_Window_Size_900, QStringLiteral("res_900"), col_indigo);
    apply_action(ui->action_Reset_Window_Size_1080, QStringLiteral("res_1080"), col_purple);
    apply_menu(ui->menu_View_Debugging, QStringLiteral("bug_debug"), col_amber);
    apply_menu(ui->menu_Game_List_Mode, QStringLiteral("layout_mode"), col_indigo);
    apply_action(ui->action_Tree_View, QStringLiteral("tree_view"), col_blue);
    apply_action(ui->action_Grid_View, QStringLiteral("grid_view"), col_indigo);
    apply_action(ui->action_Carousel_View, QStringLiteral("carousel"), col_pink);
    if (ui->action_Carousel_View) {
        ui->action_Carousel_View->setVisible(false);
    }

    apply_menu(ui->menuGame_Icon_Size, QStringLiteral("icon_size"), col_cyan);

    apply_action(ui->action_Show_Filter_Bar, QStringLiteral("search"), col_cyan);

    apply_action(ui->action_Show_Status_Bar, QStringLiteral("status_bar"), col_lime);

    apply_action(ui->action_Show_Performance_Overlay, QStringLiteral("perf_gauge"), col_amber);

    apply_action(ui->action_Nand_Manager, QStringLiteral("nand_manager"), col_cyan);
    apply_action(ui->action_Show_Game_Name, QStringLiteral("title_label"), col_teal);

    // Tools Menu
    apply_menu(ui->menuInstall_Keys, QStringLiteral("key"), col_cyan);
    apply_action(ui->action_Install_Keys_Online, QStringLiteral("key_cloud"), col_cyan);
    apply_action(ui->action_Install_Keys_From_ZIP, QStringLiteral("key_zip"), col_blue);
    apply_action(ui->action_Install_Keys, QStringLiteral("key_file"), col_amber);
    apply_menu(ui->menuInstall_Firmware, QStringLiteral("firmware_chip"), col_purple);
    apply_action(ui->action_Firmware_Online, QStringLiteral("firmware_cloud"), col_cyan);
    apply_action(ui->action_Firmware_From_Folder, QStringLiteral("firmware_folder"), col_yellow);
    apply_action(ui->action_Firmware_From_ZIP, QStringLiteral("firmware_zip"), col_blue);
    apply_action(ui->action_Verify_installed_contents, QStringLiteral("verify_shield"), col_green);
    apply_action(ui->action_Data_Manager, QStringLiteral("data_storage"), col_teal);
    apply_menu(ui->menu_cabinet_applet, QStringLiteral("amiibo_cabinet"), col_cyan);
    apply_action(ui->action_Launch_Cabinet_Nickname_Owner, QStringLiteral("pencil"), col_cyan);
    apply_action(ui->action_Launch_Cabinet_Eraser, QStringLiteral("eraser"), col_red);
    apply_action(ui->action_Launch_Cabinet_Restorer, QStringLiteral("restore_undo"), col_green);
    apply_action(ui->action_Launch_Cabinet_Formatter, QStringLiteral("format_wipe"), col_amber);
    apply_menu(ui->menu_Applets, QStringLiteral("applets"), col_purple);
    apply_action(ui->action_Launch_PhotoViewer, QStringLiteral("photo"), col_purple);
    apply_action(ui->action_Launch_MiiEdit, QStringLiteral("mii_avatar"), col_indigo);
    apply_action(ui->action_Launch_Controller, QStringLiteral("joycon"), col_green);
    apply_action(ui->action_Launch_QLaunch, QStringLiteral("home"), col_teal);
    apply_action(ui->action_Enable_Overlay_Applet, QStringLiteral("overlay_layers"), col_cyan);
    apply_menu(ui->menu_Create_Shortcuts, QStringLiteral("shortcut_arrow"), col_blue);
    apply_action(ui->action_Desktop, QStringLiteral("desktop_screen"), col_blue);
    apply_action(ui->action_Application_Menu, QStringLiteral("app_launcher"), col_indigo);
    apply_action(ui->action_Capture_Screenshot, QStringLiteral("camera"), col_pink);
    apply_action(ui->action_Translate_Screen, QStringLiteral("translate"), col_cyan);
    apply_action(ui->action_Mod_Manager, QStringLiteral("puzzle"), col_purple);
    apply_action(ui->action_Cheats, QStringLiteral("cheats_wand"), col_cyan);
    apply_menu(ui->menuTAS, QStringLiteral("tas_bolt"), col_lime);
    apply_action(ui->action_TAS_Start, QStringLiteral("play"), col_green);
    apply_action(ui->action_TAS_Record, QStringLiteral("record"), col_red);
    apply_action(ui->action_TAS_Reset, QStringLiteral("rewind_reset"), col_amber);
    apply_action(ui->action_Configure_Tas, QStringLiteral("tas_tune"), col_grey);

        // Ensure Carousel view is hidden from View menu per Issue 6 (only Tree and Grid allowed)
    if (ui->action_Carousel_View) {
        ui->action_Carousel_View->setVisible(false);
    }

    // Direct access to key tools in Инструменты (menu_Tools) per Issue 6:
    if (!storm_games_world_action) {
        storm_games_world_action = new QAction(StormLang(
            QStringLiteral("STORM GAMES WORLD (Каталог игр)..."),
            QStringLiteral("STORM GAMES WORLD (Game Catalog)..."),
            QStringLiteral("STORM GAMES WORLD (Spielekatalog)..."),
            QStringLiteral("STORM GAMES WORLD (Catalogue de jeux)..."),
            QStringLiteral("STORM GAMES WORLD (游戏目录)..."),
            QStringLiteral("STORM GAMES WORLD (ゲームカタログ)...")
        ), this);
        storm_games_world_action->setShortcut(QKeySequence(QStringLiteral("Ctrl+G")));
    }

    if (!user_profiles_action) {
        user_profiles_action = new QAction(StormLang(
            QStringLiteral("Менеджер профилей пользователей..."),
            QStringLiteral("User Profiles Manager..."),
            QStringLiteral("Benutzerprofil-Manager..."),
            QStringLiteral("Gestionnaire de profils utilisateur..."),
            QStringLiteral("用户配置文件管理器..."),
            QStringLiteral("ユーザープロファイルマネージャー...")
        ), this);
        user_profiles_action->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+U")));
        connect(user_profiles_action, &QAction::triggered, this, [this]() {
            if (emulation_running) {
                return;
            }
            QDialog dlg(this);
            dlg.setWindowTitle(StormLang(QStringLiteral("Менеджер профилей пользователей"), QStringLiteral("User Profiles Manager")));
            auto* lay = new QVBoxLayout(&dlg);
            auto* pm = new ConfigureProfileManager(*QtCommon::system, &dlg);
            auto* bbox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
            connect(bbox, &QDialogButtonBox::accepted, &dlg, [&dlg, pm] {
                pm->ApplyConfiguration();
                dlg.accept();
            });
            connect(bbox, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
            lay->addWidget(pm);
            lay->addWidget(bbox);
            dlg.resize(640, 480);
            if (dlg.exec() == QDialog::Accepted) {
                OnSaveConfig();
            }
        });
    }

    if (!settings_profiles_action) {
        settings_profiles_action = new QAction(StormLang(
            QStringLiteral("Профили настроек..."),
            QStringLiteral("Settings Profiles..."),
            QStringLiteral("Einstellungen-Profile..."),
            QStringLiteral("Profils des paramètres..."),
            QStringLiteral("设置配置文件..."),
            QStringLiteral("設定プロファイル...")
        ), this);
        settings_profiles_action->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+P")));
        connect(settings_profiles_action, &QAction::triggered, this, &MainWindow::OnOpenSettingsProfiles);
    }

    if (!auto_opt_action) {
        auto_opt_action = new QAction(StormLang(
            QStringLiteral("Авто-настройка и оптимизация (STORM GameFix)..."),
            QStringLiteral("Auto-Optimization and Fixes (STORM GameFix)..."),
            QStringLiteral("Auto-Optimierung und Fixes (STORM GameFix)..."),
            QStringLiteral("Auto-optimisation et correctifs (STORM GameFix)..."),
            QStringLiteral("自动设置与优化 (STORM GameFix)..."),
            QStringLiteral("自動設定と最適化 (STORM GameFix)...")
        ), this);
        auto_opt_action->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+F")));
        connect(auto_opt_action, &QAction::triggered, this, [this]() {
            const bool powered_on = QtCommon::system && QtCommon::system->IsPoweredOn();
            const u64 target_tid = powered_on ? QtCommon::system->GetApplicationProcessProgramID()
                                              : m_current_addons_title_id;
            const QString target_path = powered_on ? current_game_path
                                                   : QString::fromStdString(m_current_addons_game_path);
            ShowGameFixDialog(target_tid, target_path, true /* force_show */);
        });
    }

    if (!clear_shader_cache_action) {
        clear_shader_cache_action = new QAction(StormLang(
            QStringLiteral("Очистить кэш шейдеров..."),
            QStringLiteral("Clear Shader Cache..."),
            QStringLiteral("Shader-Cache leeren..."),
            QStringLiteral("Effacer le cache de shaders..."),
            QStringLiteral("清除着色器缓存..."),
            QStringLiteral("シェーダーキャッシュをクリア...")
        ), this);
        connect(clear_shader_cache_action, &QAction::triggered, this, [this]() {
            if (emulation_running) {
                return;
            }
            QMessageBox ask_box(this);
            ask_box.setWindowTitle(StormLang(
                QStringLiteral("Очистка кэша шейдеров"),
                QStringLiteral("Clear Shader Cache"),
                QStringLiteral("Shader-Cache leeren"),
                QStringLiteral("Effacer le cache de shaders"),
                QStringLiteral("清除着色器缓存"),
                QStringLiteral("シェーダーキャッシュをクリア")));
            ask_box.setText(StormLang(
                QStringLiteral("<b>Вы уверены, что хотите очистить кэш шейдеров?</b><br><br>Скомпилированные пайплайны шейдеров будут удалены и созданы заново при следующем запуске игр."),
                QStringLiteral("<b>Are you sure you want to clear the shader cache?</b><br><br>Compiled shader pipelines will be deleted and recreated on next launch.")));
            ask_box.setIcon(QMessageBox::Question);
            auto* ok_btn = ask_box.addButton(StormLang(QStringLiteral("Очистить"), QStringLiteral("Clear")), QMessageBox::AcceptRole);
            auto* cancel_btn = ask_box.addButton(StormCancelText(), QMessageBox::RejectRole);
            ok_btn->setMinimumWidth(124);
            ok_btn->setStyleSheet(QStringLiteral("padding-left: 24px; padding-right: 24px; min-width: 100px;"));
            if (cancel_btn) {
                cancel_btn->setMinimumWidth(108);
            }
            ask_box.exec();
            if (ask_box.clickedButton() == ok_btn) {
                const auto shader_cache_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::ShaderDir);
                std::error_code ec;
                if (std::filesystem::exists(shader_cache_dir)) {
                    for (const auto& entry : std::filesystem::directory_iterator(shader_cache_dir, ec)) {
                        std::filesystem::remove_all(entry.path(), ec);
                    }
                }
                statusBar()->showMessage(StormLang(
                    QStringLiteral("Кэш шейдеров успешно очищен"),
                    QStringLiteral("Shader cache cleared successfully")), 4000);
            }
        });
    }

    if (!storm_save_sync_action) {
        storm_save_sync_action = new QAction(StormLang(
            QStringLiteral("Синхронизация сохранений (STORM SAVE SYNC)..."),
            QStringLiteral("Save Synchronization (STORM SAVE SYNC)..."),
            QStringLiteral("Spielstand-Synchronisierung (STORM SAVE SYNC)..."),
            QStringLiteral("Synchronisation des sauvegardes (STORM SAVE SYNC)..."),
            QStringLiteral("存档同步 (STORM SAVE SYNC)..."),
            QStringLiteral("セーブデータ同期 (STORM SAVE SYNC)...")
        ), this);
        storm_save_sync_action->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+S")));
    }

    if (!log_viewer_action) {
        log_viewer_action = new QAction(StormLang(
            QStringLiteral("Журнал работы..."),
            QStringLiteral("Log Viewer..."),
            QStringLiteral("Ereignisprotokoll..."),
            QStringLiteral("Journal des opérations..."),
            QStringLiteral("运行日志..."),
            QStringLiteral("動作ログ...")
        ), this);
        log_viewer_action->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+L")));
    }

    if (!post_processing_action) {
        post_processing_action = new QAction(tr("Post-Processing Effects..."), this);
        post_processing_action->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+E")));
        post_processing_action->setShortcutContext(Qt::ApplicationShortcut);
        post_processing_action->setToolTip(
            tr("Open the real-time single-pass post-processing manager with 5 presets and 12 stackable effects."));
    }

    if (!flush_memory_action) {
        flush_memory_action = new QAction(tr("Flush Memory Caches"), this);
        flush_memory_action->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+M")));
        flush_memory_action->setShortcutContext(Qt::ApplicationShortcut);
        flush_memory_action->setToolTip(
            tr("Requests immediate VRAM, texture cache, and buffer cache cleanup at the end of the current frame."));
    }

    // Apply icons
    apply_action(storm_games_world_action, QStringLiteral("store_download"), col_green);
    apply_action(ui->action_Install_File_NAND, QStringLiteral("nand_install"), col_blue);
    apply_action(user_profiles_action, QStringLiteral("user_profiles"), col_amber);
    apply_action(settings_profiles_action, QStringLiteral("sliders"), col_cyan);
    apply_action(auto_opt_action, QStringLiteral("shield_bolt"), col_cyan);
    apply_action(clear_shader_cache_action, QStringLiteral("clear_shaders"), col_red);
    apply_action(flush_memory_action, QStringLiteral("clear_shaders"), col_amber);
    apply_action(post_processing_action, QStringLiteral("sliders"), col_purple);
    apply_action(storm_save_sync_action, QStringLiteral("cloud_sync"), col_cyan);
    apply_action(log_viewer_action, QStringLiteral("terminal_log"), col_blue);
    apply_action(ui->action_Configure, QStringLiteral("gear"), col_yellow);

    // Re-populate menu_Tools in clean, non-duplicated logical groups with all restored tools
    ui->menu_Tools->clear();
    // Group 1: Ecosystem and Sync
    ui->menu_Tools->addAction(storm_games_world_action);
    ui->menu_Tools->addAction(storm_save_sync_action);
    ui->menu_Tools->addSeparator();

    // Group 2: User Profiles and Cache
    ui->menu_Tools->addAction(user_profiles_action);
    ui->menu_Tools->addAction(clear_shader_cache_action);
    ui->menu_Tools->addAction(flush_memory_action);
    ui->menu_Tools->addSeparator();

    // Group 3: Firmware, Keys and NAND Storage
    ui->menu_Tools->addMenu(ui->menuInstall_Keys);
    ui->menu_Tools->addMenu(ui->menuInstall_Firmware);
    ui->menu_Tools->addAction(ui->action_Verify_installed_contents);
    ui->menu_Tools->addAction(ui->action_Nand_Manager);
    ui->menu_Tools->addAction(ui->action_Data_Manager);
    ui->menu_Tools->addSeparator();

    // Group 4: Media, Mods, Cheats and Applets
    ui->menu_Tools->addAction(ui->action_Capture_Screenshot);
    ui->menu_Tools->addAction(ui->action_Translate_Screen);
    ui->menu_Tools->addAction(post_processing_action);
    ui->menu_Tools->addAction(ui->action_Mod_Manager);
    ui->menu_Tools->addAction(ui->action_Cheats);
    ui->menu_Tools->addMenu(ui->menu_cabinet_applet);
    ui->menu_Tools->addMenu(ui->menu_Applets);
    ui->menu_Tools->addMenu(ui->menuTAS);
    ui->menu_Tools->addSeparator();

    // Group 5: Shortcuts & Diagnostics
    ui->menu_Tools->addMenu(ui->menu_Create_Shortcuts);
    ui->menu_Tools->addAction(log_viewer_action);

    if (ui->menu_Emulation) {
        if (!ui->menu_Emulation->actions().contains(settings_profiles_action)) {
            ui->menu_Emulation->addAction(settings_profiles_action);
        }
        if (!ui->menu_Emulation->actions().contains(auto_opt_action)) {
            ui->menu_Emulation->addAction(auto_opt_action);
        }
    }
    // Multiplayer Menu
    apply_action(ui->action_View_Lobby, QStringLiteral("lobby_globe"), col_cyan);
    apply_action(ui->action_Start_Room, QStringLiteral("create_room"), col_green);
    apply_action(ui->action_Connect_To_Room, QStringLiteral("connect_link"), col_blue);
    apply_action(ui->action_Show_Room, QStringLiteral("room_members"), col_indigo);
    apply_action(ui->action_Leave_Room, QStringLiteral("leave_room"), col_red);

    // Help Menu
    apply_action(ui->action_Check_Updates, QStringLiteral("check_updates"), col_green);
    apply_action(ui->action_Open_Quickstart_Guide, QStringLiteral("guide_book"), col_blue);
    apply_action(ui->action_Open_FAQ, QStringLiteral("faq_question"), col_amber);
    apply_action(ui->action_Open_Mods_Page, QStringLiteral("mods_web"), col_purple);
    apply_action(ui->action_Eden_Dependencies, QStringLiteral("dependencies_cubes"), col_teal);
    apply_action(ui->action_About, QStringLiteral("about_info"), col_cyan);
}

void MainWindow::OnOpenPostProcessingDialog() {
    if (m_post_processing_dialog) {
        m_post_processing_dialog->show();
        m_post_processing_dialog->raise();
        m_post_processing_dialog->activateWindow();
        return;
    }
    m_post_processing_dialog = new PostProcessingDialog(this, false);
    m_post_processing_dialog->setAttribute(Qt::WA_DeleteOnClose, true);
    connect(m_post_processing_dialog, &QObject::destroyed, this,
            [this]() { m_post_processing_dialog = nullptr; });
    m_post_processing_dialog->show();
}

void MainWindow::OnFlushMemoryCaches() {
    if (!emulation_running || !QtCommon::system || !QtCommon::system->IsPoweredOn()) {
        return;
    }
    QtCommon::system->GPU().Renderer().RequestMemoryFlush();
    if (statusBar()) {
        statusBar()->showMessage(tr("Memory flush requested."), 3000);
    }
}

