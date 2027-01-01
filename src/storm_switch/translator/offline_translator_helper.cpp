// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/translator/offline_translator_helper.h"

#include <QCheckBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTextEdit>
#include <QUrl>
#include <QVBoxLayout>

#include "core/offline_translator_engine.h"
#include "storm_switch/common/storm_design_engine.h"
#include "storm_switch/common/storm_icons.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"

namespace OfflineTranslatorHelper {

void ShowOfflineAiGlossaryDialog(QWidget* parent, u64 title_id) {
    QDialog dlg(parent);
    dlg.setWindowTitle(StormLang(
        QStringLiteral("Автономный ИИ-переводчик и глоссарий"),
        QStringLiteral("Offline AI Translator and Glossary"),
        QStringLiteral("Offline-KI-Übersetzer und Glossar"),
        QStringLiteral("Traducteur IA hors ligne et glossaire"),
        QStringLiteral("离线 AI 翻译与术语表"),
        QStringLiteral("オフライン AI 翻訳と用語集")));
    dlg.setWindowIcon(QIcon(QStringLiteral(":/img/storm_switch.png")));
    dlg.resize(620, 480);

    const auto pal = StormTheme::GetThemePalette();
    dlg.setStyleSheet(StormDesign::BuildDialogStylesheet(pal));

    auto* root = new QVBoxLayout(&dlg);
    root->setContentsMargins(14, 14, 14, 14);
    root->setSpacing(10);

    const auto st = Core::OfflineTranslatorEngine::ProbeLocalModels();
    const QString models_dir = QString::fromStdString(Core::OfflineTranslatorEngine::ModelsDirectoryUtf8());
    const QString scope_lbl = (title_id == 0)
        ? StormLang(QStringLiteral("Глобальный глоссарий"), QStringLiteral("Global glossary"),
                    QStringLiteral("Globales Glossar"), QStringLiteral("Glossaire global"),
                    QStringLiteral("全局术语表"), QStringLiteral("グローバル用語集"))
        : StormLang(QStringLiteral("Глоссарий игры: 0x%1"), QStringLiteral("Game glossary: 0x%1"),
                    QStringLiteral("Spielglossar: 0x%1"), QStringLiteral("Glossaire du jeu : 0x%1"),
                    QStringLiteral("游戏术语表: 0x%1"), QStringLiteral("ゲーム用語集: 0x%1"))
              .arg(title_id, 16, 16, QLatin1Char('0')).toUpper();

    auto* status = new QLabel(
        QStringLiteral("<b>%1</b> %2<br><b>%3</b> %4<br><b>%5</b> %6")
            .arg(StormLang(QStringLiteral("Движок:"), QStringLiteral("Backend:"),
                           QStringLiteral("Engine:"), QStringLiteral("Moteur :"),
                           QStringLiteral("引擎："), QStringLiteral("エンジン:")),
                 QString::fromStdString(st.active_backend_label),
                 StormLang(QStringLiteral("Папка моделей:"), QStringLiteral("Models folder:"),
                           QStringLiteral("Modellordner:"), QStringLiteral("Dossier des modèles :"),
                           QStringLiteral("模型目录："), QStringLiteral("モデルフォルダ:")),
                 models_dir,
                 StormLang(QStringLiteral("Область:"), QStringLiteral("Scope:"),
                           QStringLiteral("Bereich:"), QStringLiteral("Portée :"),
                           QStringLiteral("范围："), QStringLiteral("対象:")),
                 scope_lbl),
        &dlg);
    status->setWordWrap(true);
    status->setStyleSheet(QStringLiteral("background: %1; border: 1px solid %2; border-radius: 8px; padding: 8px;")
                              .arg(pal.inputBg, pal.border));
    root->addWidget(status);

    auto* offline_row = new QHBoxLayout();
    auto* chk_offline = new QCheckBox(
        StormLang(QStringLiteral("Использовать автономный режим и глоссарий при переводе"),
                  QStringLiteral("Use offline mode and glossary during translation"),
                  QStringLiteral("Offline-Modus und Glossar beim Übersetzen nutzen"),
                  QStringLiteral("Utiliser le mode hors ligne et le glossaire"),
                  QStringLiteral("翻译时启用离线模式与术语表"),
                  QStringLiteral("翻訳時にオフラインモードと用語集を使用")),
        &dlg);
    chk_offline->setChecked(Core::OfflineTranslatorEngine::IsOfflineModeEnabled());
    QObject::connect(chk_offline, &QCheckBox::toggled, &dlg, [](bool checked) {
        (void)Core::OfflineTranslatorEngine::SetOfflineModeEnabled(checked);
    });
    offline_row->addWidget(chk_offline, 1);

    auto* btn_open_models = new QPushButton(
        StormIcons::Get(StormIcons::IconId::Folder, 16),
        StormLang(QStringLiteral("Папка моделей"), QStringLiteral("Models Folder"),
                  QStringLiteral("Modellordner"), QStringLiteral("Modèles"),
                  QStringLiteral("打开目录"), QStringLiteral("フォルダ")),
        &dlg);
    QObject::connect(btn_open_models, &QPushButton::clicked, &dlg, [models_dir] {
        QDir().mkpath(models_dir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(models_dir));
    });
    offline_row->addWidget(btn_open_models);
    root->addLayout(offline_row);

    auto* table = new QTableWidget(&dlg);
    table->setColumnCount(2);
    table->setHorizontalHeaderLabels(QStringList{
        StormLang(QStringLiteral("Оригинал"), QStringLiteral("Source term"),
                  QStringLiteral("Original"), QStringLiteral("Terme source"),
                  QStringLiteral("原文"), QStringLiteral("原文")),
        StormLang(QStringLiteral("Перевод"), QStringLiteral("Translation"),
                  QStringLiteral("Übersetzung"), QStringLiteral("Traduction"),
                  QStringLiteral("译文"), QStringLiteral("訳文")),
    });
    table->horizontalHeader()->setStretchLastSection(true);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);

    auto reload = [table, title_id] {
        table->setRowCount(0);
        const auto map = Core::OfflineTranslatorEngine::LoadGlossary(title_id);
        int row = 0;
        for (const auto& [k, v] : map) {
            table->insertRow(row);
            table->setItem(row, 0, new QTableWidgetItem(QString::fromStdString(k)));
            table->setItem(row, 1, new QTableWidgetItem(QString::fromStdString(v)));
            ++row;
        }
    };
    reload();
    root->addWidget(table, 1);

    auto* row_edit = new QHBoxLayout();
    row_edit->setSpacing(6);
    auto* src_edit = new QLineEdit(&dlg);
    src_edit->setPlaceholderText(StormLang(QStringLiteral("Оригинал"), QStringLiteral("Source term"),
                                           QStringLiteral("Original"), QStringLiteral("Source"),
                                           QStringLiteral("原文"), QStringLiteral("原文")));
    auto* dst_edit = new QLineEdit(&dlg);
    dst_edit->setPlaceholderText(StormLang(QStringLiteral("Перевод"), QStringLiteral("Translation"),
                                           QStringLiteral("Übersetzung"), QStringLiteral("Traduction"),
                                           QStringLiteral("译文"), QStringLiteral("訳文")));
    auto* btn_add = new QPushButton(
        StormIcons::Get(StormIcons::IconId::SaveDisk, 16),
        StormLang(QStringLiteral("Сохранить"), QStringLiteral("Save"),
                  QStringLiteral("Speichern"), QStringLiteral("Enregistrer"),
                  QStringLiteral("保存"), QStringLiteral("保存")),
        &dlg);
    auto* btn_del = new QPushButton(
        StormIcons::Get(StormIcons::IconId::TrashDelete, 16),
        StormLang(QStringLiteral("Удалить"), QStringLiteral("Delete"),
                  QStringLiteral("Löschen"), QStringLiteral("Supprimer"),
                  QStringLiteral("删除"), QStringLiteral("削除")),
        &dlg);

    QObject::connect(table, &QTableWidget::itemSelectionChanged, &dlg, [table, src_edit, dst_edit] {
        const int r = table->currentRow();
        if (r >= 0 && table->item(r, 0) && table->item(r, 1)) {
            src_edit->setText(table->item(r, 0)->text());
            dst_edit->setText(table->item(r, 1)->text());
        }
    });
    QObject::connect(btn_add, &QPushButton::clicked, &dlg, [src_edit, dst_edit, title_id, reload] {
        if (Core::OfflineTranslatorEngine::SaveGlossaryTerm(
                title_id, src_edit->text().trimmed().toStdString(),
                dst_edit->text().trimmed().toStdString())) {
            src_edit->clear();
            dst_edit->clear();
            reload();
        }
    });
    QObject::connect(btn_del, &QPushButton::clicked, &dlg, [table, title_id, reload] {
        const int r = table->currentRow();
        if (r >= 0 && table->item(r, 0)) {
            if (Core::OfflineTranslatorEngine::DeleteGlossaryTerm(
                    title_id, table->item(r, 0)->text().toStdString())) {
                reload();
            }
        }
    });
    row_edit->addWidget(src_edit, 1);
    row_edit->addWidget(dst_edit, 1);
    row_edit->addWidget(btn_add);
    row_edit->addWidget(btn_del);
    root->addLayout(row_edit);

    // Quick offline translation test bar
    auto* test_row = new QHBoxLayout();
    test_row->setSpacing(6);
    auto* test_in = new QLineEdit(&dlg);
    test_in->setPlaceholderText(StormLang(QStringLiteral("Проверка перевода (например, New Game)"),
                                          QStringLiteral("Test phrase (e.g. New Game)"),
                                          QStringLiteral("Testphrase (z. B. New Game)"),
                                          QStringLiteral("Phrase test (ex. New Game)"),
                                          QStringLiteral("测试短语（例如 New Game）"),
                                          QStringLiteral("テストフレーズ（例: New Game）")));
    auto* test_out = new QLineEdit(&dlg);
    test_out->setReadOnly(true);
    auto* btn_test = new QPushButton(
        StormIcons::Get(StormIcons::IconId::TranslateGlobe, 16),
        StormLang(QStringLiteral("Проверить"), QStringLiteral("Test"),
                  QStringLiteral("Testen"), QStringLiteral("Tester"),
                  QStringLiteral("测试"), QStringLiteral("テスト")),
        &dlg);
    QObject::connect(btn_test, &QPushButton::clicked, &dlg, [test_in, test_out, title_id] {
        const std::string res = Core::OfflineTranslatorEngine::TranslateOfflineFallback(
            title_id, test_in->text().trimmed().toStdString(), "ru");
        test_out->setText(QString::fromStdString(res));
    });
    test_row->addWidget(test_in, 1);
    test_row->addWidget(btn_test);
    test_row->addWidget(test_out, 1);
    root->addLayout(test_row);

    auto* close_row = new QHBoxLayout();
    close_row->addStretch(1);
    auto* btn_close = new QPushButton(
        StormIcons::Get(StormIcons::IconId::ClearClose, 14),
        StormLang(QStringLiteral("Закрыть"), QStringLiteral("Close"),
                  QStringLiteral("Schließen"), QStringLiteral("Fermer"),
                  QStringLiteral("关闭"), QStringLiteral("閉じる")),
        &dlg);
    QObject::connect(btn_close, &QPushButton::clicked, &dlg, &QDialog::accept);
    close_row->addWidget(btn_close);
    root->addLayout(close_row);

    dlg.exec();
}

bool TryOfflineTranslate(u64 title_id, const QString& text, const QString& tgt_lang,
                         QTextEdit* out_edit, QLabel* status_lbl, bool force_fallback) {
    if (!force_fallback && !Core::OfflineTranslatorEngine::IsOfflineModeEnabled()) {
        return false;
    }
    const std::string src = text.toStdString();
    const std::string res = Core::OfflineTranslatorEngine::TranslateOfflineFallback(
        title_id, src, tgt_lang.toStdString());
    if (force_fallback && (res.empty() || res == src)) {
        return false;
    }
    if (out_edit) {
        out_edit->setPlainText(QString::fromStdString(res));
    }
    if (status_lbl) {
        status_lbl->setText(force_fallback
                                ? StormLang(QStringLiteral("Сеть недоступна - использован локальный словарь"),
                                            QStringLiteral("Offline fallback dictionary used"))
                                : StormLang(QStringLiteral("Переведено автономно (глоссарий)"),
                                            QStringLiteral("Translated offline (glossary)")));
    }
    return true;
}

} // namespace OfflineTranslatorHelper
