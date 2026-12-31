// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/translator/offline_translator_helper.h"

#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

#include "core/offline_translator_engine.h"
#include "storm_switch/common/storm_lang.h"

namespace OfflineTranslatorHelper {

void ShowOfflineAiGlossaryDialog(QWidget* parent, u64 title_id) {
    QDialog dlg(parent);
    dlg.setWindowTitle(StormLang(QStringLiteral("ИИ-переводчик Offline и глоссарий"),
                                 QStringLiteral("Offline AI Translator and Glossary")));
    dlg.resize(520, 380);
    auto* root = new QVBoxLayout(&dlg);

    const auto st = Core::OfflineTranslatorEngine::ProbeLocalModels();
    auto* status = new QLabel(
        QStringLiteral("<b>Backend:</b> %1<br><b>Models dir:</b> %2")
            .arg(QString::fromStdString(st.active_backend_label),
                 QString::fromStdString(Core::OfflineTranslatorEngine::ModelsDirectoryUtf8())),
        &dlg);
    status->setWordWrap(true);
    root->addWidget(status);

    auto* list = new QListWidget(&dlg);
    auto reload = [list, title_id] {
        list->clear();
        const auto map = Core::OfflineTranslatorEngine::LoadGlossary(title_id);
        for (const auto& [k, v] : map) {
            list->addItem(QString::fromStdString(k) + QStringLiteral(" = ") + QString::fromStdString(v));
        }
    };
    reload();
    root->addWidget(list, 1);

    auto* row = new QHBoxLayout();
    auto* src_edit = new QLineEdit(&dlg);
    src_edit->setPlaceholderText(StormLang(QStringLiteral("Оригинал"), QStringLiteral("Source term")));
    auto* dst_edit = new QLineEdit(&dlg);
    dst_edit->setPlaceholderText(StormLang(QStringLiteral("Перевод"), QStringLiteral("Translation")));
    auto* btn_add = new QPushButton(StormLang(QStringLiteral("Сохранить"), QStringLiteral("Save")), &dlg);
    QObject::connect(btn_add, &QPushButton::clicked, &dlg, [src_edit, dst_edit, title_id, reload] {
        if (Core::OfflineTranslatorEngine::SaveGlossaryTerm(
                title_id, src_edit->text().toStdString(), dst_edit->text().toStdString())) {
            src_edit->clear();
            dst_edit->clear();
            reload();
        }
    });
    row->addWidget(src_edit, 1);
    row->addWidget(dst_edit, 1);
    row->addWidget(btn_add);
    root->addLayout(row);
    dlg.exec();
}

} // namespace OfflineTranslatorHelper
