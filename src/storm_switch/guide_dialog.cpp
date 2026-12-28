// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/guide_dialog.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

#include "storm_switch/common/storm_design_engine.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"
#include "storm_switch/configuration/storm_ui_structure_helper.h"

namespace {

QString EscapeHtml(QString s) {
    s.replace(QLatin1Char('&'), QStringLiteral("&amp;"));
    s.replace(QLatin1Char('<'), QStringLiteral("&lt;"));
    s.replace(QLatin1Char('>'), QStringLiteral("&gt;"));
    return s;
}

QString MarkdownToBasicHtml(const QString& md, const StormTheme::Palette& pal) {
    QString html;
    html.reserve(md.size() * 2);
    html += QStringLiteral("<div style='font-size:10pt; line-height:1.5; color:%1;'>").arg(pal.textPrimary);
    bool in_list = false;
    const QStringList lines = md.split(QLatin1Char('\n'));
    for (const QString& raw : lines) {
        const QString line = raw.trimmed();
        if (line.isEmpty()) {
            if (in_list) {
                html += QStringLiteral("</ul>");
                in_list = false;
            }
            continue;
        }
        if (line.startsWith(QStringLiteral("### "))) {
            if (in_list) { html += QStringLiteral("</ul>"); in_list = false; }
            html += QStringLiteral("<h4 style='color:%1; margin:12px 0 4px 0;'>%2</h4>")
                        .arg(pal.accent, EscapeHtml(line.mid(4)));
        } else if (line.startsWith(QStringLiteral("## "))) {
            if (in_list) { html += QStringLiteral("</ul>"); in_list = false; }
            html += QStringLiteral("<h3 style='color:%1; margin:14px 0 6px 0;'>%2</h3>")
                        .arg(pal.accent, EscapeHtml(line.mid(3)));
        } else if (line.startsWith(QStringLiteral("# "))) {
            if (in_list) { html += QStringLiteral("</ul>"); in_list = false; }
            html += QStringLiteral("<h2 style='color:%1; margin:6px 0 8px 0;'>%2</h2>")
                        .arg(pal.accent, EscapeHtml(line.mid(2)));
        } else if (line.startsWith(QStringLiteral("- ")) || line.startsWith(QStringLiteral("* "))) {
            if (!in_list) { html += QStringLiteral("<ul style='margin:4px 0 8px 18px;'>"); in_list = true; }
            html += QStringLiteral("<li>%1</li>").arg(EscapeHtml(line.mid(2)));
        } else {
            if (in_list) { html += QStringLiteral("</ul>"); in_list = false; }
            html += QStringLiteral("<p style='margin:4px 0;'>%1</p>").arg(EscapeHtml(line));
        }
    }
    if (in_list) {
        html += QStringLiteral("</ul>");
    }
    html += QStringLiteral("</div>");
    return html;
}

} // namespace

GuideDialog::GuideDialog(QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("guide-shell"));
    setProperty("stormGuideShell", true);
    resize(860, 620);
    setMinimumSize(680, 480);

    setWindowTitle(StormLang(
        QStringLiteral("Руководство пользователя - STORM SWITCH"),
        QStringLiteral("Quickstart Guide - STORM SWITCH")));

    const auto pal = StormTheme::GetThemePalette();
    setStyleSheet(StormDesign::BuildDialogStylesheet(pal));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(10);

    auto* top_row = new QHBoxLayout();
    auto* title_lbl = new QLabel(
        StormLang(QStringLiteral("Встроенная справка и руководство (офлайн)"),
                  QStringLiteral("Offline Quickstart Guide and Optimization Reference")),
        this);
    title_lbl->setProperty("hvFieldLabel", true);
    QFont tf = title_lbl->font();
    tf.setBold(true);
    tf.setPointSize(11);
    title_lbl->setFont(tf);
    top_row->addWidget(title_lbl, 1);

    m_search_edit = new QLineEdit(this);
    m_search_edit->setObjectName(QStringLiteral("guideSearchInput"));
    m_search_edit->setPlaceholderText(StormLang(
        QStringLiteral("Поиск по руководству..."),
        QStringLiteral("Search guide...")));
    m_search_edit->setClearButtonEnabled(true);
    m_search_edit->setMaximumWidth(280);
    connect(m_search_edit, &QLineEdit::textChanged, this, &GuideDialog::OnSearchTextChanged);
    top_row->addWidget(m_search_edit);
    root->addLayout(top_row);

    m_browser = new QTextBrowser(this);
    m_browser->setObjectName(QStringLiteral("guideContentBrowser"));
    m_browser->setOpenExternalLinks(true);
    m_browser->setFrameShape(QFrame::NoFrame);
    root->addWidget(m_browser, 1);

    auto* footer = new QHBoxLayout();
    auto* online_btn = new QPushButton(
        StormLang(QStringLiteral("Открыть документацию на GitHub"),
                  QStringLiteral("Open GitHub Documentation")),
        this);
    connect(online_btn, &QPushButton::clicked, this, []() {
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/ReiKatari/STORM_SWITCH#readme")));
    });
    footer->addWidget(online_btn);
    footer->addStretch(1);

    auto* close_btn = new QPushButton(
        StormLang(QStringLiteral("Закрыть"), QStringLiteral("Close")), this);
    close_btn->setDefault(true);
    close_btn->setProperty("primary", true);
    connect(close_btn, &QPushButton::clicked, this, &QDialog::accept);
    footer->addWidget(close_btn);
    root->addLayout(footer);

    LoadGuideContent();
    StormUI::StructureEngine::ModernizeForm(this);
    StormUI::StructureEngine::InstallEscDismiss(this);
}

void GuideDialog::LoadGuideContent() {
    const auto pal = StormTheme::GetThemePalette();
    const QString app_dir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        QDir(app_dir).filePath(QStringLiteral("docs/QUICKSTART.md")),
        QDir(app_dir).filePath(QStringLiteral("../docs/QUICKSTART.md")),
        QDir(app_dir).filePath(QStringLiteral("../../docs/QUICKSTART.md")),
    };
    for (const QString& cand : candidates) {
        QFile f(cand);
        if (f.exists() && f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const QString md = QString::fromUtf8(f.readAll());
            if (!md.trimmed().isEmpty()) {
                m_full_html = MarkdownToBasicHtml(md, pal);
                m_browser->setHtml(m_full_html);
                return;
            }
        }
    }

    const bool is_ru = StormFormat::IsRussian();
    if (is_ru) {
        m_full_html = QStringLiteral(
            "<div style='font-size:10pt; line-height:1.5; color:%1;'>"
            "<h2 style='color:%2;'>Быстрый старт STORM SWITCH</h2>"
            "<h3 style='color:%2;'>1. Ключи и системная прошивка</h3>"
            "<ul><li>Установите <b>prod.keys</b> через меню «Инструменты -> Установить ключи дешифрования» или перетащите файл в окно.</li>"
            "<li>Установите прошивку через «Инструменты -> Установить прошивку» для системных шрифтов и апплетов.</li></ul>"
            "<h3 style='color:%2;'>2. Оптимизация производительности и масштабирование 1X-6X</h3>"
            "<ul><li>Для стабильных 60 FPS используйте Vulkan + асинхронную компиляцию шейдеров + автопрофили GameFix Database.</li>"
            "<li>На мобильных GPU уровня ARM Mali-G57 MC2 (SM-A075F) активирован режим <b>Low-RAM / Mali Auto-Tune</b>: кэш текстур и буферов автоматически ограничивается для снижения расхода памяти и нагрева.</li>"
            "<li>Горячие клавиши: <b>F4</b> (Пауза/Пуск), <b>F5/F7</b> (Быстрое сохранение/загрузка), <b>F6</b> (Оверлей производительности), <b>F8</b> (Фильтр масштабирования), <b>F9</b> (Переводчик экрана), <b>F10</b> (Док/Портатив), <b>F11</b> (Полный экран), <b>Ctrl+F9</b> (Панорамирование мыши).</li></ul>"
            "<h3 style='color:%2;'>3. Единый дизайн STORM HYPERION 2026 (3.0.0) и 16 языков</h3>"
            "<ul><li>13 тем оформления, 13 акцентов с гармоничными контрастными кнопками, 11 шрифтов (Century Gothic по умолчанию) и 16 языков с поддержкой RTL.</li>"
            "<li>Профиль оформления синхронизируется с экосистемой через <b>ecosystem_profile.json</b>.</li></ul>"
            "<h3 style='color:%2;'>4. STORM SAVE SYNC</h3>"
            "<ul><li>Синхронизация сохранений по локальной сети (LAN) с аутентификацией по токену и шифрованные облачные резервные копии доступны в меню «Инструменты».</li></ul>"
            "</div>").arg(pal.textPrimary, pal.accent);
    } else {
        m_full_html = QStringLiteral(
            "<div style='font-size:10pt; line-height:1.5; color:%1;'>"
            "<h2 style='color:%2;'>STORM SWITCH Quickstart Guide</h2>"
            "<h3 style='color:%2;'>1. Decryption Keys and System Firmware</h3>"
            "<ul><li>Install <b>prod.keys</b> via Tools -> Install Decryption Keys, or drag and drop the file directly onto the window.</li>"
            "<li>Install Nintendo Switch firmware via Tools -> Install Firmware for system fonts and applets.</li></ul>"
            "<h3 style='color:%2;'>2. Performance Tuning and 1X-6X Resolution Scaling</h3>"
            "<ul><li>Use Vulkan + Asynchronous Shader Building + built-in GameFix Database auto-profiles for smooth 60 FPS gameplay.</li>"
            "<li>On budget mobile GPUs such as ARM Mali-G57 MC2 (SM-A075F), <b>Low-RAM / Mali Auto-Tune</b> bounds texture/VRAM budgets automatically to reduce memory usage and heat.</li>"
            "<li>Hotkeys: <b>F4</b> (Pause/Resume), <b>F5/F7</b> (Quick Save/Load), <b>F6</b> (Performance Overlay), <b>F8</b> (Scaling Filter), <b>F9</b> (Screen Translator), <b>F10</b> (Docked/Handheld), <b>F11</b> (Fullscreen), <b>Ctrl+F9</b> (Mouse Panning).</li></ul>"
            "<h3 style='color:%2;'>3. STORM HYPERION 2026 (3.0.0) and 16 Languages</h3>"
            "<ul><li>13 ALL CAPS themes, 13 harmonized high-contrast accents, 11 canonical fonts (Century Gothic default), and 16 languages with RTL support.</li>"
            "<li>Appearance settings automatically sync across STORM apps via <b>ecosystem_profile.json</b>.</li></ul>"
            "<h3 style='color:%2;'>4. STORM SAVE SYNC</h3>"
            "<ul><li>Token-authenticated LAN peer sync and encrypted cloud backups are available under the Tools menu.</li></ul>"
            "</div>").arg(pal.textPrimary, pal.accent);
    }
    m_browser->setHtml(m_full_html);
}

void GuideDialog::OnSearchTextChanged(const QString& query) {
    if (!m_browser) return;
    const QString q = query.trimmed();
    if (q.isEmpty()) {
        m_browser->setHtml(m_full_html);
        return;
    }
    m_browser->moveCursor(QTextCursor::Start);
    m_browser->find(q);
}
