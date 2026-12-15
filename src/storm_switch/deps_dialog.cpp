// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QDesktopServices>
#include <QIcon>
#include <QPainter>
#include <cmath>
#include <QTableView>
#include <QTableWidget>
#include <QTextEdit>
#include "storm_switch/common/storm_theme.h"
#include <fmt/ranges.h>
#include "dep_hashes.h"
#include "ui_deps_dialog.h"
#include "storm_switch/deps_dialog.h"
#include "storm_switch/configuration/storm_ui_structure_helper.h"

DepsDialog::DepsDialog(QWidget* parent) : QDialog(parent), ui{std::make_unique<Ui::DepsDialog>()} {
    ui->setupUi(this);

    const QPixmap hi_logo(QStringLiteral(":/img/storm_switch.png"));
    if (!hi_logo.isNull()) {
        ui->labelLogo->setPixmap(hi_logo.scaled(176, 176, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    } else {
        const QIcon app_logo = QApplication::windowIcon();
        if (!app_logo.isNull()) {
            ui->labelLogo->setPixmap(app_logo.pixmap(176, 176));
        }
    }

    struct ProjectEntry {
        QString name;
        QString url;
        QString desc;
    };

    setWindowTitle(tr("STORM SWITCH Dependencies and Components"));
    ui->labelEden->setText(
        QStringLiteral("<html><head/><body><p><span style=\"font-size:28pt;\">%1</span></p></body></html>")
            .arg(tr("STORM SWITCH Dependencies")));
    ui->labelInfo->setText(
        QStringLiteral("<html><head/><body><p>%1</p></body></html>")
            .arg(tr("Open-source projects and libraries used in STORM SWITCH")));

    const std::vector<ProjectEntry> acknowledgements = {
        {tr("Eden Emulator Project and Camille LaVey"), QStringLiteral("https://git.eden-emu.dev/eden-emu/eden"), tr("Base Switch emulator fork")},
        {QStringLiteral("Nintendo Switch Emulation Heritage"), QStringLiteral("https://github.com/ReiKatari/STORM_SWITCH"), tr("Core Switch emulation architecture")},
        {QStringLiteral("Ryujinx Team"), QStringLiteral("https://ryujinx.org"), tr("FS and Horizon OS research")},
        {tr("Sudachi and Citron Projects"), QStringLiteral("https://github.com/sudachi-emu"), tr("Performance optimizations")},
        {tr("Tinfoil and Blawar"), QStringLiteral("https://tinfoil.io"), tr("NSZ/NCZ format and TitleDB database")},
        {QStringLiteral("Zstandard (zstd) / Yann Collet"), QStringLiteral("https://github.com/facebook/zstd"), tr("ZSTD compression library (Meta)")},
        {QStringLiteral("FFmpeg Project"), QStringLiteral("https://ffmpeg.org"), tr("NVDEC video and audio decoder")},
        {QStringLiteral("Dynarmic (MerryMage)"), QStringLiteral("https://github.com/merryhime/dynarmic"), tr("ARMv8 JIT recompiler")},
        {QStringLiteral("Mozilla Cubeb"), QStringLiteral("https://github.com/mozilla/cubeb"), tr("Cross-platform audio")},
        {tr("Qt Project and The Qt Company"), QStringLiteral("https://www.qt.io"), tr("Qt6 graphical user interface")},
        {tr("Vulkan SDK and LunarG"), QStringLiteral("https://vulkan.lunarg.com"), tr("Vulkan graphics API")},
    };

    const int total_rows = static_cast<int>(acknowledgements.size() + Common::dep_hashes.size());
    ui->tableDeps->setRowCount(total_rows);

    QStringList labels;
    labels << tr("Project / Dependency") << tr("Purpose / Version");

    ui->tableDeps->setHorizontalHeaderLabels(labels);
    ui->tableDeps->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeMode::Interactive);
    ui->tableDeps->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeMode::Stretch);
    ui->tableDeps->horizontalHeader()->setMinimumSectionSize(180);
    ui->tableDeps->setColumnWidth(0, 290);

    int row = 0;
    for (const auto& ack : acknowledgements) {
        std::string link = fmt::format("<a href=\"{}\"><b>{}</b></a>", ack.url.toStdString(), ack.name.toStdString());
        QTableWidgetItem* nameItem = new QTableWidgetItem(QString::fromStdString(link));
        QTableWidgetItem* descItem = new QTableWidgetItem(ack.desc);

        ui->tableDeps->setItem(row, 0, nameItem);
        ui->tableDeps->setItem(row, 1, descItem);
        row++;
    }

    for (std::size_t i = 0; i < Common::dep_hashes.size(); ++i) {
        const std::string name = Common::dep_names.at(i);
        const std::string sha = Common::dep_hashes.at(i);
        const std::string url = Common::dep_urls.at(i);

        std::string dependency = fmt::format("<a href=\"{}\">{}</a>", url, name);

        QTableWidgetItem* nameItem = new QTableWidgetItem(QString::fromStdString(dependency));
        QTableWidgetItem* shaItem = new QTableWidgetItem(QString::fromStdString(sha));

        ui->tableDeps->setItem(row, 0, nameItem);
        ui->tableDeps->setItem(row, 1, shaItem);
        row++;
    }

    ui->tableDeps->setItemDelegateForColumn(0, new LinkItemDelegate(this));
    StormUI::StructureEngine::ModernizeForm(this);
    StormUI::StructureEngine::InstallEscDismiss(this);
}

DepsDialog::~DepsDialog() = default;

LinkItemDelegate::LinkItemDelegate(QObject* parent) : QStyledItemDelegate(parent) {}

void LinkItemDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option,
                             const QModelIndex& index) const {
    auto options = option;
    initStyleOption(&options, index);

    const QString html = options.text;
    options.text.clear();
    const QStyle* style = options.widget ? options.widget->style() : QApplication::style();
    QApplication::style()->drawControl(QStyle::CE_ItemViewItem, &options, painter, options.widget);

    const StormTheme::Palette pal = StormTheme::GetThemePalette();
    QTextDocument doc;
    doc.setDefaultFont(options.font);
    doc.setDefaultStyleSheet(QStringLiteral("a { color: %1; text-decoration: underline; }").arg(pal.accent));
    doc.setHtml(html);

    const QRect text_rect = style->subElementRect(QStyle::SE_ItemViewItemText, &options, options.widget);
    doc.setTextWidth(text_rect.width());

    painter->save();
    painter->translate(text_rect.topLeft());
    painter->setClipRect(QRectF(0, 0, text_rect.width(), text_rect.height()));
    doc.drawContents(painter, QRectF(0, 0, text_rect.width(), text_rect.height()));
    painter->restore();
}

QSize LinkItemDelegate::sizeHint(const QStyleOptionViewItem& option,
                                 const QModelIndex& index) const {
    QStyleOptionViewItem options = option;
    initStyleOption(&options, index);

    const StormTheme::Palette pal = StormTheme::GetThemePalette();
    QTextDocument doc;
    doc.setDefaultFont(options.font);
    doc.setDefaultStyleSheet(QStringLiteral("a { color: %1; text-decoration: underline; }").arg(pal.accent));
    doc.setHtml(options.text);

    int col_width = options.rect.width();
    if (col_width <= 0) {
        if (const auto* table = qobject_cast<const QTableView*>(options.widget)) {
            col_width = table->columnWidth(index.column());
        }
    }
    if (col_width > 0) {
        doc.setTextWidth(col_width);
    }
    return QSize(static_cast<int>(std::ceil(doc.idealWidth())),
                 static_cast<int>(std::ceil(doc.size().height())) + 6);
}

bool LinkItemDelegate::editorEvent(QEvent* event, QAbstractItemModel* model,
                                   const QStyleOptionViewItem& option, const QModelIndex& index) {
    if (event->type() == QEvent::MouseButtonRelease) {
        QMouseEvent* mouseEvent = static_cast<QMouseEvent*>(event);
        if (mouseEvent->button() == Qt::LeftButton) {
            QString html = index.data(Qt::DisplayRole).toString();
            QTextDocument doc;
            doc.setHtml(html);
            doc.setTextWidth(option.rect.width());

            // this is kinda silly but it werks
            QAbstractTextDocumentLayout* layout = doc.documentLayout();

            QPoint pos = mouseEvent->pos() - option.rect.topLeft();
            int charPos = layout->hitTest(pos, Qt::ExactHit);

            if (charPos >= 0) {
                QTextCursor cursor(&doc);
                cursor.setPosition(charPos);

                QTextCharFormat format = cursor.charFormat();

                if (format.isAnchor()) {
                    QString href = format.anchorHref();
                    if (!href.isEmpty()) {
                        QDesktopServices::openUrl(QUrl(href));
                        return true;
                    }
                }
            }
        }
    }
    return QStyledItemDelegate::editorEvent(event, model, option, index);
}
