// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/sync_v2_helper.h"

#include <QCheckBox>
#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>

#include "core/sync_engine_v2.h"
#include "storm_switch/common/storm_lang.h"

namespace SyncV2Helper {
namespace {

QPixmap RenderQrPixmap(const Core::QrMatrix& m, int scale = 6) {
    if (m.size <= 0) return {};
    const int pad = 2;
    const int dim = (m.size + pad * 2) * scale;
    QPixmap px(dim, dim);
    px.fill(Qt::white);
    QPainter p(&px);
    p.setBrush(Qt::black);
    p.setPen(Qt::NoPen);
    for (int y = 0; y < m.size; ++y) {
        for (int x = 0; x < m.size; ++x) {
            if (m.modules[static_cast<size_t>(y * m.size + x)] != 0U) {
                p.drawRect((x + pad) * scale, (y + pad) * scale, scale, scale);
            }
        }
    }
    return px;
}

} // namespace

void AttachSyncV2Bar(QWidget* parent, QLayout* target_layout) {
    if (!parent || !target_layout) return;
    auto cfg = Core::SyncEngineV2::LoadConfig();
    auto* bar = new QWidget(parent);
    auto* hl = new QHBoxLayout(bar);
    hl->setContentsMargins(0, 4, 0, 4);
    hl->setSpacing(6);

    auto* chk_saves = new QCheckBox(StormLang(QStringLiteral("Сейвы"), QStringLiteral("Saves")), bar);
    auto* chk_shd = new QCheckBox(StormLang(QStringLiteral("Шейдеры"), QStringLiteral("Shaders")), bar);
    auto* chk_inp = new QCheckBox(StormLang(QStringLiteral("Профили"), QStringLiteral("Profiles")), bar);
    auto* chk_time = new QCheckBox(StormLang(QStringLiteral("Время"), QStringLiteral("Playtime")), bar);
    chk_saves->setChecked((cfg.domains & Core::SyncDomain_Saves) != 0);
    chk_shd->setChecked((cfg.domains & Core::SyncDomain_Shaders) != 0);
    chk_inp->setChecked((cfg.domains & Core::SyncDomain_InputProfiles) != 0);
    chk_time->setChecked((cfg.domains & Core::SyncDomain_PlayTime) != 0);
    auto save_domains = [chk_saves, chk_shd, chk_inp, chk_time] {
        auto c = Core::SyncEngineV2::LoadConfig();
        c.domains = (chk_saves->isChecked() ? Core::SyncDomain_Saves : 0U) |
                    (chk_shd->isChecked() ? Core::SyncDomain_Shaders : 0U) |
                    (chk_inp->isChecked() ? Core::SyncDomain_InputProfiles : 0U) |
                    (chk_time->isChecked() ? Core::SyncDomain_PlayTime : 0U);
        (void)Core::SyncEngineV2::SaveConfig(c);
    };
    QObject::connect(chk_saves, &QCheckBox::toggled, bar, save_domains);
    QObject::connect(chk_shd, &QCheckBox::toggled, bar, save_domains);
    QObject::connect(chk_inp, &QCheckBox::toggled, bar, save_domains);
    QObject::connect(chk_time, &QCheckBox::toggled, bar, save_domains);
    hl->addWidget(chk_saves);
    hl->addWidget(chk_shd);
    hl->addWidget(chk_inp);
    hl->addWidget(chk_time);

    auto* btn_qr = new QPushButton(QStringLiteral("QR"), bar);
    QObject::connect(btn_qr, &QPushButton::clicked, bar, [parent] {
        const auto uri = Core::SyncEngineV2::BuildQrPairingUri(
            Core::QrPairingInfo{"127.0.0.1", 24872, "storm-session", ""});
        const auto mat = Core::SyncEngineV2::GenerateQrMatrix(uri);
        QDialog dlg(parent);
        dlg.setWindowTitle(QStringLiteral("STORM Sync v2 QR"));
        auto* vl = new QVBoxLayout(&dlg);
        auto* img = new QLabel(&dlg);
        img->setPixmap(RenderQrPixmap(mat, 6));
        img->setAlignment(Qt::AlignCenter);
        vl->addWidget(img);
        vl->addWidget(new QLabel(QString::fromStdString(uri), &dlg));
        dlg.exec();
    });
    hl->addWidget(btn_qr);

    auto* btn_snap = new QPushButton(StormLang(QStringLiteral("Снимок v2"), QStringLiteral("Snapshot v2")), bar);
    QObject::connect(btn_snap, &QPushButton::clicked, bar, [parent] {
        Core::SyncRevisionInfo rev{};
        const auto c = Core::SyncEngineV2::LoadConfig();
        const bool ok = Core::SyncEngineV2::CreateVersionedSnapshot(c.domains, &rev);
        QMessageBox::information(parent, QStringLiteral("Sync v2"),
                                 ok ? QStringLiteral("Revision #%1 saved (%2 files)").arg(rev.revision).arg(rev.file_count)
                                    : QStringLiteral("Failed to create snapshot"));
    });
    hl->addWidget(btn_snap);

    auto* btn_rb = new QPushButton(StormLang(QStringLiteral("Откат"), QStringLiteral("Rollback")), bar);
    QObject::connect(btn_rb, &QPushButton::clicked, bar, [parent] {
        const auto revs = Core::SyncEngineV2::ListRevisions();
        if (revs.empty()) {
            QMessageBox::information(parent, QStringLiteral("Sync v2"), QStringLiteral("No revisions yet."));
            return;
        }
        const bool ok = Core::SyncEngineV2::RollbackToRevision(revs.front().revision);
        QMessageBox::information(parent, QStringLiteral("Sync v2"),
                                 ok ? QStringLiteral("Rolled back to revision #%1").arg(revs.front().revision)
                                    : QStringLiteral("Rollback failed"));
    });
    hl->addWidget(btn_rb);
    hl->addStretch(1);
    target_layout->addWidget(bar);
}

} // namespace SyncV2Helper
