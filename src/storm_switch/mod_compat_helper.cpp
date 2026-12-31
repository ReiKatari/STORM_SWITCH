// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/mod_compat_helper.h"

#include <filesystem>

#include <QLayout>
#include <QMessageBox>
#include <QPushButton>
#include <QString>
#include <QWidget>

#include "common/fs/path_util.h"
#include "frontend_common/mod_compat_guard.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/mod_manager_dialog.h"

namespace ModCompatHelper {

int AnnotateModCompatibility(u64 title_id, const QString& game_version,
                             std::vector<ModEntryInfo>& mods) {
    Q_UNUSED(title_id);
    int mismatches = 0;
    const std::string ver_utf8 = game_version.toStdString();
    for (auto& m : mods) {
        if (!m.enabled || m.path.isEmpty()) {
            continue;
        }
        const auto dir = std::filesystem::path(Common::FS::ToU8String(m.path.toUtf8().toStdString()));
        const auto rep = FrontendCommon::CheckModCompatibility(dir, ver_utf8);
        if (rep.status == FrontendCommon::ModCompatStatus::VersionMismatch ||
            rep.status == FrontendCommon::ModCompatStatus::BuildIdMismatch) {
            ++mismatches;
            const QString warn = QString::fromStdString(rep.warning_text);
            if (m.conflict_warning.startsWith(QLatin1String("Нет")) ||
                m.conflict_warning.startsWith(QLatin1String("No"))) {
                m.conflict_warning = warn;
            } else {
                m.conflict_warning += QStringLiteral(" | ") + warn;
            }
        }
    }
    return mismatches;
}

void AttachRollbackButtons(QWidget* parent, QLayout* toolbar_layout, u64 title_id,
                           std::function<void()> on_restored) {
    if (!parent || !toolbar_layout || title_id == 0) {
        return;
    }
    auto* btn_snap = new QPushButton(
        StormLang(QStringLiteral("Точка отката"), QStringLiteral("Save Rollback")), parent);
    btn_snap->setCursor(Qt::PointingHandCursor);
    QObject::connect(btn_snap, &QPushButton::clicked, parent, [parent, title_id] {
        std::filesystem::path saved;
        const bool ok = FrontendCommon::CreateRollbackSnapshot(title_id, "manual", &saved);
        QMessageBox::information(
            parent, StormLang(QStringLiteral("Точка отката"), QStringLiteral("Rollback Point")),
            ok ? StormLang(QStringLiteral("Снимок модов и сохранений создан."),
                           QStringLiteral("Mod and save rollback snapshot created."))
               : StormLang(QStringLiteral("Не удалось создать снимок."),
                           QStringLiteral("Failed to create snapshot.")));
    });
    toolbar_layout->addWidget(btn_snap);

    auto* btn_restore = new QPushButton(
        StormLang(QStringLiteral("Откат в 1 клик"), QStringLiteral("1-Click Rollback")), parent);
    btn_restore->setCursor(Qt::PointingHandCursor);
    QObject::connect(btn_restore, &QPushButton::clicked, parent, [parent, title_id, on_restored] {
        const auto snaps = FrontendCommon::ListRollbackSnapshots(title_id);
        if (snaps.empty()) {
            QMessageBox::information(
                parent, StormLang(QStringLiteral("Откат"), QStringLiteral("Rollback")),
                StormLang(QStringLiteral("Точки отката для этой игры еще не созданы."),
                          QStringLiteral("No rollback snapshots found for this title.")));
            return;
        }
        const bool ok = FrontendCommon::RestoreRollbackSnapshot(title_id, snaps.front().path);
        if (ok && on_restored) {
            on_restored();
        }
        QMessageBox::information(
            parent, StormLang(QStringLiteral("Откат"), QStringLiteral("Rollback")),
            ok ? StormLang(QStringLiteral("Состояние модов и сохранений восстановлено."),
                           QStringLiteral("Mods and saves restored from latest snapshot."))
               : StormLang(QStringLiteral("Ошибка восстановления снимка."),
                           QStringLiteral("Failed to restore rollback snapshot.")));
    });
    toolbar_layout->addWidget(btn_restore);
}

} // namespace ModCompatHelper
