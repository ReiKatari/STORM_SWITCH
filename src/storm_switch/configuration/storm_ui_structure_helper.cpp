// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/configuration/storm_ui_structure_helper.h"
#include <algorithm>
#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QSpinBox>
#include <QTabBar>
#include <QTableWidget>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QAbstractButton>
#include "storm_switch/common/storm_design_engine.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"

namespace StormUI {

CardStyleOptions::CardStyleOptions() {
    const auto pal = StormTheme::GetThemePalette();
    card_bg = pal.card;
    border_color = pal.border;
    accent_color = pal.accent;
}


// -----------------------------------------------------------------------------
// EscDismissFilter (Law 16 + DEF-047 strict LIFO StormModalStack)
// -----------------------------------------------------------------------------
namespace {
std::vector<QPointer<QDialog>>& StormModalStack() {
    static std::vector<QPointer<QDialog>> s_stack;
    return s_stack;
}
void PruneModalStack(std::vector<QPointer<QDialog>>& st) {
    st.erase(std::remove_if(st.begin(), st.end(),
                            [](const QPointer<QDialog>& d) { return d.isNull(); }),
             st.end());
}
} // namespace

EscDismissFilter::EscDismissFilter(QDialog* target_dialog)
    : QObject(target_dialog), m_dialog(target_dialog) {
    if (m_dialog) {
        auto& st = StormModalStack();
        PruneModalStack(st);
        if (std::find(st.begin(), st.end(), m_dialog) == st.end()) {
            st.push_back(m_dialog);
        }
    }
}

bool EscDismissFilter::eventFilter(QObject* obj, QEvent* event) {
    if (event->type() == QEvent::Show && m_dialog) {
        auto& st = StormModalStack();
        PruneModalStack(st);
        st.erase(std::remove(st.begin(), st.end(), m_dialog), st.end());
        st.push_back(m_dialog);
    } else if ((event->type() == QEvent::Hide || event->type() == QEvent::Close) && m_dialog) {
        auto& st = StormModalStack();
        PruneModalStack(st);
        st.erase(std::remove(st.begin(), st.end(), m_dialog), st.end());
    } else if (event->type() == QEvent::KeyPress) {
        auto* key_event = static_cast<QKeyEvent*>(event);
        if (key_event->key() == Qt::Key_Escape) {
            if (QWidget::keyboardGrabber() != nullptr) {
                return false;
            }
            if (auto* le = qobject_cast<QLineEdit*>(obj)) {
                if (!le->text().isEmpty()) {
                    le->clear();
                    return true;
                }
            }
            auto& st = StormModalStack();
            PruneModalStack(st);
            QDialog* top_visible = nullptr;
            for (auto it = st.rbegin(); it != st.rend(); ++it) {
                if (*it && (*it)->isVisible()) {
                    top_visible = it->data();
                    break;
                }
            }
            if (m_dialog && (!top_visible || top_visible == m_dialog)) {
                m_dialog->reject();
                return true;
            }
        }
    }
    return QObject::eventFilter(obj, event);
}

// -----------------------------------------------------------------------------
// StructureEngine
// -----------------------------------------------------------------------------
void StructureEngine::ModernizeForm(QWidget* container, const CardStyleOptions& options) {
    if (!container || container->property("_stormModernized").toBool()) return;
    container->setProperty("_stormModernized", true);

    // Single-pass traversal across all child widgets (replaces 9 separate findChildren walks)
    const auto all_widgets = container->findChildren<QWidget*>();
    for (auto* w : all_widgets) {
        if (auto* gb = qobject_cast<QGroupBox*>(w)) {
            StyleAsVolumetricCard(gb, options);
        } else if (auto* sa = qobject_cast<QScrollArea*>(w)) {
            EnforceScrollMargins(sa, 18);
        } else if (auto* le = qobject_cast<QLineEdit*>(w)) {
            if (le->minimumHeight() < 30) {
                le->setMinimumHeight(30);
            }
            le->setProperty("stormCapsule", true);
            le->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        } else if (auto* cb = qobject_cast<QComboBox*>(w)) {
            if (cb->minimumHeight() < 30) {
                cb->setMinimumHeight(30);
            }
            cb->setProperty("stormCapsule", true);
            if (auto* inner_le = cb->lineEdit()) {
                inner_le->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            }
        } else if (auto* sb = qobject_cast<QSpinBox*>(w)) {
            if (sb->minimumHeight() < 30) {
                sb->setMinimumHeight(30);
            }
            sb->setProperty("stormCapsule", true);
            sb->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            if (auto* inner_le = sb->findChild<QLineEdit*>()) {
                inner_le->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            }
        } else if (auto* dsb = qobject_cast<QDoubleSpinBox*>(w)) {
            if (dsb->minimumHeight() < 30) {
                dsb->setMinimumHeight(30);
            }
            dsb->setProperty("stormCapsule", true);
            dsb->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            if (auto* inner_le = dsb->findChild<QLineEdit*>()) {
                inner_le->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            }
        } else if (auto* lbl = qobject_cast<QLabel*>(w)) {
            const QString txt = lbl->text().trimmed();
            if (txt.length() > 36 || txt.contains(QLatin1Char('\n'))) {
                lbl->setWordWrap(true);
            }
            if (txt.endsWith(QLatin1Char(':')) && !txt.contains(QLatin1Char('<')) &&
                !lbl->property("stormSectionSubtitle").toBool()) {
                lbl->setProperty("hvFieldLabel", true);
                QFont lf = lbl->font();
                if (!lf.bold()) {
                    lf.setBold(true);
                    lbl->setFont(lf);
                }
            }
        } else if (qobject_cast<QTableView*>(w) || qobject_cast<QTreeView*>(w)) {
            ModernizeDataView(w);
        }
    }

    // Ensure all QPushButtons have enough horizontal width for bold/default rendering
    StormDesign::EnsureDialogButtonsFit(container);
}

void StructureEngine::StyleAsVolumetricCard(QGroupBox* box, const CardStyleOptions& options) {
    if (!box) return;
    box->setProperty("stormCard", true);

    QFont f = box->font();
    f.setBold(true);
    box->setFont(f);

    if (box->property("stormCompactGroup").toBool()) {
        return;
    }

    if (auto* lay = box->layout()) {
        lay->setContentsMargins(options.inner_padding, options.top_margin, options.inner_padding, options.inner_padding);
        lay->setSpacing(options.row_spacing);
    }
}

QGroupBox* StructureEngine::CreateVolumetricCard(const QString& title, const QString& icon_glyph,
                                                 QWidget* parent, const CardStyleOptions& options) {
    auto* box = new QGroupBox(parent);
    QString full_title = icon_glyph.isEmpty() ? title : (icon_glyph + QStringLiteral("  ") + title);
    box->setTitle(full_title);
    StyleAsVolumetricCard(box, options);
    return box;
}

QWidget* StructureEngine::CreateSectionHeader(const QString& title, const QString& subtitle,
                                              const QString& badge_text, QWidget* parent) {
    auto* container = new QWidget(parent);
    auto* lay = new QVBoxLayout(container);
    lay->setContentsMargins(0, 4, 0, 8);
    lay->setSpacing(2);

    auto* top_row = new QWidget(container);
    auto* top_lay = new QHBoxLayout(top_row);
    top_lay->setContentsMargins(0, 0, 0, 0);
    top_lay->setSpacing(8);

    auto* lbl_title = new QLabel(title, top_row);
    QFont f = lbl_title->font();
    f.setBold(true);
    f.setPointSize(f.pointSize() + 1);
    lbl_title->setFont(f);
    top_lay->addWidget(lbl_title);

    if (!badge_text.isEmpty()) {
        auto* badge = new QLabel(badge_text, top_row);
        badge->setObjectName(QStringLiteral("StormSectionBadge"));
        badge->setProperty("stormSectionBadge", true);
        top_lay->addWidget(badge);
    }
    top_lay->addStretch();
    lay->addWidget(top_row);

    if (!subtitle.isEmpty()) {
        auto* lbl_sub = new QLabel(subtitle, container);
        lbl_sub->setObjectName(QStringLiteral("StormSectionSubtitle"));
        lbl_sub->setProperty("stormSectionSubtitle", true);
        lbl_sub->setWordWrap(true);
        lay->addWidget(lbl_sub);
    }

    return container;
}

void StructureEngine::ModernizeDataView(QWidget* table_or_tree) {
    if (!table_or_tree) return;
    table_or_tree->setProperty("stormTable", true);

    if (auto* tv = qobject_cast<QTableView*>(table_or_tree)) {
        tv->setAlternatingRowColors(true);
        tv->setShowGrid(true);
        if (auto* h = tv->horizontalHeader()) {
            h->setDefaultAlignment(Qt::AlignCenter);
            h->setHighlightSections(false);
            h->setMinimumSectionSize(32);
            QFont hf = h->font();
            hf.setBold(true);
            h->setFont(hf);
        }
        // A-10: QTableCornerButton::section is already styled by the global/dialog QSS.
    } else if (auto* trv = qobject_cast<QTreeView*>(table_or_tree)) {
        trv->setAlternatingRowColors(true);
        if (auto* h = trv->header()) {
            h->setDefaultAlignment(Qt::AlignCenter);
            h->setHighlightSections(false);
            h->setMinimumSectionSize(32);
            QFont hf = h->font();
            hf.setBold(true);
            h->setFont(hf);
        }
    }
}

void StructureEngine::InstallEscDismiss(QDialog* dialog) {
    if (!dialog) return;
    auto* filter = new EscDismissFilter(dialog);
    dialog->installEventFilter(filter);
    const auto line_edits = dialog->findChildren<QLineEdit*>();
    for (auto* le : line_edits) {
        le->installEventFilter(filter);
    }
}

void StructureEngine::EnforceScrollMargins(QScrollArea* scroll_area, int min_margin_px) {
    if (!scroll_area) return;
    scroll_area->setWidgetResizable(true);
    scroll_area->setFrameShape(QFrame::NoFrame);
    scroll_area->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll_area->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);

    if (auto* w = scroll_area->widget()) {
        if (auto* lay = w->layout()) {
            QMargins m = lay->contentsMargins();
            lay->setContentsMargins(m.left(), m.top(), std::max(m.right(), min_margin_px), std::max(m.bottom(), 16));
            lay->setSpacing(std::max(lay->spacing(), 8));
        }
    }
}

// -----------------------------------------------------------------------------
// LiveFilterEngine
// -----------------------------------------------------------------------------
LiveFilterEngine::LiveFilterEngine(QLineEdit* search_edit, QListWidget* selector_list,
                                   QWidget* pages_host, QObject* parent)
    : QObject(parent), m_search_edit(search_edit), m_selector_list(selector_list),
      m_pages_host(pages_host) {
    if (m_search_edit) {
        connect(m_search_edit, &QLineEdit::textChanged, this, &LiveFilterEngine::OnSearchTextChanged);
    }
}

void LiveFilterEngine::RebuildIndex() {
    m_indexed_items.clear();
    if (!m_selector_list || !m_pages_host) return;

    for (int r = 0; r < m_selector_list->count(); ++r) {
        auto* item = m_selector_list->item(r);
        if (!m_original_tab_names.contains(r)) {
            m_original_tab_names.insert(r, item->text());
        }
    }
}

void LiveFilterEngine::OnSearchTextChanged(const QString& query) {
    const QString q = query.trimmed();
    if (!m_selector_list) return;

    if (q.isEmpty()) {
        ClearSearch();
        return;
    }

    const QStringList tokens = q.split(QLatin1Char(' '), Qt::SkipEmptyParts);

    int total_matches = 0;
    int matching_tabs_count = 0;
    int first_matching_row = -1;

    for (int r = 0; r < m_selector_list->count(); ++r) {
        auto* item = m_selector_list->item(r);
        const QString orig_name = m_original_tab_names.value(r, item->text());
        int cat_matches = 0;

        const auto tabs = qvariant_cast<QList<QWidget*>>(item->data(Qt::UserRole));
        for (auto* tab : tabs) {
            if (!tab) continue;
            for (auto* w : tab->findChildren<QWidget*>()) {
                if (w->objectName() != QStringLiteral("StormSettingRow") && !w->property("stormSettingRow").toBool()) {
                    continue;
                }
                QString text_blob = w->toolTip();
                for (const auto* lbl : w->findChildren<QLabel*>()) {
                    text_blob += QLatin1Char(' ') + lbl->text();
                }
                for (const auto* cb : w->findChildren<QCheckBox*>()) {
                    text_blob += QLatin1Char(' ') + cb->text();
                }

                bool matches = true;
                for (const auto& tok : tokens) {
                    if (!text_blob.contains(tok, Qt::CaseInsensitive)) {
                        matches = false;
                        break;
                    }
                }
                w->setVisible(matches);
                if (matches) {
                    cat_matches++;
                }
            }
        }

        if (cat_matches > 0) {
            item->setText(orig_name + QStringLiteral(" (%1)").arg(cat_matches));
            matching_tabs_count++;
            total_matches += cat_matches;
            if (first_matching_row == -1) {
                first_matching_row = r;
            }
        } else {
            item->setText(orig_name);
        }
    }

    // Auto-switch to category containing matches per Item 16
    if (first_matching_row != -1 && m_selector_list->currentRow() != first_matching_row) {
        m_selector_list->setCurrentRow(first_matching_row);
    }

    emit SearchMatchStats(total_matches, matching_tabs_count);
}

void LiveFilterEngine::ClearSearch() {
    if (!m_selector_list) return;
    for (int r = 0; r < m_selector_list->count(); ++r) {
        if (m_original_tab_names.contains(r)) {
            m_selector_list->item(r)->setText(m_original_tab_names.value(r));
        }
        const auto tabs = qvariant_cast<QList<QWidget*>>(m_selector_list->item(r)->data(Qt::UserRole));
        for (auto* tab : tabs) {
            if (!tab) continue;
            for (auto* w : tab->findChildren<QWidget*>()) {
                if (w->objectName() == QStringLiteral("StormSettingRow") || w->property("stormSettingRow").toBool()) {
                    w->setVisible(true);
                }
            }
        }
    }
}

// -----------------------------------------------------------------------------
// PerGameOverrideManager
// -----------------------------------------------------------------------------
PerGameOverrideManager::PerGameOverrideManager(QWidget* per_game_dialog, QTabWidget* tab_widget,
                                               QListWidget* selector_list, QObject* parent)
    : QObject(parent), m_dialog(per_game_dialog), m_tab_widget(tab_widget),
      m_selector_list(selector_list) {}

QWidget* PerGameOverrideManager::CreateGameHeaderCard(quint64 title_id, const QString& title,
                                                     const QString& version, const QString& play_time,
                                                     const QString& file_path, const QPixmap& icon,
                                                     QWidget* parent) {
    auto* card = new QGroupBox(parent);
    card->setObjectName(QStringLiteral("BentoGameHeaderCard"));
    card->setProperty("stormHeroCard", true);

    auto* root_lay = new QHBoxLayout(card);
    root_lay->setContentsMargins(14, 14, 14, 14);
    root_lay->setSpacing(14);

    // Rounded Game Icon (128x128)
    auto* icon_label = new QLabel(card);
    icon_label->setFixedSize(128, 128);
    const int icon_dim = 128;
    QPixmap rounded_icon(icon_dim, icon_dim);
    rounded_icon.fill(Qt::transparent);
    {
        QPainter painter(&rounded_icon);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        QPainterPath path;
        path.addRoundedRect(0, 0, icon_dim, icon_dim, 14, 14);
        painter.setClipPath(path);
        painter.drawPixmap(0, 0, icon.scaled(icon_dim, icon_dim, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
    }
    icon_label->setPixmap(rounded_icon);
    root_lay->addWidget(icon_label);

    // Metadata & Title Layout
    auto* info_lay = new QVBoxLayout();
    info_lay->setContentsMargins(0, 0, 0, 0);
    info_lay->setSpacing(6);

    auto* title_lbl = new QLabel(title, card);
    title_lbl->setObjectName(QStringLiteral("StormGameTitle"));
    title_lbl->setProperty("stormGameTitle", true);
    QFont tf = title_lbl->font();
    tf.setBold(true);
    tf.setPointSize(13);
    title_lbl->setFont(tf);
    title_lbl->setWordWrap(true);
    info_lay->addWidget(title_lbl);

    // Pills row: TitleID, Version, Playtime
    auto* pills_row = new QWidget(card);
    auto* pills_lay = new QHBoxLayout(pills_row);
    pills_lay->setContentsMargins(0, 0, 0, 0);
    pills_lay->setSpacing(8);

    auto create_pill = [pills_row](const QString& text, const QString& tooltip = QString()) {
        auto* btn = new QPushButton(text, pills_row);
        btn->setObjectName(QStringLiteral("StormGamePill"));
        btn->setProperty("stormGamePill", true);
        btn->setCursor(Qt::PointingHandCursor);
        if (!tooltip.isEmpty()) btn->setToolTip(tooltip);
        return btn;
    };

    const QString tid_str = QStringLiteral("%1").arg(title_id, 16, 16, QLatin1Char('0')).toUpper();
    auto* tid_btn = create_pill(QStringLiteral("TID: ") + tid_str,
                                StormLang(QStringLiteral("Нажмите, чтобы скопировать Title ID"),
                                          QStringLiteral("Click to copy Title ID")));
    connect(tid_btn, &QPushButton::clicked, [tid_str]() {
        QApplication::clipboard()->setText(tid_str);
    });
    pills_lay->addWidget(tid_btn);

    // J-13: Display pure version number without leading 'v'/'V' prefix.
    QString clean_version = version.trimmed();
    while (clean_version.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
        clean_version.remove(0, 1);
        clean_version = clean_version.trimmed();
    }
    auto* ver_btn = create_pill(clean_version,
                                StormLang(QStringLiteral("Версия игры"), QStringLiteral("Game version")));
    pills_lay->addWidget(ver_btn);

    if (!play_time.isEmpty()) {
        auto* time_btn = create_pill(play_time,
                                     StormLang(QStringLiteral("Общее время в игре"), QStringLiteral("Total Playtime")));
        pills_lay->addWidget(time_btn);
    }
    pills_lay->addStretch();
    info_lay->addWidget(pills_row);

    root_lay->addLayout(info_lay);
    return card;
}

void PerGameOverrideManager::RefreshOverrideBadges() {
    if (!m_tab_widget) return;
    int total_overrides = 0;

    for (int i = 0; i < m_tab_widget->count(); ++i) {
        QWidget* page = m_tab_widget->widget(i);
        if (!page) continue;
        int tab_overrides = 0;

        for (auto* w : page->findChildren<QWidget*>()) {
            if (w->property("stormOverrideRow").toBool()) {
                tab_overrides++;
            }
        }
        total_overrides += tab_overrides;
    }

    emit OverridesChanged(total_overrides);
}

void PerGameOverrideManager::ResetCurrentTabOverrides() {
    // Handled in ConfigurePerGame tab configuration reload
}

void PerGameOverrideManager::ResetAllGameOverrides() {
    // Handled in ConfigurePerGame dialog configuration reload
}

} // namespace StormUI
