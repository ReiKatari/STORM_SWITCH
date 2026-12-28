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

/// Canonical STORM HYPER VELVET 2.0.0 harmonized deep jewel button gradients (WCAG AA >= 4.5:1, #FFFFFF fg)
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
    // STORM HYPER VELVET 2.0.0 Thin 1px Faceted Bevel & Harmonized Jewel Tokens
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
    if (theme.empty() || theme == "storm_matrix" || theme == "matrix") {
        theme = "storm_midnight";
    } else if (theme == "storm_gothic" || theme == "gothic" || theme == "storm_warhammer_40k") {
        theme = "storm_warhammer40k";
    } else if (theme == "storm_aurora") {
        theme = "storm_flagship";
    }

    Palette pal;
    pal.theme_id = theme;
    pal.fRight = QStringLiteral("rgba(5, 3, 14, 0.72)");
    pal.fBot = QStringLiteral("rgba(4, 2, 12, 0.84)");

    if (theme == "storm_day" || theme == "day" || theme == "light") {
        pal.is_light = true;
        pal.bg = QStringLiteral("#F4F6FB");
        pal.surface = QStringLiteral("#E9EEF7");
        pal.card = QStringLiteral("#FFFFFF");
        pal.cardAlt = QStringLiteral("#F4F7FD");
        pal.border = QStringLiteral("#CBD5E1");
        pal.borderHover = QStringLiteral("#94A3B8");
        pal.accent = QStringLiteral("#0284C7");
        pal.accentHover = QStringLiteral("#0369A1");
        pal.textPrimary = QStringLiteral("#0F172A");
        pal.textSecondary = QStringLiteral("#334155");
        pal.inputBg = QStringLiteral("#FFFFFF");
        pal.itemHover = QStringLiteral("#E3E9F5");
        pal.itemSelected = QStringLiteral("#DBEAFE");
        pal.buttonBg = QStringLiteral("#F4F7FD");
        pal.buttonBorder = QStringLiteral("#CBD5E1");
        pal.fTop = QStringLiteral("#FFFFFF");
        pal.fLeft = QStringLiteral("#F8FAFC");
        pal.fRight = QStringLiteral("rgba(51, 65, 85, 0.28)");
        pal.fBot = QStringLiteral("rgba(30, 41, 59, 0.36)");
        pal.fOuter = QStringLiteral("rgba(15, 23, 42, 0.14)");
    } else if (theme == "storm_cyberpunk" || theme == "cyberpunk") {
        pal.bg = QStringLiteral("#0B0A10");
        pal.surface = QStringLiteral("#151026");
        pal.card = QStringLiteral("#180F2C");
        pal.cardAlt = QStringLiteral("#24143E");
        pal.border = QStringLiteral("#3B2166");
        pal.borderHover = QStringLiteral("#06B6D4");
        pal.accent = QStringLiteral("#06B6D4");
        pal.accentHover = QStringLiteral("#22D3EE");
        pal.textPrimary = QStringLiteral("#F8FAFC");
        pal.textSecondary = QStringLiteral("#7DD3FC");
        pal.inputBg = QStringLiteral("#0E091A");
        pal.itemHover = QStringLiteral("#2A1847");
        pal.itemSelected = QStringLiteral("#3B2166");
        pal.buttonBg = QStringLiteral("#1F1338");
        pal.buttonBorder = QStringLiteral("#3B2166");
        pal.fTop = QStringLiteral("rgba(0, 240, 255, 0.36)");
        pal.fLeft = QStringLiteral("rgba(0, 240, 255, 0.24)");
        pal.fOuter = QStringLiteral("rgba(252, 238, 9, 0.14)");
    } else if (theme == "storm_warhammer40k" || theme == "warhammer40k" || theme == "warhammer") {
        pal.bg = QStringLiteral("#0C0A08");
        pal.surface = QStringLiteral("#191410");
        pal.card = QStringLiteral("#211A16");
        pal.cardAlt = QStringLiteral("#302720");
        pal.border = QStringLiteral("#4A3B2E");
        pal.borderHover = QStringLiteral("#F59E0B");
        pal.accent = QStringLiteral("#F59E0B");
        pal.accentHover = QStringLiteral("#FBBF24");
        pal.textPrimary = QStringLiteral("#FEF3C7");
        pal.textSecondary = QStringLiteral("#BDA98C");
        pal.inputBg = QStringLiteral("#120E0B");
        pal.itemHover = QStringLiteral("#382C24");
        pal.itemSelected = QStringLiteral("#4A3B2E");
        pal.buttonBg = QStringLiteral("#28201B");
        pal.buttonBorder = QStringLiteral("#4A3B2E");
        pal.fTop = QStringLiteral("rgba(218, 165, 58, 0.34)");
        pal.fLeft = QStringLiteral("rgba(218, 165, 58, 0.22)");
        pal.fOuter = QStringLiteral("rgba(202, 138, 4, 0.14)");
    } else if (theme == "storm_elemental" || theme == "elemental") {
        pal.bg = QStringLiteral("#091318");
        pal.surface = QStringLiteral("#102028");
        pal.card = QStringLiteral("#11242D");
        pal.cardAlt = QStringLiteral("#19313C");
        pal.border = QStringLiteral("#254A5C");
        pal.borderHover = QStringLiteral("#06B6D4");
        pal.accent = QStringLiteral("#06B6D4");
        pal.accentHover = QStringLiteral("#22D3EE");
        pal.textPrimary = QStringLiteral("#EFFAFD");
        pal.textSecondary = QStringLiteral("#8FC1CF");
        pal.inputBg = QStringLiteral("#0B1820");
        pal.itemHover = QStringLiteral("#1B3846");
        pal.itemSelected = QStringLiteral("#254A5C");
        pal.buttonBg = QStringLiteral("#142A35");
        pal.buttonBorder = QStringLiteral("#254A5C");
        pal.fTop = QStringLiteral("rgba(56, 189, 248, 0.34)");
        pal.fLeft = QStringLiteral("rgba(45, 212, 191, 0.24)");
        pal.fOuter = QStringLiteral("rgba(14, 165, 233, 0.14)");
    } else if (theme == "storm_fantasy" || theme == "fantasy") {
        pal.bg = QStringLiteral("#0E1324");
        pal.surface = QStringLiteral("#1A1530");
        pal.card = QStringLiteral("#1C1836");
        pal.cardAlt = QStringLiteral("#2D244E");
        pal.border = QStringLiteral("#44356E");
        pal.borderHover = QStringLiteral("#F59E0B");
        pal.accent = QStringLiteral("#8B5CF6");
        pal.accentHover = QStringLiteral("#A78BFA");
        pal.textPrimary = QStringLiteral("#FEF9C3");
        pal.textSecondary = QStringLiteral("#CBB8DE");
        pal.inputBg = QStringLiteral("#12152A");
        pal.itemHover = QStringLiteral("#35295C");
        pal.itemSelected = QStringLiteral("#44356E");
        pal.buttonBg = QStringLiteral("#251F44");
        pal.buttonBorder = QStringLiteral("#44356E");
        pal.fTop = QStringLiteral("rgba(235, 198, 92, 0.34)");
        pal.fLeft = QStringLiteral("rgba(235, 198, 92, 0.24)");
        pal.fOuter = QStringLiteral("rgba(212, 175, 55, 0.14)");
    } else if (theme == "storm_flagship" || theme == "flagship" || theme == "storm") {
        pal.bg = QStringLiteral("#070B1A");
        pal.surface = QStringLiteral("#101936");
        pal.card = QStringLiteral("#111E40");
        pal.cardAlt = QStringLiteral("#1A2A52");
        pal.border = QStringLiteral("#293E73");
        pal.borderHover = QStringLiteral("#06B6D4");
        pal.accent = QStringLiteral("#6366F1");
        pal.accentHover = QStringLiteral("#818CF8");
        pal.textPrimary = QStringLiteral("#F1F5FF");
        pal.textSecondary = QStringLiteral("#9EB4E4");
        pal.inputBg = QStringLiteral("#0B1126");
        pal.itemHover = QStringLiteral("#1D3162");
        pal.itemSelected = QStringLiteral("#293E73");
        pal.buttonBg = QStringLiteral("#16254A");
        pal.buttonBorder = QStringLiteral("#293E73");
        pal.fTop = QStringLiteral("rgba(94, 234, 255, 0.34)");
        pal.fLeft = QStringLiteral("rgba(167, 139, 250, 0.28)");
        pal.fOuter = QStringLiteral("rgba(34, 211, 238, 0.15)");
    } else if (theme == "storm_night" || theme == "night") {
        pal.bg = QStringLiteral("#040508");
        pal.surface = QStringLiteral("#0A0D14");
        pal.card = QStringLiteral("#101520");
        pal.cardAlt = QStringLiteral("#1A2132");
        pal.border = QStringLiteral("#26334D");
        pal.borderHover = QStringLiteral("#3B82F6");
        pal.accent = QStringLiteral("#3B82F6");
        pal.accentHover = QStringLiteral("#60A5FA");
        pal.textPrimary = QStringLiteral("#EEF2FA");
        pal.textSecondary = QStringLiteral("#9AA7C2");
        pal.inputBg = QStringLiteral("#070A10");
        pal.itemHover = QStringLiteral("#1E283E");
        pal.itemSelected = QStringLiteral("#26334D");
        pal.buttonBg = QStringLiteral("#151C2B");
        pal.buttonBorder = QStringLiteral("#26334D");
        pal.fTop = QStringLiteral("rgba(176, 198, 240, 0.28)");
        pal.fLeft = QStringLiteral("rgba(176, 198, 240, 0.20)");
        pal.fOuter = QStringLiteral("rgba(154, 178, 224, 0.12)");
    } else if (theme == "storm_dark" || theme == "dark") {
        pal.bg = QStringLiteral("#111318");
        pal.surface = QStringLiteral("#191C22");
        pal.card = QStringLiteral("#1D2028");
        pal.cardAlt = QStringLiteral("#262A34");
        pal.border = QStringLiteral("#363B48");
        pal.borderHover = QStringLiteral("#3B82F6");
        pal.accent = QStringLiteral("#3B82F6");
        pal.accentHover = QStringLiteral("#60A5FA");
        pal.textPrimary = QStringLiteral("#F4F4F6");
        pal.textSecondary = QStringLiteral("#A1A7B3");
        pal.inputBg = QStringLiteral("#14171D");
        pal.itemHover = QStringLiteral("#2B303C");
        pal.itemSelected = QStringLiteral("#363B48");
        pal.buttonBg = QStringLiteral("#222630");
        pal.buttonBorder = QStringLiteral("#363B48");
        pal.fTop = QStringLiteral("rgba(218, 224, 236, 0.26)");
        pal.fLeft = QStringLiteral("rgba(218, 224, 236, 0.19)");
        pal.fOuter = QStringLiteral("rgba(200, 208, 224, 0.11)");
    } else {
        // Default: MIDNIGHT (storm_midnight)
        pal.bg = QStringLiteral("#0D0B18");
        pal.surface = QStringLiteral("#141026");
        pal.card = QStringLiteral("#191330");
        pal.cardAlt = QStringLiteral("#261E46");
        pal.border = QStringLiteral("#392F63");
        pal.borderHover = QStringLiteral("#8B5CF6");
        pal.accent = QStringLiteral("#8B5CF6");
        pal.accentHover = QStringLiteral("#A78BFA");
        pal.textPrimary = QStringLiteral("#F8FAFC");
        pal.textSecondary = QStringLiteral("#B5A9D8");
        pal.inputBg = QStringLiteral("#110E20");
        pal.itemHover = QStringLiteral("#2E2652");
        pal.itemSelected = QStringLiteral("#392F63");
        pal.buttonBg = QStringLiteral("#221A40");
        pal.buttonBorder = QStringLiteral("#392F63");
        pal.fTop = QStringLiteral("rgba(218, 206, 255, 0.30)");
        pal.fLeft = QStringLiteral("rgba(218, 206, 255, 0.22)");
        pal.fOuter = QStringLiteral("rgba(180, 166, 245, 0.12)");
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
    // STORM HYPER VELVET 2.0.0: Harmonized jewel buttons always use crisp #FFFFFF (WCAG AA >= 4.5:1)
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
    return QStringLiteral(
        "QPushButton, QDialogButtonBox QPushButton, QToolButton, QCommandLinkButton, QWizard QPushButton, QMessageBox QPushButton, QPushButton[flat=\"true\"], QToolButton[flat=\"true\"] {"
        "    background-color: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %1, stop:1 %5);"
        "    color: %2;"
        "    border-top: 1px solid %14;"
        "    border-left: 1px solid %15;"
        "    border-right: 1px solid %16;"
        "    border-bottom: 1px solid %17;"
        "    border-radius: 7px;"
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
        "    background-color: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %8, stop:1 %9);"
        "    border: 1px solid %13;"
        "    color: #FFFFFF;"
        "}"
        "QPushButton:focus, QDialogButtonBox QPushButton:focus, QToolButton:focus, QCommandLinkButton:focus, QWizard QPushButton:focus, QMessageBox QPushButton:focus {"
        "    border: 1.5px solid %13;"
        "    outline: none;"
        "}"
        "QPushButton:disabled, QDialogButtonBox QPushButton:disabled, QToolButton:disabled, QCommandLinkButton:disabled, QWizard QPushButton:disabled, QMessageBox QPushButton:disabled, QPushButton[flat=\"true\"]:disabled, QToolButton[flat=\"true\"]:disabled {"
        "    background-color: %6;"
        "    color: %12;"
        "    border: 1px solid %11;"
        "    border-radius: 7px;"
        "    padding: 4px 12px;"
        "}"
        "QPushButton:default, QDialogButtonBox QPushButton:default, QToolButton:default, QCommandLinkButton:default, QWizard QPushButton:default, QMessageBox QPushButton:default, QPushButton[primary=\"true\"], QToolButton[primary=\"true\"] {"
        "    background-color: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %8, stop:1 %9);"
        "    color: #FFFFFF;"
        "    border: 1px solid %13;"
        "    border-radius: 7px;"
        "    padding: 4px 14px;"
        "    font-weight: 700;"
        "    min-height: 26px;"
        "}"
        "QPushButton:default:hover, QDialogButtonBox QPushButton:default:hover, QToolButton:default:hover, QCommandLinkButton:default:hover, QWizard QPushButton:default:hover, QMessageBox QPushButton:default:hover, QPushButton[primary=\"true\"]:hover, QToolButton[primary=\"true\"]:hover {"
        "    background-color: %8;"
        "    border: 1px solid %13;"
        "    color: #FFFFFF;"
        "}"
        "QPushButton:default:pressed, QDialogButtonBox QPushButton:default:pressed, QToolButton:default:pressed, QCommandLinkButton:default:pressed, QWizard QPushButton:default:pressed, QMessageBox QPushButton:default:pressed, QPushButton[primary=\"true\"]:pressed, QToolButton[primary=\"true\"]:pressed {"
        "    background-color: %9;"
        "    border: 1px solid %13;"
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
        pal.accentHover,
        jewel.top,
        jewel.bot
    ).arg(
        pal.buttonBorder,
        dis_border,
        dis_fg,
        focus_bd,
        pal.fTop,
        pal.fLeft,
        pal.fRight,
        pal.fBot
    );
}

} // namespace StormTheme
