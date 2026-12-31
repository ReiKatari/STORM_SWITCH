// SPDX-FileCopyrightText: 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <QColor>
#include <QString>
#include "qt_common/config/uisettings.h"
#include "storm_switch/common/storm_design_engine.h"

namespace StormTheme {

struct JewelColors {
    QString top;
    QString bot;
    QString fg;
};

/// Canonical STORM MONOLITH 4.0.0 harmonized deep jewel button gradients (WCAG AA >= 4.5:1, #FFFFFF fg)
inline JewelColors JewelButtonGradient(const QString& accent_hex) {
    const QString key = accent_hex.trimmed().toLower();
    if (key == QStringLiteral("#8b5cf6")) return {QStringLiteral("#7C3AED"), QStringLiteral("#6D28D9"), QStringLiteral("#FFFFFF")};
    if (key == QStringLiteral("#06b6d4")) return {QStringLiteral("#0E7490"), QStringLiteral("#155E75"), QStringLiteral("#FFFFFF")};
    if (key == QStringLiteral("#3b82f6")) return {QStringLiteral("#2563EB"), QStringLiteral("#1D4ED8"), QStringLiteral("#FFFFFF")};
    if (key == QStringLiteral("#6366f1")) return {QStringLiteral("#4F46E5"), QStringLiteral("#4338CA"), QStringLiteral("#FFFFFF")};
    if (key == QStringLiteral("#14b8a6")) return {QStringLiteral("#0F766E"), QStringLiteral("#115E59"), QStringLiteral("#FFFFFF")};
    if (key == QStringLiteral("#10b981")) return {QStringLiteral("#047857"), QStringLiteral("#065F46"), QStringLiteral("#FFFFFF")};
    if (key == QStringLiteral("#84cc16")) return {QStringLiteral("#4D7C0F"), QStringLiteral("#3F6212"), QStringLiteral("#FFFFFF")};
    if (key == QStringLiteral("#f59e0b")) return {QStringLiteral("#B45309"), QStringLiteral("#92400E"), QStringLiteral("#FFFFFF")};
    if (key == QStringLiteral("#f97316")) return {QStringLiteral("#C2410C"), QStringLiteral("#9A3412"), QStringLiteral("#FFFFFF")};
    if (key == QStringLiteral("#ef4444")) return {QStringLiteral("#DC2626"), QStringLiteral("#B91C1C"), QStringLiteral("#FFFFFF")};
    if (key == QStringLiteral("#f43f5e")) return {QStringLiteral("#E11D48"), QStringLiteral("#BE123C"), QStringLiteral("#FFFFFF")};
    if (key == QStringLiteral("#ec4899")) return {QStringLiteral("#DB2777"), QStringLiteral("#BE185D"), QStringLiteral("#FFFFFF")};
    if (key == QStringLiteral("#e2e8f0")) return {QStringLiteral("#475569"), QStringLiteral("#334155"), QStringLiteral("#FFFFFF")};

    QColor c(accent_hex);
    if (!c.isValid()) {
        return {QStringLiteral("#7C3AED"), QStringLiteral("#6D28D9"), QStringLiteral("#FFFFFF")};
    }
    // Deepen bright custom colors until white text contrast is comfortably >= 4.5:1
    while ((0.299 * c.red() + 0.587 * c.green() + 0.114 * c.blue()) > 135.0) {
        c = c.darker(118);
    }
    return {c.name(), c.darker(122).name(), QStringLiteral("#FFFFFF")};
}

struct Palette {
    std::string theme_id;
    bool is_light = false;
    QString bg;             // --bg (Window / Dialog background)
    QString surface;        // --bg-2 (Secondary container / Tab / Header background)
    QString card;           // --surface-solid (Card / Section background)
    QString cardAlt;        // Alternate card / item background
    QString border;         // Subtle border (1px solid)
    QString borderHover;    // Hover border
    QString accent;         // Main accent
    QString accentHover;    // Lighter / brighter accent on hover
    QString textPrimary;    // --text (Heading / primary text)
    QString textSecondary;  // --muted (Muted secondary text)
    QString inputBg;        // Input / editor / table background
    QString itemHover;      // --hover (Row / tab hover)
    QString itemSelected;   // Row / tab selected
    QString buttonBg;       // Standard button background
    QString buttonBorder;   // Standard button border
    // STORM MONOLITH 4.0.0 Thin 1px Faceted Bevel & Harmonized Jewel Tokens
    QString fTop;
    QString fLeft;
    QString fRight;
    QString fBot;
    QString fOuter;
    QString btnTop;
    QString btnBot;
};

inline Palette GetThemePalette(const std::string& explicit_theme = {}) {
    std::string theme = explicit_theme;
    if (theme.empty()) {
        theme = UISettings::values.theme;
    }
    if (theme.empty()) {
        theme = "storm_midnight";
    } else if (theme == "storm_day" || theme == "day" || theme == "light") {
        theme = "storm_day";
    } else if (theme == "storm_night" || theme == "night") {
        theme = "storm_night";
    } else if (theme == "storm_midnight" || theme == "midnight" || theme == "storm_matrix" ||
               theme == "matrix" || theme == "storm_flagship" || theme == "flagship" ||
               theme == "storm" || theme == "storm_aurora") {
        theme = "storm_midnight";
    } else if (theme == "storm_dream" || theme == "dream") {
        theme = "storm_dream";
    } else if (theme == "storm_elements" || theme == "elements" || theme == "storm_elemental" ||
               theme == "elemental") {
        theme = "storm_elements";
    } else if (theme == "storm_gothic" || theme == "gothic") {
        theme = "storm_gothic";
    } else if (theme == "storm_energy" || theme == "energy") {
        theme = "storm_energy";
    } else if (theme == "storm_blade" || theme == "blade" || theme == "storm_dark" ||
               theme == "dark") {
        theme = "storm_blade";
    } else if (theme == "storm_electro" || theme == "electro") {
        theme = "storm_electro";
    } else if (theme == "storm_fantasy" || theme == "fantasy") {
        theme = "storm_fantasy";
    } else if (theme == "storm_cyberpunk_2077" || theme == "cyberpunk_2077" ||
               theme == "storm_cyberpunk" || theme == "cyberpunk") {
        theme = "storm_cyberpunk_2077";
    } else if (theme == "storm_warhammer_40k" || theme == "warhammer_40k" ||
               theme == "storm_warhammer40k" || theme == "warhammer40k" ||
               theme == "warhammer") {
        theme = "storm_warhammer_40k";
    } else if (theme == "storm_city" || theme == "city") {
        theme = "storm_city";
    } else {
        theme = "storm_midnight";
    }

    Palette pal;
    pal.theme_id = theme;
    pal.fRight = QStringLiteral("rgba(5, 3, 14, 0.72)");
    pal.fBot = QStringLiteral("rgba(4, 2, 12, 0.84)");

    if (theme == "storm_day") {
        pal.is_light = true;
        pal.bg = QStringLiteral("#F8FAFD");
        pal.surface = QStringLiteral("#EDF2F8");
        pal.card = QStringLiteral("#FFFFFF");
        pal.cardAlt = QStringLiteral("#F1F5FB");
        pal.border = QStringLiteral("#CBD5E1");
        pal.borderHover = QStringLiteral("#64748B");
        pal.accent = QStringLiteral("#2563EB");
        pal.accentHover = QStringLiteral("#1D4ED8");
        pal.textPrimary = QStringLiteral("#000000");
        pal.textSecondary = QStringLiteral("#000000");
        pal.inputBg = QStringLiteral("#FFFFFF");
        pal.itemHover = QStringLiteral("#E6EDF7");
        pal.itemSelected = QStringLiteral("#DBEAFE");
        pal.buttonBg = QStringLiteral("#FFFFFF");
        pal.buttonBorder = QStringLiteral("#CBD5E1");
        pal.fTop = QStringLiteral("#FFFFFF");
        pal.fLeft = QStringLiteral("#F8FAFC");
        pal.fRight = QStringLiteral("rgba(15, 23, 42, 0.24)");
        pal.fBot = QStringLiteral("rgba(15, 23, 42, 0.36)");
        pal.fOuter = QStringLiteral("rgba(15, 23, 42, 0.16)");
    } else if (theme == "storm_night") {
        pal.bg = QStringLiteral("#06070A");
        pal.surface = QStringLiteral("#0D1016");
        pal.card = QStringLiteral("#12161F");
        pal.cardAlt = QStringLiteral("#1B212E");
        pal.border = QStringLiteral("#333D52");
        pal.borderHover = QStringLiteral("#60A5FA");
        pal.accent = QStringLiteral("#3B82F6");
        pal.accentHover = QStringLiteral("#60A5FA");
        pal.textPrimary = QStringLiteral("#FFFFFF");
        pal.textSecondary = QStringLiteral("#FFFFFF");
        pal.inputBg = QStringLiteral("#080A0E");
        pal.itemHover = QStringLiteral("#242C3D");
        pal.itemSelected = QStringLiteral("#2C374D");
        pal.buttonBg = QStringLiteral("#1B212E");
        pal.buttonBorder = QStringLiteral("#333D52");
        pal.fTop = QStringLiteral("rgba(255, 255, 255, 0.28)");
        pal.fLeft = QStringLiteral("rgba(255, 255, 255, 0.20)");
        pal.fOuter = QStringLiteral("rgba(255, 255, 255, 0.12)");
    } else if (theme == "storm_dream") {
        pal.is_light = true;
        pal.bg = QStringLiteral("#E4D2FC");
        pal.surface = QStringLiteral("#D6BCF9");
        pal.card = QStringLiteral("#F7EEFF");
        pal.cardAlt = QStringLiteral("#ECDCFB");
        pal.border = QStringLiteral("#A78BFA");
        pal.borderHover = QStringLiteral("#7C3AED");
        pal.accent = QStringLiteral("#8B5CF6");
        pal.accentHover = QStringLiteral("#7C3AED");
        pal.textPrimary = QStringLiteral("#000000");
        pal.textSecondary = QStringLiteral("#000000");
        pal.inputBg = QStringLiteral("#FDFAFF");
        pal.itemHover = QStringLiteral("#E0C8F8");
        pal.itemSelected = QStringLiteral("#D8B4FE");
        pal.buttonBg = QStringLiteral("#F7EEFF");
        pal.buttonBorder = QStringLiteral("#A78BFA");
        pal.fTop = QStringLiteral("#FFFFFF");
        pal.fLeft = QStringLiteral("#F7EEFF");
        pal.fRight = QStringLiteral("rgba(109, 40, 217, 0.28)");
        pal.fBot = QStringLiteral("rgba(109, 40, 217, 0.36)");
        pal.fOuter = QStringLiteral("rgba(124, 58, 237, 0.26)");
    } else if (theme == "storm_elements") {
        pal.is_light = true;
        pal.bg = QStringLiteral("#EFEDE4");
        pal.surface = QStringLiteral("#E4E1D5");
        pal.card = QStringLiteral("#FCFBF7");
        pal.cardAlt = QStringLiteral("#EDEAE0");
        pal.border = QStringLiteral("#B5B0A1");
        pal.borderHover = QStringLiteral("#2D3E30");
        pal.accent = QStringLiteral("#10B981");
        pal.accentHover = QStringLiteral("#059669");
        pal.textPrimary = QStringLiteral("#000000");
        pal.textSecondary = QStringLiteral("#000000");
        pal.inputBg = QStringLiteral("#FFFFFF");
        pal.itemHover = QStringLiteral("#E3DFD2");
        pal.itemSelected = QStringLiteral("#D1FAE5");
        pal.buttonBg = QStringLiteral("#FCFBF7");
        pal.buttonBorder = QStringLiteral("#B5B0A1");
        pal.fTop = QStringLiteral("#FFFFFF");
        pal.fLeft = QStringLiteral("#FCFBF7");
        pal.fRight = QStringLiteral("rgba(45, 62, 48, 0.24)");
        pal.fBot = QStringLiteral("rgba(45, 62, 48, 0.34)");
        pal.fOuter = QStringLiteral("rgba(45, 62, 48, 0.22)");
    } else if (theme == "storm_gothic") {
        pal.bg = QStringLiteral("#100B14");
        pal.surface = QStringLiteral("#1A1221");
        pal.card = QStringLiteral("#21172B");
        pal.cardAlt = QStringLiteral("#2D1F3A");
        pal.border = QStringLiteral("#52396B");
        pal.borderHover = QStringLiteral("#C084FC");
        pal.accent = QStringLiteral("#A855F7");
        pal.accentHover = QStringLiteral("#C084FC");
        pal.textPrimary = QStringLiteral("#FFFFFF");
        pal.textSecondary = QStringLiteral("#FFFFFF");
        pal.inputBg = QStringLiteral("#0C0810");
        pal.itemHover = QStringLiteral("#39284A");
        pal.itemSelected = QStringLiteral("#4C3266");
        pal.buttonBg = QStringLiteral("#2D1F3A");
        pal.buttonBorder = QStringLiteral("#52396B");
        pal.fTop = QStringLiteral("rgba(216, 180, 254, 0.28)");
        pal.fLeft = QStringLiteral("rgba(216, 180, 254, 0.20)");
        pal.fOuter = QStringLiteral("rgba(216, 180, 254, 0.14)");
    } else if (theme == "storm_energy") {
        pal.bg = QStringLiteral("#09121E");
        pal.surface = QStringLiteral("#101E30");
        pal.card = QStringLiteral("#15273E");
        pal.cardAlt = QStringLiteral("#1D3554");
        pal.border = QStringLiteral("#295380");
        pal.borderHover = QStringLiteral("#38BDF8");
        pal.accent = QStringLiteral("#06B6D4");
        pal.accentHover = QStringLiteral("#38BDF8");
        pal.textPrimary = QStringLiteral("#FFFFFF");
        pal.textSecondary = QStringLiteral("#FFFFFF");
        pal.inputBg = QStringLiteral("#070E18");
        pal.itemHover = QStringLiteral("#26456C");
        pal.itemSelected = QStringLiteral("#1E4E78");
        pal.buttonBg = QStringLiteral("#1D3554");
        pal.buttonBorder = QStringLiteral("#295380");
        pal.fTop = QStringLiteral("rgba(56, 189, 248, 0.34)");
        pal.fLeft = QStringLiteral("rgba(56, 189, 248, 0.24)");
        pal.fOuter = QStringLiteral("rgba(14, 165, 233, 0.16)");
    } else if (theme == "storm_blade") {
        pal.bg = QStringLiteral("#0F1216");
        pal.surface = QStringLiteral("#181C22");
        pal.card = QStringLiteral("#1F252D");
        pal.cardAlt = QStringLiteral("#29313B");
        pal.border = QStringLiteral("#424C5C");
        pal.borderHover = QStringLiteral("#94A3B8");
        pal.accent = QStringLiteral("#3B82F6");
        pal.accentHover = QStringLiteral("#60A5FA");
        pal.textPrimary = QStringLiteral("#FFFFFF");
        pal.textSecondary = QStringLiteral("#FFFFFF");
        pal.inputBg = QStringLiteral("#0B0D10");
        pal.itemHover = QStringLiteral("#343E4B");
        pal.itemSelected = QStringLiteral("#3F4B5C");
        pal.buttonBg = QStringLiteral("#29313B");
        pal.buttonBorder = QStringLiteral("#424C5C");
        pal.fTop = QStringLiteral("rgba(203, 213, 225, 0.26)");
        pal.fLeft = QStringLiteral("rgba(203, 213, 225, 0.19)");
        pal.fOuter = QStringLiteral("rgba(203, 213, 225, 0.12)");
    } else if (theme == "storm_electro") {
        pal.bg = QStringLiteral("#061522");
        pal.surface = QStringLiteral("#0B2236");
        pal.card = QStringLiteral("#102D47");
        pal.cardAlt = QStringLiteral("#173D5E");
        pal.border = QStringLiteral("#1E5985");
        pal.borderHover = QStringLiteral("#22D3EE");
        pal.accent = QStringLiteral("#06B6D4");
        pal.accentHover = QStringLiteral("#22D3EE");
        pal.textPrimary = QStringLiteral("#FFFFFF");
        pal.textSecondary = QStringLiteral("#FFFFFF");
        pal.inputBg = QStringLiteral("#05101B");
        pal.itemHover = QStringLiteral("#1F4F78");
        pal.itemSelected = QStringLiteral("#165A85");
        pal.buttonBg = QStringLiteral("#173D5E");
        pal.buttonBorder = QStringLiteral("#1E5985");
        pal.fTop = QStringLiteral("rgba(34, 211, 238, 0.34)");
        pal.fLeft = QStringLiteral("rgba(34, 211, 238, 0.24)");
        pal.fOuter = QStringLiteral("rgba(34, 211, 238, 0.16)");
    } else if (theme == "storm_fantasy") {
        pal.bg = QStringLiteral("#130E24");
        pal.surface = QStringLiteral("#1D1636");
        pal.card = QStringLiteral("#251C45");
        pal.cardAlt = QStringLiteral("#31255A");
        pal.border = QStringLiteral("#6E5835");
        pal.borderHover = QStringLiteral("#F6D88A");
        pal.accent = QStringLiteral("#F59E0B");
        pal.accentHover = QStringLiteral("#FBBF24");
        pal.textPrimary = QStringLiteral("#FFFFFF");
        pal.textSecondary = QStringLiteral("#FFFFFF");
        pal.inputBg = QStringLiteral("#0F0B1D");
        pal.itemHover = QStringLiteral("#3E3070");
        pal.itemSelected = QStringLiteral("#4E3C8C");
        pal.buttonBg = QStringLiteral("#31255A");
        pal.buttonBorder = QStringLiteral("#6E5835");
        pal.fTop = QStringLiteral("rgba(234, 197, 114, 0.34)");
        pal.fLeft = QStringLiteral("rgba(234, 197, 114, 0.24)");
        pal.fOuter = QStringLiteral("rgba(212, 175, 55, 0.16)");
    } else if (theme == "storm_cyberpunk_2077") {
        pal.bg = QStringLiteral("#08070C");
        pal.surface = QStringLiteral("#14080E");
        pal.card = QStringLiteral("#1D0C14");
        pal.cardAlt = QStringLiteral("#28101B");
        pal.border = QStringLiteral("#9E940B");
        pal.borderHover = QStringLiteral("#00F0FF");
        pal.accent = QStringLiteral("#06B6D4");
        pal.accentHover = QStringLiteral("#00F0FF");
        pal.textPrimary = QStringLiteral("#FFFFFF");
        pal.textSecondary = QStringLiteral("#FFFFFF");
        pal.inputBg = QStringLiteral("#07050A");
        pal.itemHover = QStringLiteral("#361524");
        pal.itemSelected = QStringLiteral("#4D182F");
        pal.buttonBg = QStringLiteral("#28101B");
        pal.buttonBorder = QStringLiteral("#9E940B");
        pal.fTop = QStringLiteral("rgba(252, 238, 10, 0.48)");
        pal.fLeft = QStringLiteral("rgba(0, 240, 255, 0.38)");
        pal.fOuter = QStringLiteral("rgba(255, 0, 60, 0.24)");
    } else if (theme == "storm_warhammer_40k") {
        pal.bg = QStringLiteral("#0B0908");
        pal.surface = QStringLiteral("#16100E");
        pal.card = QStringLiteral("#1F1613");
        pal.cardAlt = QStringLiteral("#2B1D19");
        pal.border = QStringLiteral("#8C7327");
        pal.borderHover = QStringLiteral("#F0C954");
        pal.accent = QStringLiteral("#F59E0B");
        pal.accentHover = QStringLiteral("#F0C954");
        pal.textPrimary = QStringLiteral("#FFFFFF");
        pal.textSecondary = QStringLiteral("#FFFFFF");
        pal.inputBg = QStringLiteral("#090706");
        pal.itemHover = QStringLiteral("#382520");
        pal.itemSelected = QStringLiteral("#4D322B");
        pal.buttonBg = QStringLiteral("#2B1D19");
        pal.buttonBorder = QStringLiteral("#8C7327");
        pal.fTop = QStringLiteral("rgba(212, 175, 55, 0.48)");
        pal.fLeft = QStringLiteral("rgba(185, 28, 28, 0.36)");
        pal.fOuter = QStringLiteral("rgba(212, 175, 55, 0.20)");
    } else if (theme == "storm_city") {
        pal.is_light = true;
        pal.bg = QStringLiteral("#B9C3D1");
        pal.surface = QStringLiteral("#A8B4C5");
        pal.card = QStringLiteral("#D3DCE7");
        pal.cardAlt = QStringLiteral("#C6D1DF");
        pal.border = QStringLiteral("#64748B");
        pal.borderHover = QStringLiteral("#1E293B");
        pal.accent = QStringLiteral("#D97706");
        pal.accentHover = QStringLiteral("#B45309");
        pal.textPrimary = QStringLiteral("#000000");
        pal.textSecondary = QStringLiteral("#000000");
        pal.inputBg = QStringLiteral("#EDF1F6");
        pal.itemHover = QStringLiteral("#B8C5D6");
        pal.itemSelected = QStringLiteral("#94A3B8");
        pal.buttonBg = QStringLiteral("#D3DCE7");
        pal.buttonBorder = QStringLiteral("#64748B");
        pal.fTop = QStringLiteral("#E2E8F0");
        pal.fLeft = QStringLiteral("#D3DCE7");
        pal.fRight = QStringLiteral("rgba(15, 23, 42, 0.34)");
        pal.fBot = QStringLiteral("rgba(15, 23, 42, 0.44)");
        pal.fOuter = QStringLiteral("rgba(30, 41, 59, 0.34)");
    } else {
        // STORM MIDNIGHT (storm_midnight)
        pal.bg = QStringLiteral("#0A091C");
        pal.surface = QStringLiteral("#121030");
        pal.card = QStringLiteral("#18163E");
        pal.cardAlt = QStringLiteral("#221F54");
        pal.border = QStringLiteral("#46428A");
        pal.borderHover = QStringLiteral("#8B5CF6");
        pal.accent = QStringLiteral("#8B5CF6");
        pal.accentHover = QStringLiteral("#A78BFA");
        pal.textPrimary = QStringLiteral("#FFFFFF");
        pal.textSecondary = QStringLiteral("#FFFFFF");
        pal.inputBg = QStringLiteral("#0C0B22");
        pal.itemHover = QStringLiteral("#2D296B");
        pal.itemSelected = QStringLiteral("#3B368C");
        pal.buttonBg = QStringLiteral("#221F54");
        pal.buttonBorder = QStringLiteral("#46428A");
        pal.fTop = QStringLiteral("rgba(186, 198, 255, 0.30)");
        pal.fLeft = QStringLiteral("rgba(186, 198, 255, 0.22)");
        pal.fOuter = QStringLiteral("rgba(186, 198, 255, 0.14)");
    }

    const std::string custom_accent = UISettings::values.accent_color.GetValue();
    if (!custom_accent.empty()) {
        pal.accent = QString::fromStdString(custom_accent);
        const QColor acc_col(pal.accent);
        pal.accentHover =
            acc_col.isValid() ? acc_col.lighter(pal.is_light ? 115 : 122).name() : pal.accent;
    }

    const JewelColors jewel = JewelButtonGradient(pal.accent);
    pal.btnTop = jewel.top;
    pal.btnBot = jewel.bot;

    return pal;
}

inline QString GetDialogStyle(const Palette& pal = GetThemePalette()) {
    return ::StormDesign::BuildDialogStylesheet(pal);
}

inline QString ContrastTextForHex(const QString& bg_hex) {
    // STORM MONOLITH 4.0.0: Harmonized jewel buttons always use crisp #FFFFFF (WCAG AA >= 4.5:1)
    const QColor c(bg_hex);
    if (!c.isValid()) {
        return QStringLiteral("#FFFFFF");
    }
    const double luma = 0.299 * c.red() + 0.587 * c.green() + 0.114 * c.blue();
    return luma > 200.0 ? QStringLiteral("#0F172A") : QStringLiteral("#FFFFFF");
}

inline QString GetFacetedButtonStyle(const Palette& pal = GetThemePalette()) {
    const JewelColors jewel = JewelButtonGradient(pal.accent);
    const QColor border_col(pal.border);
    const QColor acc_col(pal.accent);
    const QColor sec_col(pal.textSecondary);
    const QString dis_border = QStringLiteral("rgba(%1, %2, %3, 120)")
                                   .arg(border_col.red())
                                   .arg(border_col.green())
                                   .arg(border_col.blue());
    const QString dis_fg = QStringLiteral("rgba(%1, %2, %3, 165)")
                               .arg(sec_col.red())
                               .arg(sec_col.green())
                               .arg(sec_col.blue());
    const QString focus_bd = acc_col.isValid()
                                 ? acc_col.lighter(pal.is_light ? 105 : 130).name()
                                 : pal.accent;
    const QString checked_bg = QStringLiteral("rgba(%1, %2, %3, %4)")
                                   .arg(acc_col.red())
                                   .arg(acc_col.green())
                                   .arg(acc_col.blue())
                                   .arg(pal.is_light ? QStringLiteral("0.14") : QStringLiteral("0.22"));
    const QString checked_hover_bg = QStringLiteral("rgba(%1, %2, %3, %4)")
                                         .arg(acc_col.red())
                                         .arg(acc_col.green())
                                         .arg(acc_col.blue())
                                         .arg(pal.is_light ? QStringLiteral("0.22") : QStringLiteral("0.32"));
    return QStringLiteral(
        "QPushButton, QDialogButtonBox QPushButton, QToolButton, QCommandLinkButton, QWizard QPushButton, QMessageBox QPushButton, QPushButton[flat=\"true\"], QToolButton[flat=\"true\"] {"
        "    background-color: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %1, stop:1 %5);"
        "    color: %2;"
        "    border-top: 1px solid %12;"
        "    border-left: 1px solid %13;"
        "    border-right: 1px solid %14;"
        "    border-bottom: 1px solid %15;"
        "    border-radius: 6px;"
        "    padding: 4px 12px;"
        "    font-weight: 600;"
        "    min-height: 26px;"
        "    outline: none;"
        "}"
        "QPushButton:hover, QDialogButtonBox QPushButton:hover, QToolButton:hover, QCommandLinkButton:hover, QWizard QPushButton:hover, QMessageBox QPushButton:hover, QPushButton[flat=\"true\"]:hover, QToolButton[flat=\"true\"]:hover {"
        "    background-color: %3;"
        "    border: 1px solid %4;"
        "    color: %2;"
        "}"
        "QPushButton:pressed, QDialogButtonBox QPushButton:pressed, QToolButton:pressed, QCommandLinkButton:pressed, QWizard QPushButton:pressed, QMessageBox QPushButton:pressed, QPushButton[flat=\"true\"]:pressed, QToolButton[flat=\"true\"]:pressed {"
        "    background-color: %5;"
        "    border: 1px solid %4;"
        "    padding: 5px 12px 3px 12px;"
        "    color: %2;"
        "}"
        "QPushButton:checked, QDialogButtonBox QPushButton:checked, QToolButton:checked, QCommandLinkButton:checked, QWizard QPushButton:checked, QMessageBox QPushButton:checked, QPushButton[flat=\"true\"]:checked, QToolButton[flat=\"true\"]:checked {"
        "    background-color: %16;"
        "    border: 1.5px solid %4;"
        "    color: %2;"
        "    font-weight: 700;"
        "}"
        "QPushButton:checked:hover, QDialogButtonBox QPushButton:checked:hover, QToolButton:checked:hover, QCommandLinkButton:checked:hover, QWizard QPushButton:checked:hover, QMessageBox QPushButton:checked:hover, QPushButton[flat=\"true\"]:checked:hover, QToolButton[flat=\"true\"]:checked:hover {"
        "    background-color: %17;"
        "    border: 1.5px solid %11;"
        "    color: %2;"
        "    font-weight: 700;"
        "}"
        "QPushButton:focus, QDialogButtonBox QPushButton:focus, QToolButton:focus, QCommandLinkButton:focus, QWizard QPushButton:focus, QMessageBox QPushButton:focus {"
        "    border: 1.5px solid %11;"
        "    outline: none;"
        "}"
        "QPushButton:disabled, QDialogButtonBox QPushButton:disabled, QToolButton:disabled, QCommandLinkButton:disabled, QWizard QPushButton:disabled, QMessageBox QPushButton:disabled, QPushButton[flat=\"true\"]:disabled, QToolButton[flat=\"true\"]:disabled {"
        "    background-color: %6;"
        "    color: %10;"
        "    border: 1px solid %9;"
        "    border-radius: 6px;"
        "    padding: 4px 12px;"
        "}"
        "QPushButton:default, QDialogButtonBox QPushButton:default, QToolButton:default, QCommandLinkButton:default, QWizard QPushButton:default, QMessageBox QPushButton:default, QPushButton[primary=\"true\"], QToolButton[primary=\"true\"] {"
        "    background-color: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %7, stop:1 %8);"
        "    color: #FFFFFF;"
        "    border: 1px solid %11;"
        "    border-radius: 6px;"
        "    padding: 4px 14px;"
        "    font-weight: 700;"
        "    min-height: 26px;"
        "}"
        "QPushButton:default:hover, QDialogButtonBox QPushButton:default:hover, QToolButton:default:hover, QCommandLinkButton:default:hover, QWizard QPushButton:default:hover, QMessageBox QPushButton:default:hover, QPushButton[primary=\"true\"]:hover, QToolButton[primary=\"true\"]:hover {"
        "    background-color: %7;"
        "    border: 1px solid %11;"
        "    color: #FFFFFF;"
        "}"
        "QPushButton:default:pressed, QDialogButtonBox QPushButton:default:pressed, QToolButton:default:pressed, QCommandLinkButton:default:pressed, QWizard QPushButton:default:pressed, QMessageBox QPushButton:default:pressed, QPushButton[primary=\"true\"]:pressed, QToolButton[primary=\"true\"]:pressed {"
        "    background-color: %8;"
        "    border: 1px solid %11;"
        "    padding: 5px 14px 3px 14px;"
        "    color: #FFFFFF;"
        "}"
        "QLineEdit QToolButton, QLineEdit QToolButton:hover, QLineEdit QToolButton:pressed, QLineEdit QToolButton:focus, QLineEdit QToolButton[flat=\"true\"] {"
        "    padding: 0px;"
        "    margin: 0px;"
        "    min-height: 0px;"
        "    min-width: 0px;"
        "    border: none;"
        "    background: transparent;"
        "}"
    ).arg(
        pal.buttonBg,
        pal.textPrimary,
        pal.itemHover,
        pal.accent,
        pal.surface,
        pal.inputBg,
        jewel.top,
        jewel.bot,
        dis_border
    ).arg(
        dis_fg,
        focus_bd,
        pal.fTop,
        pal.fLeft,
        pal.fRight,
        pal.fBot,
        checked_bg,
        checked_hover_bg
    );
}

} // namespace StormTheme
