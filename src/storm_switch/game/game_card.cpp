// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cmath>
#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QPixmapCache>

#include "game_card.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/game_list/game_list_p.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"
#include "storm_switch/game/game_cache.h"
#include "storm_switch/storm_catalog_cache.h"

namespace {

QPixmap BuildRoundedCoverPixmap(const QPixmap& src, int cover_w, int cover_h, qreal dpr) {
    const int px_w = std::max(1, static_cast<int>(std::round(cover_w * dpr)));
    const int px_h = std::max(1, static_cast<int>(std::round(cover_h * dpr)));
    QPixmap out(px_w, px_h);
    out.setDevicePixelRatio(dpr);
    out.fill(Qt::transparent);

    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    QPainterPath clip;
    clip.addRoundedRect(QRectF(0.0, 0.0, cover_w, cover_h), 8.0, 8.0);
    p.setClipPath(clip);

    p.fillRect(QRect(0, 0, cover_w, cover_h), QColor(15, 20, 32));
    if (!src.isNull()) {
        const QPixmap scaled = src.scaled(px_w, px_h, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        const qreal draw_w = scaled.width() / scaled.devicePixelRatioF();
        const qreal draw_h = scaled.height() / scaled.devicePixelRatioF();
        const QRectF dst((cover_w - draw_w) * 0.5, (cover_h - draw_h) * 0.5, draw_w, draw_h);
        p.drawPixmap(dst, scaled, QRectF(scaled.rect()));
    }

    // Subtle top & bottom gradient scrims so corner badges stay crisp on bright covers
    QLinearGradient top_scrim(0.0, 0.0, 0.0, 32.0);
    top_scrim.setColorAt(0.0, QColor(8, 12, 22, 130));
    top_scrim.setColorAt(1.0, QColor(8, 12, 22, 0));
    p.fillRect(QRectF(0.0, 0.0, cover_w, 32.0), top_scrim);

    QLinearGradient bot_scrim(0.0, cover_h - 30.0, 0.0, cover_h);
    bot_scrim.setColorAt(0.0, QColor(8, 12, 22, 0));
    bot_scrim.setColorAt(1.0, QColor(8, 12, 22, 145));
    p.fillRect(QRectF(0.0, cover_h - 30.0, cover_w, 30.0), bot_scrim);

    return out;
}

} // namespace

GameCard::GameCard(QObject* parent) : QStyledItemDelegate{parent} {
    setObjectName(QStringLiteral("GameCard"));
}

void GameCard::paint(QPainter* painter, const QStyleOptionViewItem& option,
                     const QModelIndex& index) const {
    if (!index.isValid())
        return;

    painter->save();
    painter->setClipRect(option.rect);
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::SmoothPixmapTransform, true);

    constexpr int cardCornerRadius = 9;
    const QRect cardRect = getCardRect(option, index);

    const auto pal = StormTheme::GetThemePalette();
    QColor backgroundColor = QColor(pal.card);
    QColor borderColor = QColor(pal.border);
    QColor textColor = QColor(pal.textPrimary);

    const bool is_selected = (option.state & QStyle::State_Selected);
    const bool is_hovered = (option.state & QStyle::State_MouseOver);

    if (is_selected) {
        backgroundColor = QColor(pal.itemSelected);
        borderColor = QColor(pal.accent);
        textColor = QColor(pal.textPrimary);
    } else if (is_hovered) {
        backgroundColor = QColor(pal.itemHover);
        borderColor = QColor(pal.accentHover.isEmpty() ? pal.accent : pal.accentHover);
    }

    // 1. Card container background & border
    painter->setBrush(backgroundColor);
    painter->setPen(QPen(borderColor, is_selected ? 2 : 1));
    painter->drawRoundedRect(cardRect, cardCornerRadius, cardCornerRadius);

    const u32 icon_size = std::clamp<u32>(std::max<u32>(UISettings::values.game_icon_size.GetValue(), 152u), 152u, 256u);
    const u64 program_id = index.data(GameListItemPath::ProgramIdRole).toULongLong();
    const QString full_path = index.data(GameListItemPath::FullPathRole).toString();
    QString canon_path = index.data(GameListItemPath::CanonicalPathRole).toString();
    if (canon_path.isEmpty()) {
        canon_path = full_path;
    }

    const qreal dpr = std::max<qreal>(
        1.0, (painter->device() != nullptr) ? painter->device()->devicePixelRatioF() : 1.0);
    const int cover_w = static_cast<int>(icon_size);
    const int cover_h = static_cast<int>(icon_size);
    const int target_px = static_cast<int>(std::round(cover_w * dpr));
    const int dpr_cent = static_cast<int>(std::round(dpr * 100.0));

    // 2. Cached DPR-scaled rounded cover pixmap (never calls model->setData() inside paint!)
    const QString card_cache_key = QStringLiteral("storm_card_%1_%2_%3x%4_d%5")
                                       .arg(program_id, 16, 16, QLatin1Char('0'))
                                       .arg(qHash(canon_path))
                                       .arg(cover_w)
                                       .arg(cover_h)
                                       .arg(dpr_cent);
    QPixmap rounded_cover;
    if (!QPixmapCache::find(card_cache_key, &rounded_cover)) {
        QPixmap src_pix;
        if (program_id != 0) {
            GameCoverLoader::Instance().TryGetCover(program_id, target_px, &src_pix);
        }
        if (src_pix.isNull()) {
            const QByteArray raw_icon = index.data(GameListItemPath::RawIconRole).toByteArray();
            if (!raw_icon.isEmpty()) {
                QImage img;
                if (img.loadFromData(raw_icon)) {
                    src_pix = QPixmap::fromImage(img);
                }
            }
        }
        if (src_pix.isNull()) {
            const QPixmap model_pix = index.data(GameListItemPath::ScaledPixmapRole).value<QPixmap>();
            if (!model_pix.isNull() &&
                std::max(model_pix.width(), model_pix.height()) >= std::min(target_px, 128)) {
                src_pix = model_pix;
            }
        }
        if (!src_pix.isNull()) {
            rounded_cover = BuildRoundedCoverPixmap(src_pix, cover_w, cover_h, dpr);
            QPixmapCache::insert(card_cache_key, rounded_cover);
        } else if (program_id != 0 && option.widget && option.widget->isVisible()) {
            const QString icon_path = index.data(GameListItemPath::IconPathRole).toString();
            GameCoverLoader::Instance().RequestCover(
                program_id, icon_path, static_cast<int>(icon_size),
                QPersistentModelIndex(index), const_cast<QAbstractItemModel*>(index.model()), dpr);
        }
    }

    const QRect iconRect = {
        cardRect.left() + (cardRect.width() - cover_w) / 2,
        cardRect.top() + cardMargin,
        cover_w,
        cover_h
    };

    if (!rounded_cover.isNull()) {
        painter->drawPixmap(iconRect, rounded_cover);
    } else {
        // Sleek placeholder when cover is loading
        painter->save();
        QPainterPath clip_path;
        clip_path.addRoundedRect(iconRect, 8, 8);
        painter->setClipPath(clip_path);
        painter->setBrush(QColor(pal.surface));
        painter->setPen(Qt::NoPen);
        painter->drawRect(iconRect);

        painter->setPen(QColor(pal.textSecondary));
        QFont ph_font = option.font;
        ph_font.setBold(true);
        ph_font.setPixelSize(12);
        painter->setFont(ph_font);
        painter->drawText(iconRect, Qt::AlignCenter, QStringLiteral("STORM"));
        painter->restore();
    }

    // 3. BADGES (strictly clipped inside iconRect so badges never bleed across neighboring cards)
    painter->save();
    QPainterPath badge_clip;
    badge_clip.addRoundedRect(iconRect, 8, 8);
    painter->setClipPath(badge_clip);

    // Version badge (bottom-left): e.g. "1.0.0 · 131072" or "1.0.0"
    QString ver_badge = index.data(GameListItemPath::VersionRole).toString().trimmed();
    while (ver_badge.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
        ver_badge.remove(0, 1);
    }
    ver_badge = ver_badge.trimmed();
    if (ver_badge.isEmpty() || ver_badge == QStringLiteral("0")) {
        ver_badge = QStringLiteral("1.0.0");
    }
    const QString clean_ver = ver_badge;
    const u64 int_ver = index.data(GameListItemPath::InternalVersionRole).toULongLong();
    if (int_ver > 0) {
        ver_badge.append(QStringLiteral(" · %1").arg(int_ver));
    }
    const int version_badge_h = DrawVersionBadge(painter, iconRect, ver_badge);

    // Update Available Badge (top-right)
    bool has_update = index.data(GameListItemPath::HasUpdateBadgeRole).toBool();
    if (!has_update && program_id != 0) {
        has_update = StormCatalogCache::Instance().HasUpdate(program_id, clean_ver);
    }
    if (has_update) {
        DrawUpdateBadge(painter, iconRect);
    }

    // Language / Mod Badge (top-left): e.g. "MOD - M. RUS", "MOD - RUS", "MOD - ENG"
    QString lang_mod_badge = index.data(GameListItemPath::LangModBadgeRole).toString().trimmed();
    if (lang_mod_badge.isEmpty() && !full_path.isEmpty()) {
        lang_mod_badge = GameListItemPath::ExtractLangModBadge(full_path, QString{});
    }
    int next_top_left_y = iconRect.top() + 5;
    if (!lang_mod_badge.isEmpty()) {
        const int max_mod_w = has_update ? std::max(56, iconRect.width() - 80) : (iconRect.width() - 10);
        const int mod_h = DrawLangModBadge(painter, iconRect, lang_mod_badge, max_mod_w);
        next_top_left_y += mod_h + 3;
    }

    // "Own Profile" Badge (top-left, cleanly stacked below MOD badge if both are present)
    const bool has_custom_config = index.data(GameListItemPath::HasCustomConfigRole).toBool();
    if (has_custom_config) {
        DrawGearBadge(painter, iconRect, next_top_left_y);
    }

    // Addon Summary Badge (bottom-right): e.g. "1G+1U", "+1 UPD", "+2 DLC"
    QString addon_text = index.data(GameListItemPath::AddonSummaryRole).toString().trimmed();
    if (addon_text.isEmpty()) {
        const int addon_count = index.data(GameListItemPath::AddonCountRole).toInt();
        if (addon_count > 0) {
            addon_text = QStringLiteral("+%1 DLC").arg(addon_count);
        }
    }
    if (!addon_text.isEmpty()) {
        DrawDlcBadge(painter, iconRect, addon_text);
    }

    // Switch 2 Platform Badge (dynamically scaled and anchored above version badge)
    const int platform = index.data(GameListItemPath::PlatformRole).toInt();
    if (platform == 1) {
        DrawSwitch2Badge(painter, iconRect, version_badge_h);
    }

    painter->restore();

    // 4. STORM HYPER VELVET 2.0.0: Up to 3 lines wrapped strictly by full words (zero ellipsis/splits)
    if (UISettings::values.show_game_name.GetValue()) {
        QRect textRect = cardRect;
        textRect.setTop(iconRect.bottom() + 4);
        textRect.adjust(4, 0, -4, -3);

        QString full_title = index.data(Qt::DisplayRole).toString().split(QLatin1Char('\n')).first().trimmed();

        painter->setPen(textColor);
        QFont font = option.font;
        font.setBold(true);
        font.setPixelSize(std::clamp(static_cast<int>(std::round(std::sqrt(static_cast<double>(icon_size)))), 11, 14));
        painter->setFont(font);

        QFontMetrics fm(font);
        const int line_h = fm.lineSpacing();
        const int max_w = std::max(24, textRect.width());

        QStringList wrapped_lines;
        const QStringList words = full_title.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        QString current;
        for (int i = 0; i < words.size(); ++i) {
            const QString& w = words[i];
            const QString cand = current.isEmpty() ? w : (current + QLatin1Char(' ') + w);
            if (fm.horizontalAdvance(cand) <= max_w || current.isEmpty()) {
                current = cand;
            } else {
                wrapped_lines.append(current);
                if (wrapped_lines.size() >= 2) {
                    QString last_line;
                    for (int j = i; j < words.size(); ++j) {
                        if (!last_line.isEmpty()) last_line += QLatin1Char(' ');
                        last_line += words[j];
                    }
                    wrapped_lines.append(last_line);
                    current.clear();
                    break;
                }
                current = w;
            }
        }
        if (!current.isEmpty() && wrapped_lines.size() < 3) {
            wrapped_lines.append(current);
        }
        if (wrapped_lines.isEmpty() && !full_title.isEmpty()) {
            wrapped_lines.append(full_title);
        }

        const int line_count = std::min(3, static_cast<int>(wrapped_lines.size()));
        const int total_text_h = line_h * line_count;
        const int start_y = textRect.top() + std::max(0, (textRect.height() - total_text_h) / 2);
        for (int l = 0; l < line_count; ++l) {
            const QRect lr(textRect.left(), start_y + l * line_h, textRect.width(), line_h);
            painter->drawText(lr, Qt::AlignHCenter | Qt::AlignVCenter, wrapped_lines[l]);
        }
    }

    painter->restore();
}

int GameCard::DrawVersionBadge(QPainter* painter, const QRect& iconRect, const QString& version) const {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    QString text = version.trimmed();
    while (text.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
        text.remove(0, 1);
    }
    text = text.trimmed();
    QFont badge_font = painter->font();
    badge_font.setBold(true);
    badge_font.setPixelSize(9);
    painter->setFont(badge_font);

    QFontMetrics fm(badge_font);
    const int text_w = fm.horizontalAdvance(text);
    const int badge_w = text_w + 10;
    const int badge_h = 16;

    const int badge_x = iconRect.left() + 4;
    const int badge_y = iconRect.bottom() - badge_h - 4;
    const QRect rect(badge_x, badge_y, badge_w, badge_h);

    painter->setPen(QPen(QColor(255, 255, 255, 60), 1));
    painter->setBrush(QColor(15, 23, 42, 220));
    painter->drawRoundedRect(rect, 4, 4);

    painter->setPen(QColor(52, 211, 153)); // Soft emerald
    painter->drawText(rect, Qt::AlignCenter, text);
    painter->restore();
    return badge_h;
}

int GameCard::DrawLangModBadge(QPainter* painter, const QRect& iconRect, const QString& text,
                               int max_w) const {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    QFont badge_font = painter->font();
    badge_font.setBold(true);
    badge_font.setPixelSize(iconRect.width() >= 190 ? 9 : 8);
    painter->setFont(badge_font);

    QFontMetrics fm(badge_font);
    const int avail_w = std::max(36, max_w);
    const QString shown = fm.elidedText(text.trimmed(), Qt::ElideRight, std::max(20, avail_w - 10));
    const int badge_w = std::min(avail_w, fm.horizontalAdvance(shown) + 10);
    const int badge_h = 17;
    const QRect rect(iconRect.left() + 5, iconRect.top() + 5, badge_w, badge_h);

    QColor border_col(99, 102, 241);   // Indigo default
    QColor text_col(186, 230, 253);    // Ice cyan
    const QString upper = text.toUpper();
    if (upper.contains(QStringLiteral("M. RUS")) || upper.contains(QStringLiteral("M.RUS"))) {
        border_col = QColor(168, 85, 247);  // Violet
        text_col = QColor(233, 213, 255);   // Soft lavender
    } else if (upper.contains(QStringLiteral("RUS")) || upper.endsWith(QStringLiteral(" RU"))) {
        border_col = QColor(16, 185, 129);  // Emerald
        text_col = QColor(110, 231, 183);   // Mint green
    } else if (upper.contains(QStringLiteral("ENG")) || upper.endsWith(QStringLiteral(" EN"))) {
        border_col = QColor(14, 165, 233);  // Sky blue
        text_col = QColor(125, 211, 252);   // Crisp sky
    }

    painter->setPen(QPen(border_col, 1));
    painter->setBrush(QColor(10, 14, 24, 222));
    painter->drawRoundedRect(rect, 4, 4);

    painter->setPen(text_col);
    painter->drawText(rect, Qt::AlignCenter, shown);
    painter->restore();
    return badge_h;
}

void GameCard::DrawGearBadge(QPainter* painter, const QRect& iconRect, int top_y) const {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    const QString text = StormLang(QStringLiteral("ПРОФИЛЬ"), QStringLiteral("PROFILE"));
    QFont badge_font = painter->font();
    badge_font.setBold(true);
    badge_font.setPixelSize(8);
    painter->setFont(badge_font);

    QFontMetrics fm(badge_font);
    const int text_w = fm.horizontalAdvance(text);
    const int badge_w = text_w + 10;
    const int badge_h = 16;
    const int badge_x = iconRect.left() + 5;
    const QRect rect(badge_x, top_y, badge_w, badge_h);

    const auto pal = StormTheme::GetThemePalette();
    QColor accent_col = QColor(pal.accent);

    // Vector pill with theme accent color indicating per-game custom profile
    painter->setPen(QPen(accent_col, 1));
    painter->setBrush(QColor(10, 14, 24, 222));
    painter->drawRoundedRect(rect, 4, 4);

    painter->setPen(accent_col);
    painter->drawText(rect, Qt::AlignCenter, text);
    painter->restore();
}

void GameCard::DrawUpdateBadge(QPainter* painter, const QRect& iconRect) const {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    const QString badge_text = StormLang(QStringLiteral("Обновление"), QStringLiteral("Update"));
    QFont badge_font = painter->font();
    badge_font.setBold(true);
    badge_font.setPixelSize(9);
    painter->setFont(badge_font);

    QFontMetrics fm(badge_font);
    const int text_w = fm.horizontalAdvance(badge_text);
    const int badge_w = text_w + 12;
    const int badge_h = 18;

    const int badge_x = iconRect.right() - badge_w - 4;
    const int badge_y = iconRect.top() + 4;
    const QRect badge_rect(badge_x, badge_y, badge_w, badge_h);

    // Harmonized Cyan jewel gradient pill with WCAG AA #FFFFFF foreground
    QLinearGradient grad(badge_rect.topLeft(), badge_rect.bottomRight());
    grad.setColorAt(0.0, QColor(14, 116, 144, 245));
    grad.setColorAt(1.0, QColor(21, 94, 117, 245));

    painter->setPen(QPen(QColor(255, 255, 255, 190), 1));
    painter->setBrush(grad);
    painter->drawRoundedRect(badge_rect, 7, 7);

    painter->setPen(QColor(255, 255, 255));
    painter->drawText(badge_rect, Qt::AlignCenter, badge_text);
    painter->restore();
}

void GameCard::DrawDlcBadge(QPainter* painter, const QRect& iconRect, int dlc_count) const {
    DrawDlcBadge(painter, iconRect, QStringLiteral("+%1 DLC").arg(dlc_count));
}

void GameCard::DrawDlcBadge(QPainter* painter, const QRect& iconRect, const QString& text) const {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    QFont badge_font = painter->font();
    badge_font.setBold(true);
    badge_font.setPixelSize(9);
    painter->setFont(badge_font);

    QFontMetrics fm(badge_font);
    const int text_w = fm.horizontalAdvance(text);
    const int badge_w = text_w + 10;
    const int badge_h = 16;

    const int badge_x = iconRect.right() - badge_w - 4;
    const int badge_y = iconRect.bottom() - badge_h - 4;
    const QRect rect(badge_x, badge_y, badge_w, badge_h);

    painter->setPen(QPen(QColor(255, 255, 255, 60), 1));
    painter->setBrush(QColor(15, 23, 42, 220));
    painter->drawRoundedRect(rect, 4, 4);

    painter->setPen(QColor(192, 132, 252)); // Soft purple
    painter->drawText(rect, Qt::AlignCenter, text);
    painter->restore();
}

void GameCard::DrawSwitch2Badge(QPainter* painter, const QRect& iconRect, int version_badge_h) const {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    const QString text = iconRect.width() >= 180 ? QStringLiteral("Nintendo Switch 2") : QStringLiteral("SWITCH 2");
    QFont badge_font = painter->font();
    badge_font.setBold(true);
    badge_font.setPixelSize(std::clamp(iconRect.width() / 18, 8, 10));
    painter->setFont(badge_font);

    QFontMetrics fm(badge_font);
    const int text_w = fm.horizontalAdvance(text);
    const int badge_w = std::min(iconRect.width() - 8, text_w + 10);
    const int badge_h = std::max(15, fm.height() + 4);

    const int badge_x = iconRect.left() + 4;
    const int bottom_offset = (version_badge_h > 0) ? (version_badge_h + 7) : 4;
    const int badge_y = std::max(iconRect.top() + 4, iconRect.bottom() - badge_h - bottom_offset);
    const QRect rect(badge_x, badge_y, badge_w, badge_h);

    QLinearGradient grad(rect.topLeft(), rect.bottomRight());
    grad.setColorAt(0.0, QColor(239, 68, 68, 230));  // Neon red
    grad.setColorAt(1.0, QColor(245, 158, 11, 230)); // Amber

    painter->setPen(QPen(QColor(255, 255, 255, 200), 1));
    painter->setBrush(grad);
    painter->drawRoundedRect(rect, 3, 3);

    painter->setPen(QColor(255, 255, 255));
    painter->drawText(rect, Qt::AlignCenter, text);
    painter->restore();
}

QRect GameCard::getCardRect(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const int cell_width = option.rect.width();
    const int cell_height = option.rect.height();
    const int card_w = std::max(20, cell_width - 8);
    const int card_h = std::max(20, cell_height - 6);
    const int left = option.rect.left() + (cell_width - card_w) / 2;
    const int top = option.rect.top() + (cell_height - card_h) / 2;
    return QRect(left, top, card_w, card_h);
}

bool GameCard::hitTest(const QPoint& point, const QModelIndex& index, const QWidget* widget,
                       const QRect& cellRect) const {
    QStyleOptionViewItem option;
    option.initFrom(widget);
    option.rect = cellRect;
    return getCardRect(option, index).contains(point);
}

QSize GameCard::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    return m_size;
}

void GameCard::setSize(const QSize& newSize, const QSize& contentSize, const int padding,
                       const int columns) {
    m_size = newSize;
    m_contentSize = contentSize;
    m_padding = padding;
    m_columns = columns;
}
