// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/log_viewer_dialog.h"
#include "storm_switch/common/storm_design_engine.h"
#include "storm_switch/common/storm_icons.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"
#include "storm_switch/configuration/storm_ui_structure_helper.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollBar>
#include <QSet>
#include <QSignalBlocker>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QTextDocument>
#include <QTextStream>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "core/bug_bundle_exporter.h"

class LogSyntaxHighlighter : public QSyntaxHighlighter {
public:
    explicit LogSyntaxHighlighter(QTextDocument* parent = nullptr) : QSyntaxHighlighter(parent) {
        fmt_error.setForeground(QColor(QStringLiteral("#FF5555")));
        fmt_error.setFontWeight(QFont::Bold);
        fmt_critical.setForeground(QColor(QStringLiteral("#FF3366")));
        fmt_critical.setFontWeight(QFont::Bold);
        fmt_warning.setForeground(QColor(QStringLiteral("#FFAA00")));
        fmt_warning.setFontWeight(QFont::DemiBold);
        fmt_info.setForeground(QColor(QStringLiteral("#22D3EE")));
        fmt_debug.setForeground(QColor(QStringLiteral("#7C8BA1")));
        fmt_component.setForeground(QColor(QStringLiteral("#C084FC")));
        fmt_component.setFontWeight(QFont::Medium);
    }

protected:
    void highlightBlock(const QString& text) override {
        if (text.contains(QLatin1String("<Critical>"), Qt::CaseInsensitive)) {
            setFormat(0, text.length(), fmt_critical);
        } else if (text.contains(QLatin1String("<Error>"), Qt::CaseInsensitive)) {
            setFormat(0, text.length(), fmt_error);
        } else if (text.contains(QLatin1String("<Warning>"), Qt::CaseInsensitive)) {
            setFormat(0, text.length(), fmt_warning);
        } else if (text.contains(QLatin1String("<Info>"), Qt::CaseInsensitive)) {
            setFormat(0, text.length(), fmt_info);
        } else if (text.contains(QLatin1String("<Debug>"), Qt::CaseInsensitive) ||
                   text.contains(QLatin1String("<Trace>"), Qt::CaseInsensitive)) {
            setFormat(0, text.length(), fmt_debug);
        }
        const int first = text.indexOf(QLatin1Char('['));
        const int second = (first != -1) ? text.indexOf(QLatin1Char('['), first + 1) : -1;
        const int comp_end = (second != -1) ? text.indexOf(QLatin1Char(']'), second) : -1;
        if (second != -1 && comp_end > second) {
            setFormat(second, comp_end - second + 1, fmt_component);
        }
    }

private:
    QTextCharFormat fmt_error;
    QTextCharFormat fmt_critical;
    QTextCharFormat fmt_warning;
    QTextCharFormat fmt_info;
    QTextCharFormat fmt_debug;
    QTextCharFormat fmt_component;
};

LogViewerDialog::LogViewerDialog(QWidget* parent) : QDialog(parent) {
    SetupUI();
    ApplyStormStyles();
    LoadLogFile(false);
    StormUI::StructureEngine::ModernizeForm(this);
    StormUI::StructureEngine::InstallEscDismiss(this);
}

LogViewerDialog::~LogViewerDialog() {
    if (auto_tail_timer) {
        auto_tail_timer->stop();
    }
}

QString LogViewerDialog::FindActiveLogPath() const {
    const auto log_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::LogDir);
    const std::vector<std::string> names = {
        "storm_switch.txt",
        "storm_switch_log.txt",
        "eden_log.txt",
        "yuzu_log.txt",
    };
    for (const auto& name : names) {
        const auto path = log_dir / name;
        std::error_code ec;
        if (std::filesystem::exists(path, ec) && std::filesystem::file_size(path, ec) > 0) {
            return QString::fromStdString(Common::FS::PathToUTF8String(path));
        }
    }
    return QString::fromStdString(Common::FS::PathToUTF8String(log_dir / "storm_switch.txt"));
}

QString LogViewerDialog::ExtractComponentName(const QString& line) {
    // Expected Eden/STORM format: "[  0.123] Component.Sub <Info> ..."
    const int bracket_end = line.indexOf(QLatin1Char(']'));
    if (bracket_end == -1) {
        return {};
    }
    const int start = bracket_end + 2;
    if (start >= line.size()) {
        return {};
    }
    const int space = line.indexOf(QLatin1Char(' '), start);
    const int angle = line.indexOf(QLatin1Char('<'), start);
    const int end = (space != -1 && (angle == -1 || space < angle)) ? space : angle;
    if (end <= start) {
        return {};
    }
    const QString comp = line.mid(start, end - start).trimmed();
    return (comp.size() <= 40 && !comp.contains(QLatin1Char(':'))) ? comp : QString{};
}

void LogViewerDialog::SetupUI() {
    const auto pal = StormTheme::GetThemePalette();
    setWindowTitle(StormLang(
        QStringLiteral("Журнал работы - STORM SWITCH"),
        QStringLiteral("Log viewer - STORM SWITCH")));
    resize(1100, 700);
    setMinimumSize(700, 460);

    auto* root_layout = new QVBoxLayout(this);
    root_layout->setContentsMargins(14, 14, 14, 14);
    root_layout->setSpacing(8);

    // Header
    auto* header_layout = new QHBoxLayout();
    header_layout->setSpacing(10);

    auto* icon_label = new QLabel(this);
    icon_label->setPixmap(StormIcons::GetPixmap(StormIcons::IconId::TerminalLog, 28));
    icon_label->setFixedSize(32, 32);
    icon_label->setAlignment(Qt::AlignCenter);
    header_layout->addWidget(icon_label);

    auto* title_box = new QVBoxLayout();
    title_box->setSpacing(2);
    title_label = new QLabel(
        StormLang(QStringLiteral("Журнал работы и диагностики эмулятора"),
                  QStringLiteral("Emulator runtime log and diagnostics")),
        this);
    title_label->setStyleSheet(
        QStringLiteral("font-size: 15px; font-weight: 700; color: %1;").arg(pal.textPrimary));
    title_box->addWidget(title_label);

    stats_label = new QLabel(
        StormLang(QStringLiteral("Загрузка записей журнала..."),
                  QStringLiteral("Loading log entries...")),
        this);
    stats_label->setStyleSheet(
        QStringLiteral("color: %1; font-size: 11px;").arg(pal.textSecondary));
    title_box->addWidget(stats_label);
    header_layout->addLayout(title_box, 1);

    auto* monolith_badge = new QLabel(QStringLiteral("STORM MONOLITH"), this);
    monolith_badge->setProperty("stormBadge", QStringLiteral("accent"));
    header_layout->addWidget(monolith_badge);

    auto_tail_check = new QCheckBox(
        StormLang(QStringLiteral("Автообновление"), QStringLiteral("Live tail")), this);
    auto_tail_check->setChecked(false);
    header_layout->addWidget(auto_tail_check);

    wrap_btn = new QPushButton(
        StormLang(QStringLiteral("Перенос"), QStringLiteral("Wrap")), this);
    wrap_btn->setCheckable(true);
    wrap_btn->setIcon(StormIcons::Get(StormIcons::IconId::Sliders, 16));
    wrap_btn->setCursor(Qt::PointingHandCursor);
    header_layout->addWidget(wrap_btn);

    root_layout->addLayout(header_layout);

    // Filter + Component + Search row
    auto* filter_bar = new QHBoxLayout();
    filter_bar->setSpacing(8);

    filter_group = new QButtonGroup(this);
    radio_all = new QRadioButton(StormLang(QStringLiteral("Все"), QStringLiteral("All")), this);
    radio_all->setChecked(true);
    radio_errors = new QRadioButton(StormLang(QStringLiteral("Ошибки"), QStringLiteral("Errors")), this);
    radio_warnings = new QRadioButton(
        StormLang(QStringLiteral("Предупреждения"), QStringLiteral("Warnings")), this);
    radio_info = new QRadioButton(StormLang(QStringLiteral("Инфо"), QStringLiteral("Info")), this);

    filter_group->addButton(radio_all, FilterAll);
    filter_group->addButton(radio_errors, FilterErrors);
    filter_group->addButton(radio_warnings, FilterWarnings);
    filter_group->addButton(radio_info, FilterInfo);

    filter_bar->addWidget(radio_all);
    filter_bar->addWidget(radio_errors);
    filter_bar->addWidget(radio_warnings);
    filter_bar->addWidget(radio_info);

    component_combo = new QComboBox(this);
    component_combo->setMinimumWidth(155);
    component_combo->addItem(
        StormLang(QStringLiteral("Все модули"), QStringLiteral("All components")), QString());
    filter_bar->addWidget(component_combo);

    search_edit = new QLineEdit(this);
    search_edit->setPlaceholderText(
        StormLang(QStringLiteral("Поиск (Vulkan, NCE, Error...)"),
                  QStringLiteral("Search (Vulkan, NCE, Error...)")));
    search_edit->setClearButtonEnabled(true);
    filter_bar->addWidget(search_edit, 1);

    match_label = new QLabel(QStringLiteral("0"), this);
    match_label->setMinimumWidth(28);
    match_label->setAlignment(Qt::AlignCenter);
    match_label->setStyleSheet(QStringLiteral("color: %1; font-size: 11px;").arg(pal.textSecondary));
    filter_bar->addWidget(match_label);

    search_prev_btn = new QPushButton(this);
    search_prev_btn->setIcon(StormIcons::Get(StormIcons::IconId::ArrowUp, 15));
    search_prev_btn->setToolTip(StormLang(QStringLiteral("Предыдущее совпадение"), QStringLiteral("Previous match")));
    search_prev_btn->setFixedSize(28, 28);
    filter_bar->addWidget(search_prev_btn);

    search_next_btn = new QPushButton(this);
    search_next_btn->setIcon(StormIcons::Get(StormIcons::IconId::ArrowDown, 15));
    search_next_btn->setToolTip(StormLang(QStringLiteral("Следующее совпадение"), QStringLiteral("Next match")));
    search_next_btn->setFixedSize(28, 28);
    filter_bar->addWidget(search_next_btn);

    root_layout->addLayout(filter_bar);

    // Log view
    log_view = new QPlainTextEdit(this);
    log_view->setReadOnly(true);
    log_view->setLineWrapMode(QPlainTextEdit::NoWrap);
    QFont font(QStringLiteral("Consolas, Courier New, monospace"));
    font.setPointSize(10);
    log_view->setFont(font);
    new LogSyntaxHighlighter(log_view->document());
    root_layout->addWidget(log_view, 1);

    // Bottom action bar
    auto* bottom_bar = new QHBoxLayout();
    bottom_bar->setSpacing(8);

    refresh_btn = new QPushButton(StormLang(QStringLiteral("Обновить"), QStringLiteral("Refresh")), this);
    refresh_btn->setIcon(StormIcons::Get(StormIcons::IconId::Refresh, 16));
    refresh_btn->setCursor(Qt::PointingHandCursor);
    bottom_bar->addWidget(refresh_btn);

    top_btn = new QPushButton(StormLang(QStringLiteral("Вверх"), QStringLiteral("Top")), this);
    top_btn->setIcon(StormIcons::Get(StormIcons::IconId::ArrowUp, 15));
    top_btn->setCursor(Qt::PointingHandCursor);
    bottom_bar->addWidget(top_btn);

    bottom_btn = new QPushButton(StormLang(QStringLiteral("Вниз"), QStringLiteral("Bottom")), this);
    bottom_btn->setIcon(StormIcons::Get(StormIcons::IconId::ArrowDown, 15));
    bottom_btn->setCursor(Qt::PointingHandCursor);
    bottom_bar->addWidget(bottom_btn);

    copy_btn = new QPushButton(StormLang(QStringLiteral("Копировать"), QStringLiteral("Copy")), this);
    copy_btn->setIcon(StormIcons::Get(StormIcons::IconId::SaveDisk, 16));
    copy_btn->setCursor(Qt::PointingHandCursor);
    bottom_bar->addWidget(copy_btn);

    export_btn = new QPushButton(StormLang(QStringLiteral("Экспорт..."), QStringLiteral("Export...")), this);
    export_btn->setIcon(StormIcons::Get(StormIcons::IconId::DownloadArrow, 16));
    export_btn->setCursor(Qt::PointingHandCursor);
    bottom_bar->addWidget(export_btn);

    bug_bundle_btn = new QPushButton(
        StormLang(QStringLiteral("Чистый отчет"), QStringLiteral("Bug bundle")), this);
    bug_bundle_btn->setIcon(StormIcons::Get(StormIcons::IconId::ShieldCheck, 16));
    bug_bundle_btn->setToolTip(StormLang(
        QStringLiteral("Экспорт очищенного журнала без ключей и локальных путей"),
        QStringLiteral("Export sanitized log without keys or local user paths")));
    bug_bundle_btn->setCursor(Qt::PointingHandCursor);
    bottom_bar->addWidget(bug_bundle_btn);

    open_folder_btn = new QPushButton(StormLang(QStringLiteral("Папка логов"), QStringLiteral("Log folder")), this);
    open_folder_btn->setIcon(StormIcons::Get(StormIcons::IconId::Folder, 16));
    open_folder_btn->setCursor(Qt::PointingHandCursor);
    bottom_bar->addWidget(open_folder_btn);

    bottom_bar->addStretch(1);

    close_btn = new QPushButton(StormLang(QStringLiteral("Закрыть"), QStringLiteral("Close")), this);
    close_btn->setIcon(StormIcons::Get(StormIcons::IconId::ClearClose, 16));
    close_btn->setCursor(Qt::PointingHandCursor);
    bottom_bar->addWidget(close_btn);

    root_layout->addLayout(bottom_bar);

    auto_tail_timer = new QTimer(this);
    auto_tail_timer->setInterval(1500);

    connect(filter_group, &QButtonGroup::idClicked, this, &LogViewerDialog::OnFilterChanged);
    connect(component_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &LogViewerDialog::OnComponentChanged);
    connect(search_edit, &QLineEdit::textChanged, this, &LogViewerDialog::OnSearchTextChanged);
    connect(search_prev_btn, &QPushButton::clicked, this, &LogViewerDialog::OnSearchPrev);
    connect(search_next_btn, &QPushButton::clicked, this, &LogViewerDialog::OnSearchNext);
    connect(wrap_btn, &QPushButton::toggled, this, &LogViewerDialog::OnToggleWrap);
    connect(auto_tail_check, &QCheckBox::toggled, this, &LogViewerDialog::OnToggleAutoTail);
    connect(auto_tail_timer, &QTimer::timeout, this, &LogViewerDialog::OnAutoTailTick);
    connect(top_btn, &QPushButton::clicked, this, &LogViewerDialog::OnJumpTop);
    connect(bottom_btn, &QPushButton::clicked, this, &LogViewerDialog::OnJumpBottom);
    connect(refresh_btn, &QPushButton::clicked, this, &LogViewerDialog::OnRefreshLog);
    connect(copy_btn, &QPushButton::clicked, this, &LogViewerDialog::OnCopyLog);
    connect(export_btn, &QPushButton::clicked, this, &LogViewerDialog::OnExportLog);
    connect(bug_bundle_btn, &QPushButton::clicked, this, &LogViewerDialog::OnExportBugBundle);
    connect(open_folder_btn, &QPushButton::clicked, this, &LogViewerDialog::OnOpenLogFolder);
    connect(close_btn, &QPushButton::clicked, this, &QDialog::accept);
}

void LogViewerDialog::ApplyStormStyles() {
    setProperty("_stormDialogThemed", true);
    const StormTheme::Palette pal = StormTheme::GetThemePalette();
    setStyleSheet(StormDesign::BuildDialogStylesheet(pal) + QStringLiteral(
        "QPlainTextEdit { background-color: %1; border: 1px solid %2; border-radius: 6px; "
        "color: %3; padding: 8px; font-family: 'Consolas', 'Courier New', monospace; font-size: 11px; }")
        .arg(pal.inputBg, pal.border, pal.textPrimary));
}

void LogViewerDialog::LoadLogFile(bool preserve_scroll) {
    active_log_path = FindActiveLogPath();
    QFile file(active_log_path);
    QFileInfo fi(active_log_path);
    last_file_size = fi.exists() ? fi.size() : 0;

    raw_lines.clear();
    if (file.exists() && file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QTextStream in(&file);
        in.setEncoding(QStringConverter::Utf8);
        while (!in.atEnd()) {
            raw_lines.append(in.readLine());
        }
        file.close();
        if (raw_lines.size() > 4000) {
            raw_lines = raw_lines.mid(raw_lines.size() - 4000);
        }
    }

    RebuildComponentList();
    ApplyFilterAndSearch(preserve_scroll);
}

void LogViewerDialog::RebuildComponentList() {
    if (!component_combo) {
        return;
    }
    const QString prev = component_combo->currentData().toString();
    QSet<QString> comps;
    for (const auto& line : raw_lines) {
        const QString c = ExtractComponentName(line);
        if (!c.isEmpty()) {
            comps.insert(c);
        }
    }
    QStringList sorted = comps.values();
    sorted.sort(Qt::CaseInsensitive);

    const QSignalBlocker blocker(component_combo);
    component_combo->clear();
    component_combo->addItem(
        StormLang(QStringLiteral("Все модули"), QStringLiteral("All components")), QString());
    for (const auto& comp : sorted) {
        component_combo->addItem(comp, comp);
    }
    const int idx = component_combo->findData(prev);
    component_combo->setCurrentIndex(idx >= 0 ? idx : 0);
}

void LogViewerDialog::ApplyFilterAndSearch(bool preserve_scroll) {
    const QString query = search_edit ? search_edit->text().trimmed() : QString();
    const QString comp_filter = component_combo ? component_combo->currentData().toString() : QString();

    int total_err = 0;
    int total_warn = 0;
    int total_info = 0;
    int match_count = 0;
    QStringList filtered;
    filtered.reserve(raw_lines.size());

    for (const auto& line : raw_lines) {
        const bool is_err = line.contains(QLatin1String("<Error>"), Qt::CaseInsensitive) ||
                            line.contains(QLatin1String("<Critical>"), Qt::CaseInsensitive);
        const bool is_warn = line.contains(QLatin1String("<Warning>"), Qt::CaseInsensitive);
        const bool is_info = line.contains(QLatin1String("<Info>"), Qt::CaseInsensitive);
        if (is_err) ++total_err;
        if (is_warn) ++total_warn;
        if (is_info) ++total_info;

        bool matches_cat = true;
        if (current_filter == FilterErrors) matches_cat = is_err;
        else if (current_filter == FilterWarnings) matches_cat = is_warn;
        else if (current_filter == FilterInfo) matches_cat = is_info;
        if (!matches_cat) continue;

        if (!comp_filter.isEmpty() && ExtractComponentName(line) != comp_filter) {
            continue;
        }
        if (!query.isEmpty()) {
            if (!line.contains(query, Qt::CaseInsensitive)) {
                continue;
            }
            ++match_count;
        }
        filtered.append(line);
    }

    if (radio_all) radio_all->setText(StormLang(QStringLiteral("Все (%1)"), QStringLiteral("All (%1)")).arg(raw_lines.size()));
    if (radio_errors) radio_errors->setText(StormLang(QStringLiteral("Ошибки (%1)"), QStringLiteral("Errors (%1)")).arg(total_err));
    if (radio_warnings) radio_warnings->setText(StormLang(QStringLiteral("Предупр. (%1)"), QStringLiteral("Warn (%1)")).arg(total_warn));
    if (radio_info) radio_info->setText(StormLang(QStringLiteral("Инфо (%1)"), QStringLiteral("Info (%1)")).arg(total_info));

    current_match_count = match_count;
    if (match_label) {
        match_label->setText(query.isEmpty() ? QStringLiteral("-") : QString::number(match_count));
    }

    auto* sb = log_view->verticalScrollBar();
    const int prev_pos = sb ? sb->value() : 0;
    log_view->setPlainText(filtered.join(QLatin1Char('\n')));
    if (sb) {
        sb->setValue(preserve_scroll ? prev_pos : sb->maximum());
    }

    QFileInfo fi(active_log_path);
    const qint64 size_kb = fi.exists() ? (fi.size() / 1024) : 0;
    stats_label->setText(StormLang(
        QStringLiteral("Файл: %1 | Строк: %2 (показано: %3) | Ошибок: %4 | Предупр.: %5 | %6 КБ"),
        QStringLiteral("File: %1 | Lines: %2 (shown: %3) | Errors: %4 | Warnings: %5 | %6 KB"))
        .arg(fi.fileName()).arg(raw_lines.size()).arg(filtered.size())
        .arg(total_err).arg(total_warn).arg(size_kb));
}

void LogViewerDialog::StepSearchMatch(bool forward) {
    const QString query = search_edit ? search_edit->text().trimmed() : QString();
    if (query.isEmpty() || !log_view) {
        return;
    }
    const QTextDocument::FindFlags flags = forward ? QTextDocument::FindFlags{} : QTextDocument::FindBackward;
    if (!log_view->find(query, flags)) {
        log_view->moveCursor(forward ? QTextCursor::Start : QTextCursor::End);
        log_view->find(query, flags);
    }
}

void LogViewerDialog::OnFilterChanged(int id) {
    current_filter = static_cast<FilterType>(id);
    ApplyFilterAndSearch(false);
}

void LogViewerDialog::OnComponentChanged(int) {
    ApplyFilterAndSearch(false);
}

void LogViewerDialog::OnSearchTextChanged(const QString&) {
    ApplyFilterAndSearch(false);
}

void LogViewerDialog::OnSearchPrev() { StepSearchMatch(false); }
void LogViewerDialog::OnSearchNext() { StepSearchMatch(true); }

void LogViewerDialog::OnToggleWrap(bool checked) {
    if (log_view) {
        log_view->setLineWrapMode(checked ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
    }
}

void LogViewerDialog::OnToggleAutoTail(bool checked) {
    if (!auto_tail_timer) return;
    if (checked) auto_tail_timer->start();
    else auto_tail_timer->stop();
}

void LogViewerDialog::OnAutoTailTick() {
    QFileInfo fi(FindActiveLogPath());
    if (fi.exists() && fi.size() != last_file_size) {
        LoadLogFile(false);
    }
}

void LogViewerDialog::OnJumpTop() {
    if (auto* sb = log_view ? log_view->verticalScrollBar() : nullptr) {
        sb->setValue(sb->minimum());
    }
}

void LogViewerDialog::OnJumpBottom() {
    if (auto* sb = log_view ? log_view->verticalScrollBar() : nullptr) {
        sb->setValue(sb->maximum());
    }
}

void LogViewerDialog::OnRefreshLog() { LoadLogFile(false); }

void LogViewerDialog::OnCopyLog() {
    const QString text = log_view->toPlainText();
    if (text.isEmpty()) return;
    if (QClipboard* clipboard = QGuiApplication::clipboard()) {
        clipboard->setText(text);
        stats_label->setText(StormLang(
            QStringLiteral("Журнал скопирован в буфер обмена"),
            QStringLiteral("Log copied to clipboard")));
    }
}

void LogViewerDialog::OnExportLog() {
    const QString dest = QFileDialog::getSaveFileName(
        this,
        StormLang(QStringLiteral("Экспорт журнала работы"), QStringLiteral("Export runtime log")),
        QDir::homePath() + QStringLiteral("/storm_switch_log.txt"),
        StormLang(QStringLiteral("Текстовые файлы (*.txt);;Все файлы (*.*)"),
                  QStringLiteral("Text files (*.txt);;All files (*.*)")));
    if (dest.isEmpty()) return;
    QFile file(dest);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream out(&file);
        out.setEncoding(QStringConverter::Utf8);
        out << log_view->toPlainText();
        file.close();
        QMessageBox::information(
            this, StormLang(QStringLiteral("Экспорт завершен"), QStringLiteral("Export complete")),
            StormLang(QStringLiteral("Журнал сохранен:\n%1"), QStringLiteral("Log saved:\n%1")).arg(dest));
    } else {
        QMessageBox::warning(
            this, StormLang(QStringLiteral("Ошибка экспорта"), QStringLiteral("Export failed")),
            StormLang(QStringLiteral("Не удалось сохранить файл:\n%1"), QStringLiteral("Failed to save:\n%1")).arg(dest));
    }
}

void LogViewerDialog::OnExportBugBundle() {
    const QString dest = QFileDialog::getSaveFileName(
        this,
        StormLang(QStringLiteral("Сохранить очищенный отчет"), QStringLiteral("Save sanitized bug bundle")),
        QDir::homePath() + QStringLiteral("/storm_switch_sanitized_log.txt"),
        StormLang(QStringLiteral("Текстовые файлы (*.txt);;Все файлы (*.*)"),
                  QStringLiteral("Text files (*.txt);;All files (*.*)")));
    if (dest.isEmpty()) return;
    const std::string sanitized = Core::BugBundleExporter::SanitizeText(
        log_view->toPlainText().toStdString());
    QFile file(dest);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        file.write(QByteArray::fromStdString(sanitized));
        file.close();
        QMessageBox::information(
            this, StormLang(QStringLiteral("Отчет сохранен"), QStringLiteral("Bundle saved")),
            StormLang(QStringLiteral("Очищенный журнал сохранен без ключей и личных путей:\n%1"),
                      QStringLiteral("Sanitized log saved without keys or user paths:\n%1")).arg(dest));
    }
}

void LogViewerDialog::OnOpenLogFolder() {
    const auto log_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::LogDir);
    const QString dir_path = QString::fromStdString(Common::FS::PathToUTF8String(log_dir));
    if (QDir(dir_path).exists()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir_path));
    }
}
