// SPDX-FileCopyrightText: 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/common/storm_design_engine.h"

#include <algorithm>
#include <unordered_map>
#include <QAbstractButton>
#include <QAbstractItemView>
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QDynamicPropertyChangeEvent>
#include <QEasingCurve>
#include <QEvent>
#include <QFont>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QGraphicsDropShadowEffect>
#include <QGraphicsOpacityEffect>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QSet>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleOptionButton>
#include <QDialog>
#include <QVariant>
#include <QVariantAnimation>
#include <QWidget>

#include "core/core.h"
#include "hid_core/hid_core.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/qt_common.h"
#include "storm_switch/common/storm_icons.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"
#include "storm_switch/util/controller_navigation.h"

namespace StormDesign {
namespace {
QString RgbaCss(const QColor& c, int alpha_255) {
    const QColor valid = c.isValid() ? c : QColor(139, 92, 246);
    return QStringLiteral("rgba(%1, %2, %3, %4)")
        .arg(valid.red())
        .arg(valid.green())
        .arg(valid.blue())
        .arg(std::clamp(alpha_255, 0, 255));
}

QColor MixColors(const QColor& a, const QColor& b, double t) {
    const double k = std::clamp(t, 0.0, 1.0);
    return QColor(
        static_cast<int>(a.red() * (1.0 - k) + b.red() * k),
        static_cast<int>(a.green() * (1.0 - k) + b.green() * k),
        static_cast<int>(a.blue() * (1.0 - k) + b.blue() * k));
}

struct DerivedTokens {
    QColor bg;
    QColor surface;
    QColor card;
    QColor cardAlt;
    QColor border;
    QColor accent;
    QColor accentLight;
    QColor accentDark;
    QColor deepShadow;
    QColor deepWell;

    QString windowBackdrop;
    QString cardRadius;
    QString btnRadius;
    QString inputRadius;
    QString tabRadius;

    QString btnNormal;
    QString btnHover;
    QString btnPressed;
    QString btnPrimaryNormal;
    QString btnPrimaryHover;
    QString btnPrimaryPressed;

    QString inputNormal;
    QString inputHover;
    QString inputFocus;

    QString groupBoxRule;
    QString groupTitleRule;
    QString tabPaneRule;
    QString tabRule;
    QString selectorListRule;
};

DerivedTokens ComputeTokens(const StormTheme::Palette& pal, Preset preset) {
    DerivedTokens t;
    t.bg = QColor(pal.bg);
    t.surface = QColor(pal.surface);
    t.card = QColor(pal.card);
    t.cardAlt = QColor(pal.cardAlt);
    t.border = QColor(pal.border);
    t.accent = QColor(pal.accent);
    if (!t.accent.isValid()) {
        t.accent = QColor(QStringLiteral("#8B5CF6"));
    }
    t.accentLight = t.accent.lighter(pal.is_light ? 115 : 132);
    t.accentDark = t.accent.darker(pal.is_light ? 125 : 145);
    t.deepShadow = pal.is_light ? t.border.darker(145) : t.bg.darker(235);
    t.deepWell = pal.is_light ? t.cardAlt.darker(115) : t.bg.darker(185);

    const QColor btnTop = pal.is_light ? t.surface : MixColors(t.cardAlt, t.accent, 0.14).lighter(118);
    const QColor btnBot = pal.is_light ? t.cardAlt : t.surface.darker(122);
    const QColor hoverTop = MixColors(btnTop, t.accentLight, pal.is_light ? 0.22 : 0.34);
    const QColor hoverBot = MixColors(btnBot, t.accentDark, pal.is_light ? 0.16 : 0.28);

    const QString accentTintSoft = RgbaCss(t.accent, pal.is_light ? 28 : 42);
    const QString accentSelBg = RgbaCss(t.accent, pal.is_light ? 36 : 56);
    const QString surfGlass = RgbaCss(t.surface, pal.is_light ? 242 : 218);

    const QColor inputHoverBg = MixColors(QColor(pal.inputBg), t.accent, pal.is_light ? 0.08 : 0.14);
    const QColor inputFocusBg = MixColors(QColor(pal.surface), t.accent, pal.is_light ? 0.12 : 0.20);

    t.windowBackdrop = pal.bg;
    switch (preset) {
    case Preset::CyberDeck: t.cardRadius = QStringLiteral("6px"); t.btnRadius = t.inputRadius = t.tabRadius = QStringLiteral("5px"); break;
    case Preset::AuroraQuantum:
    case Preset::OrbitalSpatial:
    case Preset::ChronoNexus:
    case Preset::HyperionGlass:
    case Preset::HyperVelvet:
    default: t.cardRadius = QStringLiteral("8px"); t.btnRadius = t.inputRadius = t.tabRadius = QStringLiteral("6px"); break;
    }

    // 3D Volumetric tactile buttons with top specular highlight, subtle bottom bevel, hover glow, pressed state
    const QColor btnBotRich = pal.is_light ? btnBot : MixColors(btnTop, btnBot, 0.52);

    t.btnNormal = QStringLiteral(
        "background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %1, stop:1 %2);"
        "border-top: 1px solid %4; border-left: 1px solid %5; border-right: 1px solid %6; border-bottom: 1px solid %7;"
        "border-radius: %3;"
        "padding: 4px 12px;"
        "min-height: 26px;"
        "outline: none;")
        .arg(btnTop.name(), btnBotRich.name(), t.btnRadius,
             pal.fTop, pal.fLeft, pal.fRight, pal.fBot);

    t.btnHover = QStringLiteral(
        "background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %1, stop:1 %2);"
        "border: 1px solid %3;")
        .arg(hoverTop.name(), hoverBot.name(), t.accent.name());

    t.btnPressed = QStringLiteral(
        "background: %1;"
        "border: 1px solid %2;"
        "padding: 5px 12px 3px 12px;")
        .arg(btnBotRich.darker(110).name(), t.accent.name());

    // STORM MONOLITH (4.0.0): Thin 1px visible faceted field bevel (zero glare overlays)
    t.inputNormal = QStringLiteral(
        "background-color: %1;"
        "border-top: 1px solid %2; border-left: 1px solid %3; border-right: 1px solid %4; border-bottom: 1px solid %5;"
        "border-radius: %6;"
        "outline: none;")
        .arg(pal.inputBg, pal.fTop, pal.fLeft, pal.fRight, pal.fBot, t.inputRadius);

    t.inputHover = QStringLiteral(
        "border: 1px solid %1;"
        "border-top: 1px solid %1;"
        "background-color: %2;")
        .arg(pal.borderHover, inputHoverBg.name());

    t.inputFocus = QStringLiteral(
        "border: 1px solid %1;"
        "border-top: 1px solid %1;"
        "background-color: %2;")
        .arg(pal.accent, inputFocusBg.name());

    t.groupBoxRule = QStringLiteral(
        "background-color: %1;"
        "border-top: 1px solid %3; border-left: 1px solid %4; border-right: 1px solid %5; border-bottom: 1px solid %6;"
        "border-radius: %2;"
        "margin-top: 14px;"
        "padding: 16px 12px 11px 12px;")
        .arg(pal.card, t.cardRadius, pal.fTop, pal.fLeft, pal.fRight, pal.fBot);

    t.groupTitleRule = QStringLiteral(
        "subcontrol-origin: margin; subcontrol-position: top left; top: 1px; left: 12px;"
        "padding: 2px 10px; border-radius: 6px; font-weight: 700; font-size: 12px;"
        "color: %1; background-color: %2; border: 1px solid %3;")
        .arg(pal.is_light ? pal.accent : t.accentLight.name(), pal.surface, pal.border);

    const auto jewel = StormTheme::JewelButtonGradient(t.accent.name());
    const QString accFg = jewel.fg;
    t.btnPrimaryNormal = QStringLiteral(
        "background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %1, stop:1 %2);"
        "color: %5;"
        "border: 1px solid %3;"
        "border-radius: %4;"
        "padding: 4px 14px;"
        "min-height: 26px;"
        "font-weight: 700;"
        "outline: none;")
        .arg(jewel.top, jewel.bot, t.accentLight.name(), t.btnRadius, accFg);

    t.btnPrimaryHover = QStringLiteral(
        "background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %1, stop:1 %2);"
        "color: #FFFFFF;"
        "border: 1px solid %3;")
        .arg(QColor(jewel.top).lighter(110).name(), jewel.top, t.accentLight.name());

    t.btnPrimaryPressed = QStringLiteral(
        "background: %1;"
        "color: #FFFFFF;"
        "border: 1px solid %2;"
        "padding: 5px 14px 3px 14px;")
        .arg(jewel.bot, t.accentLight.name());

    t.tabPaneRule = QStringLiteral(
        "border: none; border-radius: %1; background-color: %2; top: 0px;")
        .arg(t.cardRadius, pal.bg);

    t.tabRule = QStringLiteral(
        "QTabBar::tab {"
        "  background-color: %1; color: %2; border: 1px solid transparent;"
        "  border-radius: %3; padding: 6px 14px; margin: 2px 4px 4px 0px; font-weight: 600;"
        "}"
        "QTabBar::tab:hover {"
        "  background-color: %4; color: %5; border: 1px solid %7;"
        "}"
        "QTabBar::tab:selected {"
        "  background-color: %6; color: %5; border: 1.5px solid %7; font-weight: 700;"
        "}")
        .arg(pal.card, pal.textPrimary, t.tabRadius,
             accentTintSoft, pal.textPrimary, accentSelBg, pal.accent);

    t.selectorListRule = QStringLiteral(
        "QListWidget#selectorList, QListWidget#perGameSelectorList {"
        "  background-color: %1; border: 1px solid %8; border-radius: %2; padding: 5px; outline: none;"
        "}"
        "QListWidget#selectorList::item, QListWidget#perGameSelectorList::item {"
        "  color: %3; background: transparent; border: 1px solid transparent; border-radius: %4;"
        "  padding: 7px 12px; font-size: 12.5px; font-weight: 600; margin-bottom: 2px;"
        "}"
        "QListWidget#selectorList::item:hover, QListWidget#perGameSelectorList::item:hover {"
        "  color: %3; background-color: %5; border: 1px solid %7;"
        "}"
        "QListWidget#selectorList::item:selected, QListWidget#perGameSelectorList::item:selected {"
        "  color: %3; background-color: %6; border: 1.5px solid %7; font-weight: 700;"
        "}")
        .arg(surfGlass, t.cardRadius, pal.textPrimary, t.btnRadius, accentTintSoft, accentSelBg, pal.accent, pal.border);

    return t;
}

QString BuildIndicatorControlsQss(const StormTheme::Palette& pal) {
    const QColor border_col(pal.border);
    const QColor input_col(pal.inputBg);
    const QColor acc_col(pal.accent.isEmpty() ? QStringLiteral("#8B5CF6") : pal.accent);
    const QString acc = acc_col.name();
    const QString acc_hover = pal.accentHover.isEmpty() ? acc : pal.accentHover;
    const QString dis_border = RgbaCss(border_col, 120);
    const QString dis_bg = RgbaCss(input_col, 120);
    const QString dis_acc = RgbaCss(acc_col, 110);

    return QStringLiteral(
        "QCheckBox::indicator, QGroupBox::indicator, QTreeView::indicator, QTableView::indicator, QListView::indicator {"
        "  width: 16px; height: 16px; border-radius: 4px; background: %1; border: 1.5px solid %2; image: none; }"
        "QCheckBox::indicator:hover, QGroupBox::indicator:hover, QTreeView::indicator:hover, QTableView::indicator:hover, QListView::indicator:hover,"
        "QCheckBox::indicator:unchecked:hover, QGroupBox::indicator:unchecked:hover, QTreeView::indicator:unchecked:hover, QTableView::indicator:unchecked:hover, QListView::indicator:unchecked:hover {"
        "  border: 1.5px solid %3; image: none; }"
        "QCheckBox::indicator:checked, QGroupBox::indicator:checked, QTreeView::indicator:checked, QTableView::indicator:checked, QListView::indicator:checked {"
        "  width: 16px; height: 16px; border-radius: 4px;"
        "  background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 %3, stop:1 %4); border: 1.5px solid %3; image: url(:/icons/check_white.png); }"
        "QCheckBox::indicator:checked:hover, QGroupBox::indicator:checked:hover, QTreeView::indicator:checked:hover, QTableView::indicator:checked:hover, QListView::indicator:checked:hover {"
        "  border: 1.5px solid %4; image: url(:/icons/check_white.png); }"
        "QCheckBox::indicator:disabled, QGroupBox::indicator:disabled, QTreeView::indicator:disabled, QTableView::indicator:disabled, QListView::indicator:disabled {"
        "  border: 1.5px solid %5; background: %6; image: none; }"
        "QCheckBox::indicator:checked:disabled, QGroupBox::indicator:checked:disabled, QTreeView::indicator:checked:disabled, QTableView::indicator:checked:disabled, QListView::indicator:checked:disabled {"
        "  background: %7; border: 1.5px solid %7; image: url(:/icons/check_white.png); }"
        "QRadioButton::indicator { width: 16px; height: 16px; border-radius: 8px; border: 1.5px solid %2; background: %1; image: none; }"
        "QRadioButton::indicator:hover, QRadioButton::indicator:unchecked:hover { border: 1.5px solid %3; image: none; }"
        "QRadioButton::indicator:checked {"
        "  width: 16px; height: 16px; border-radius: 8px; border: 2px solid %3;"
        "  background: qradialgradient(cx:0.5, cy:0.5, radius:0.45, fx:0.5, fy:0.5, stop:0 %3, stop:0.65 %3, stop:0.72 %1, stop:1 %1); image: none; }"
        "QRadioButton::indicator:checked:hover { border: 2px solid %4; image: none; }"
        "QRadioButton::indicator:disabled { border: 1.5px solid %5; background: %6; image: none; }"
        "QRadioButton::indicator:checked:disabled {"
        "  border: 2px solid %7;"
        "  background: qradialgradient(cx:0.5, cy:0.5, radius:0.45, fx:0.5, fy:0.5, stop:0 %7, stop:0.65 %7, stop:0.72 %1, stop:1 %1); image: none; }")
        .arg(pal.inputBg, pal.border, acc, acc_hover, dis_border, dis_bg, dis_acc);
}

QString BuildInputSubcontrolsQss(const StormTheme::Palette& pal, const DerivedTokens& t) {
    const QColor acc_col(pal.accent.isEmpty() ? QStringLiteral("#8B5CF6") : pal.accent);
    const QColor sec_col(pal.textSecondary);
    const QString combo_arrow = StormIcons::GetThemedArrowPath(acc_col, false, 16);
    const QString spin_up = StormIcons::GetThemedArrowPath(sec_col, true, 16);
    const QString spin_down = StormIcons::GetThemedArrowPath(sec_col, false, 16);
    const QString spin_hover = RgbaCss(acc_col, pal.is_light ? 35 : 55);
    const QString spin_press = RgbaCss(acc_col, pal.is_light ? 70 : 100);

    return QStringLiteral(
        "QLineEdit { padding: 3px 10px; min-height: 30px; }"
        "QPlainTextEdit, QTextEdit { padding: 5px 10px; }"
        "QSpinBox, QDoubleSpinBox, QComboBox, QDateTimeEdit {"
        "  padding: 0px 26px 0px 10px; min-height: 30px;"
        "}"
        "QSpinBox QLineEdit, QDoubleSpinBox QLineEdit {"
        "  padding: 0px; margin: 0px; border: none; background: transparent; min-height: 0px;"
        "}"
        "QComboBox::drop-down {"
        "  subcontrol-origin: padding; subcontrol-position: top right; width: 24px;"
        "  margin: 0px; border: none;"
        "  border-top-right-radius: %1; border-bottom-right-radius: %1;"
        "  background-color: transparent;"
        "}"
        "QComboBox::down-arrow { image: url(\"%2\"); width: 12px; height: 12px; }"
        "QSpinBox::up-button, QDoubleSpinBox::up-button {"
        "  subcontrol-origin: border; subcontrol-position: top right; width: 22px;"
        "  border: none; border-left: 1px solid %3; border-bottom: 1px solid %3;"
        "  border-top-right-radius: %1; background-color: %4;"
        "}"
        "QSpinBox::down-button, QDoubleSpinBox::down-button {"
        "  subcontrol-origin: border; subcontrol-position: bottom right; width: 22px;"
        "  border: none; border-left: 1px solid %3;"
        "  border-bottom-right-radius: %1; background-color: %4;"
        "}"
        "QSpinBox::up-button:hover, QDoubleSpinBox::up-button:hover,"
        "QSpinBox::down-button:hover, QDoubleSpinBox::down-button:hover { background-color: %5; }"
        "QSpinBox::up-button:pressed, QDoubleSpinBox::up-button:pressed,"
        "QSpinBox::down-button:pressed, QDoubleSpinBox::down-button:pressed { background-color: %6; }"
        "QSpinBox::up-button:disabled, QDoubleSpinBox::up-button:disabled,"
        "QSpinBox::down-button:disabled, QDoubleSpinBox::down-button:disabled { background-color: transparent; border-color: rgba(148, 163, 184, 0.25); opacity: 0.45; }"
        "QSpinBox::up-arrow, QDoubleSpinBox::up-arrow { image: url(\"%7\"); width: 10px; height: 10px; }"
        "QSpinBox::down-arrow, QDoubleSpinBox::down-arrow { image: url(\"%8\"); width: 10px; height: 10px; }")
        .arg(t.inputRadius, combo_arrow, pal.border, pal.surface,
             spin_hover, spin_press, spin_up, spin_down);
}

QString BuildCoreControlsQss(const StormTheme::Palette& pal, const DerivedTokens& t) {
    QString qss;
    qss.reserve(8192);

    const QString active_font = ResolveActiveUiFontFamily();
    qss += BuildUniversalFontQss(active_font);
    qss += QStringLiteral(
        "QLabel, QCheckBox, QRadioButton { color: %1; background: transparent; background-color: transparent; outline: none; }"
        "QLabel:disabled, QCheckBox:disabled, QRadioButton:disabled { color: %3; }"
        "QLabel[hvFieldLabel=\"true\"] { font-weight: 700; }"
        "QWidget#StormSettingRow, QGroupBox QLabel, QGroupBox QCheckBox, QGroupBox QRadioButton { background: transparent; background-color: transparent; }"
        "QWidget#StormSettingRow[stormBoolCard=\"true\"] { background-color: %4; border: 1px solid %5; border-radius: 6px; padding: 2px 8px; }"
        "QWidget#StormSettingRow[stormBoolCard=\"true\"]:hover { border: 1px solid %6; }"
        "QTabWidget, QTabWidget > QStackedWidget, QTabWidget QStackedWidget, QStackedWidget {"
        "  background: %2; background-color: %2; color: %1;"
        "}"
        "QScrollArea, QScrollArea > QWidget, QScrollArea > QWidget > QWidget, "
        "QWidget#qt_scrollarea_viewport, QWidget#scrollAreaWidgetContents {"
        "  background: %2; background-color: %2; color: %1; border: none;"
        "}"
    ).arg(pal.textPrimary, pal.bg, pal.textSecondary, pal.card, pal.border, pal.borderHover);
    qss += QStringLiteral("QGroupBox { %1 color: %2; font-weight: bold; }")
               .arg(t.groupBoxRule, pal.textPrimary);
    qss += QStringLiteral("QGroupBox::title { %1 }").arg(t.groupTitleRule);
    qss += QStringLiteral("QTabWidget::pane { %1 }").arg(t.tabPaneRule);
    qss += t.tabRule;
    qss += t.selectorListRule;

    const QString acc_fg = StormTheme::ContrastTextForHex(pal.accent);
    const QString dis_input_bg = RgbaCss(QColor(pal.inputBg), pal.is_light ? 175 : 150);
    const QString dis_input_bd = RgbaCss(QColor(pal.border), 120);
    const QString dis_fg = RgbaCss(QColor(pal.textSecondary), 165);
    const QString dis_handle_bg = MixColors(QColor(pal.border), QColor(pal.textSecondary), 0.30).name();
    const QString dis_handle_bd = QColor(pal.border).name();
    const QString acc_dark_fg = StormTheme::ContrastTextForHex(t.accentDark.name());
    const QString focus_ring = pal.is_light ? t.accentDark.name() : t.accentLight.name();
    const QString acc_sel_bg = RgbaCss(t.accent, pal.is_light ? 36 : 56);
    // 3D Recessed Input Fields, SpinBoxes, PlainTextEdit, QTextEdit & Dropdowns
    qss += QStringLiteral(
        "QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox, QDateTimeEdit, QPlainTextEdit, QTextEdit {"
        "  %1"
        "  color: %2;"
        "  font-size: 12px;"
        "  selection-background-color: %3; selection-color: %9;"
        "}"
        "QLineEdit:hover, QSpinBox:hover, QDoubleSpinBox:hover, QComboBox:hover, QDateTimeEdit:hover, QPlainTextEdit:hover, QTextEdit:hover {"
        "  %4"
        "}"
        "QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus, QComboBox:on, QDateTimeEdit:focus, QPlainTextEdit:focus, QTextEdit:focus {"
        "  %5"
        "}"
        "QLineEdit:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled, QComboBox:disabled, QDateTimeEdit:disabled, QPlainTextEdit:disabled, QTextEdit:disabled {"
        "  background-color: %10; border: 1px solid %11; color: %12;"
        "}"
        "QComboBox::drop-down:disabled { background-color: transparent; }"
        "QComboBoxPrivateContainer, QComboBox QListView, QComboBox QAbstractItemView {"
        "  background-color: %8; color: %2; border: 1px solid %6; border-radius: %7;"
        "  selection-background-color: %13; selection-color: %2; outline: none; padding: 4px;"
        "}"
        "QComboBox QAbstractItemView::item {"
        "  min-height: 26px; padding: 4px 10px; border-radius: 5px; color: %2; border: 1px solid transparent; background: transparent;"
        "}"
        "QComboBox QAbstractItemView::item:selected, QComboBox QAbstractItemView::item:hover {"
        "  background-color: %13; color: %2; border: 1.5px solid %3;"
        "}")
        .arg(t.inputNormal, pal.textPrimary, pal.accent, t.inputHover, t.inputFocus,
             pal.border, t.inputRadius, pal.card, acc_fg, dis_input_bg, dis_input_bd, dis_fg, acc_sel_bg);
    qss += BuildInputSubcontrolsQss(pal, t);

    // STORM PRISM 5.0.0 Volumetric Jewel-Gradient Sliders & Accessible Disabled States
    qss += QStringLiteral(
        "QGroupBox QWidget:disabled, QScrollArea QWidget:disabled, QWidget#unsafe_widget, QWidget#unsafe_widget:disabled {"
        "  background: transparent; background-color: transparent;"
        "}"
        "QWidget#StormSliderContainer, QWidget#StormSliderContainer:disabled, QSlider, QSlider:disabled {"
        "  background: transparent; background-color: transparent; border: none; min-height: 28px;"
        "}"
        "QSlider::groove:horizontal {"
        "  border: 1px solid %1; height: 7px; background: %2; border-radius: 3px;"
        "}"
        "QSlider::groove:horizontal:disabled {"
        "  border: 1px solid rgba(148, 163, 184, 0.32); height: 7px; background: rgba(148, 163, 184, 0.16); border-radius: 3px;"
        "}"
        "QSlider::sub-page:horizontal {"
        "  background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 %3, stop:1 %4); border: 1px solid %3; border-radius: 3px;"
        "}"
        "QSlider::add-page:horizontal {"
        "  background: %2; border-radius: 3px;"
        "}"
        "QSlider[stormReversed=\"true\"]::sub-page:horizontal {"
        "  background: %2; border-radius: 3px;"
        "}"
        "QSlider[stormReversed=\"true\"]::add-page:horizontal {"
        "  background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 %3, stop:1 %4); border: 1px solid %3; border-radius: 3px;"
        "}"
        "QSlider::sub-page:horizontal:disabled, QSlider[stormReversed=\"true\"]::add-page:horizontal:disabled {"
        "  background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 rgba(139, 92, 246, 0.35), stop:1 rgba(148, 163, 184, 0.42)); border-radius: 3px;"
        "}"
        "QSlider::add-page:horizontal:disabled, QSlider[stormReversed=\"true\"]::sub-page:horizontal:disabled {"
        "  background: rgba(148, 163, 184, 0.16); border-radius: 3px;"
        "}"
        "QSlider::handle:horizontal {"
        "  background: qradialgradient(cx:0.35, cy:0.3, radius:0.8, fx:0.35, fy:0.3, stop:0 #FFFFFF, stop:0.65 %4, stop:1 %3);"
        "  border: 2px solid #FFFFFF; width: 15px; height: 15px; margin: -6px 0px; border-radius: 7px;"
        "}"
        "QSlider::handle:horizontal:hover { background: #FFFFFF; border: 2.5px solid %4; }"
        "QSlider::handle:horizontal:focus { background: #FFFFFF; border: 2.5px solid %7; }"
        "QSlider::handle:horizontal:pressed { background: %3; border: 2.5px solid #FFFFFF; }"
        "QSlider::handle:horizontal:disabled { background: %5; border: 2px solid %6; }")
        .arg(pal.border, pal.inputBg, pal.accent, t.accentLight.name(), dis_handle_bg, dis_handle_bd,
             pal.is_light ? t.accentDark.name() : QStringLiteral("#FFFFFF"));
    qss += BuildIndicatorControlsQss(pal);
    qss += QStringLiteral(
        "QTabBar::tab:focus { border: 1.5px solid %1; }"
        "QTabBar::tab:disabled { color: %2; background-color: %3; }"
        "QCheckBox:focus, QRadioButton:focus { color: %4; }"
        "QCheckBox::indicator:focus, QRadioButton::indicator:focus { border: 2px solid %1; }"
        "QSplitter::handle { background-color: %5; border-radius: 2px; }"
        "QSplitter::handle:horizontal { width: 5px; margin: 4px 1px; }"
        "QSplitter::handle:vertical { height: 5px; margin: 1px 4px; }"
        "QSplitter::handle:hover, QSplitter::handle:pressed { background-color: %4; }"
        "QAbstractScrollArea::corner { background-color: %6; border: none; }")
        .arg(focus_ring, dis_fg, dis_input_bg, pal.accent, pal.border, pal.surface);

    // Cards, Volumetric Sections & Frames across all 13 themes
    const QString dis_menu_fg = RgbaCss(QColor(pal.textPrimary), pal.is_light ? 105 : 108);
    qss += QStringLiteral(
        "QFrame#StormCard, QFrame[stormCard=\"true\"] {"
        "  background-color: %1; border: 1px solid %2; border-radius: %3;"
        "}"
        "QMenu {"
        "  background-color: %1; color: %4; border: 1px solid %2; border-radius: 8px; padding: 4px;"
        "}"
        "QMenu::item {"
        "  padding: 5px 18px 5px 12px; border-radius: 5px; border: 1px solid transparent; color: %4;"
        "}"
        "QMenu::item:selected {"
        "  background-color: %6; color: %4; border: 1.5px solid %5; font-weight: 600;"
        "}"
        "QMenu::item:disabled { color: %7; background-color: transparent; }"
        "QMenu::item:disabled:selected { color: %7; background-color: transparent; border: 1px solid transparent; font-weight: normal; }"
        "QMenu::separator {"
        "  height: 1px; background: %2; margin: 4px 6px;"
        "}"
        "QToolTip {"
        "  background-color: %1; color: %4; border: 1px solid %2; border-radius: 6px; padding: 5px 9px; font-size: 11px;"
        "}")
        .arg(pal.card, pal.border, t.cardRadius, pal.textPrimary, pal.accent, acc_sel_bg, dis_menu_fg);

    // Tables, Headers & Lists (Soft translucent active selection keeping icons visible)
    qss += QStringLiteral(
        "QTableWidget, QTableView, QTreeWidget, QTreeView, QListWidget {"
        "  background-color: %1; alternate-background-color: %2; color: %3;"
        "  border: 1px solid %4; gridline-color: %4; outline: none;"
        "  selection-background-color: %7; selection-color: %3;"
        "}"
        "QTableWidget::item, QTableView::item, QTreeWidget::item, QTreeView::item, QListWidget::item {"
        "  border: none; outline: none; padding: 4px 6px;"
        "}"
        "QTableWidget::item:selected, QTableView::item:selected, QTreeWidget::item:selected, QTreeView::item:selected, QListWidget::item:selected {"
        "  background-color: %7; color: %3; border: 1px solid %5;"
        "}"
        "QHeaderView::section {"
        "  background-color: %6;"
        "  color: %3; border: none; border-right: 1px solid %4; border-bottom: 1px solid %4;"
        "  padding: 6px 10px; font-weight: 700; text-align: center; qproperty-alignment: AlignCenter;"
        "}"
        "QTableCornerButton::section, QTableView QTableCornerButton::section, QTableWidget QTableCornerButton::section {"
        "  background-color: %6; border: none; border-right: 1px solid %4; border-bottom: 1px solid %4;"
        "}")
        .arg(pal.inputBg, pal.card, pal.textPrimary, pal.border, pal.accent, pal.surface, acc_sel_bg);

    // Themed ScrollBars (opaque theme surface track + margin: 0px so table/tree text never bleeds behind)
    qss += QStringLiteral(
        "QScrollBar:vertical {"
        "  background-color: %3; width: 9px; margin: 0px; border: none;"
        "}"
        "QScrollBar::handle:vertical {"
        "  background: %1; min-height: 28px; border-radius: 4px; margin: 2px 1px;"
        "}"
        "QScrollBar::handle:vertical:hover { background: %2; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; background: none; border: none; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: %3; }"
        "QScrollBar:horizontal {"
        "  background-color: %3; height: 9px; margin: 0px; border: none;"
        "}"
        "QScrollBar::handle:horizontal {"
        "  background: %1; min-width: 28px; border-radius: 4px; margin: 1px 2px;"
        "}"
        "QScrollBar::handle:horizontal:hover { background: %2; }"
        "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0px; background: none; border: none; }"
        "QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: %3; }")
        .arg(RgbaCss(t.accent, 115), pal.accent, pal.surface);

    // Clean Elevated Default Buttons + Complete Semantic stormVariant Rules
    const QColor sec_top = pal.is_light ? QColor(pal.surface) : MixColors(QColor(pal.card), QColor(pal.cardAlt), 0.55);
    const QColor sec_bot = pal.is_light ? QColor(pal.card) : QColor(pal.buttonBg);
    const QColor sec_border = pal.is_light ? QColor(pal.borderHover) : MixColors(QColor(pal.border), t.accent, 0.28);
    const QString sec_checked_bg = RgbaCss(t.accent, pal.is_light ? 38 : 60);
    const QString sec_checked_fg = pal.is_light ? t.accentDark.name() : pal.textPrimary;

    const QColor succ_col(QStringLiteral("#047857"));
    const QColor succ_top_col(QStringLiteral("#059669"));
    const QColor succ_hover_col(pal.is_light ? QStringLiteral("#059669") : QStringLiteral("#047857"));
    const QColor succ_press_col(QStringLiteral("#065F46"));
    const QString succ_border_col(pal.is_light ? QStringLiteral("#047857") : QStringLiteral("#34D399"));
    const QString succ_fg = StormTheme::ContrastTextForHex(succ_col.name());
    const QString succ_hover_fg = StormTheme::ContrastTextForHex(succ_hover_col.name());
    const QString succ_press_fg = StormTheme::ContrastTextForHex(succ_press_col.name());
    const QString succ_focus_bd = pal.is_light ? QStringLiteral("#064E3B") : QStringLiteral("#A7F3D0");
    const QString succ_dis_bg = RgbaCss(succ_col, pal.is_light ? 26 : 30);
    const QString succ_dis_bd = RgbaCss(succ_col, 85);

    const QColor dng_col(pal.is_light ? QStringLiteral("#DC2626") : QStringLiteral("#EF4444"));
    const QColor dng_press_col(pal.is_light ? QStringLiteral("#B91C1C") : QStringLiteral("#DC2626"));
    const QString dng_soft_bg = pal.is_light ? QStringLiteral("#FEE2E2") : QStringLiteral("#3B1218");
    const QString dng_soft_fg = pal.is_light ? QStringLiteral("#991B1B") : QStringLiteral("#FCA5A5");
    const QString dng_hover_fg = StormTheme::ContrastTextForHex(dng_col.name());
    const QString dng_press_fg = StormTheme::ContrastTextForHex(dng_press_col.name());
    const QString dng_focus_bd = pal.is_light ? QStringLiteral("#7F1D1D") : QStringLiteral("#FECACA");
    const QString dng_dis_bg = RgbaCss(dng_col, pal.is_light ? 20 : 24);
    const QString dng_dis_bd = RgbaCss(dng_col, 75);
    const QString pri_dis_bg = RgbaCss(t.accent, pal.is_light ? 26 : 32);
    const QString pri_dis_bd = RgbaCss(t.accent, 85);
    const QString chip_hover_bg = RgbaCss(t.accent, pal.is_light ? 28 : 44);
    const QString chip_press_bg = RgbaCss(t.accent, pal.is_light ? 48 : 74);
    const QString btn_checked = QStringLiteral("background: %1; background-color: %1; color: %2; border: 1.5px solid %3; border-radius: %4; padding: 4px 12px; font-weight: 700;").arg(acc_sel_bg, pal.textPrimary, pal.accent, t.btnRadius);
    const QString btn_checked_hover = QStringLiteral("background: %1; background-color: %1; color: %2; border: 1.5px solid %3; border-radius: %4; padding: 4px 12px; font-weight: 700;").arg(RgbaCss(t.accent, pal.is_light ? 56 : 82), pal.textPrimary, t.accentLight.name(), t.btnRadius);
    qss += QStringLiteral(
        "QPushButton, QDialogButtonBox QPushButton, QToolButton, QCommandLinkButton, QWizard QPushButton, QMessageBox QPushButton, QPushButton[flat=\"true\"], QToolButton[flat=\"true\"] { %1 color: %2; font-weight: 600; min-height: 24px; }"
        "QPushButton:hover, QDialogButtonBox QPushButton:hover, QToolButton:hover, QCommandLinkButton:hover, QWizard QPushButton:hover, QMessageBox QPushButton:hover, QPushButton[flat=\"true\"]:hover, QToolButton[flat=\"true\"]:hover { %3 color: %2; }"
        "QPushButton:pressed, QDialogButtonBox QPushButton:pressed, QToolButton:pressed, QCommandLinkButton:pressed, QWizard QPushButton:pressed, QMessageBox QPushButton:pressed, QPushButton[flat=\"true\"]:pressed, QToolButton[flat=\"true\"]:pressed { %4 color: %2; }"
        "QPushButton:focus, QDialogButtonBox QPushButton:focus, QToolButton:focus, QCommandLinkButton:focus, QWizard QPushButton:focus, QMessageBox QPushButton:focus { border: 1.5px solid %11; outline: none; }"
        "QPushButton:checked, QDialogButtonBox QPushButton:checked, QToolButton:checked, QCommandLinkButton:checked { %13 }"
        "QPushButton:checked:hover, QDialogButtonBox QPushButton:checked:hover, QToolButton:checked:hover, QCommandLinkButton:checked:hover { %14 }"
        "QPushButton:disabled, QDialogButtonBox QPushButton:disabled, QToolButton:disabled { background-color: %6; color: %7; border: 1px solid %12; border-radius: %8; padding: 6px 16px; }"
        "QPushButton:default, QDialogButtonBox QPushButton:default, QWizard QPushButton:default, QMessageBox QPushButton:default, QPushButton[primary=\"true\"], QToolButton[primary=\"true\"] { %5 }"
        "QPushButton:default:hover, QDialogButtonBox QPushButton:default:hover, QWizard QPushButton:default:hover, QMessageBox QPushButton:default:hover, QPushButton[primary=\"true\"]:hover, QToolButton[primary=\"true\"]:hover { %9 }"
        "QPushButton:default:pressed, QDialogButtonBox QPushButton:default:pressed, QWizard QPushButton:default:pressed, QMessageBox QPushButton:default:pressed, QPushButton[primary=\"true\"]:pressed, QToolButton[primary=\"true\"]:pressed { %10 }"
        "QPushButton:default:focus, QDialogButtonBox QPushButton:default:focus, QPushButton[primary=\"true\"]:focus { border: 1.5px solid %11; }"
        "QDialogButtonBox QPushButton { min-width: 84px; }"
        "QLineEdit QToolButton, QLineEdit QToolButton:hover, QLineEdit QToolButton:pressed, QLineEdit QToolButton:focus, QLineEdit QToolButton[flat=\"true\"] { padding: 0px; margin: 0px; min-height: 0px; min-width: 0px; border: none; background: transparent; }")
        .arg(t.btnNormal, pal.textPrimary, t.btnHover, t.btnPressed, t.btnPrimaryNormal,
             dis_input_bg, dis_fg, t.btnRadius,
             t.btnPrimaryHover, t.btnPrimaryPressed, focus_ring, dis_input_bd,
             btn_checked, btn_checked_hover);

    // Semantic button variants: primary, secondary, success, danger, chip
    qss += QStringLiteral(
        "QPushButton[stormVariant=\"primary\"], QToolButton[stormVariant=\"primary\"] {"
        "  %1"
        "}"
        "QPushButton[stormVariant=\"primary\"]:hover, QToolButton[stormVariant=\"primary\"]:hover {"
        "  %2"
        "}"
        "QPushButton[stormVariant=\"primary\"]:pressed, QToolButton[stormVariant=\"primary\"]:pressed {"
        "  %3"
        "}"
        "QPushButton[stormVariant=\"primary\"]:focus, QToolButton[stormVariant=\"primary\"]:focus {"
        "  border: 1.5px solid %4;"
        "}"
        "QPushButton[stormVariant=\"primary\"]:checked, QToolButton[stormVariant=\"primary\"]:checked {"
        "  background: %5; color: %6; border: 1px solid %7;"
        "}"
        "QPushButton[stormVariant=\"primary\"]:disabled, QToolButton[stormVariant=\"primary\"]:disabled {"
        "  background: %8; color: %9; border: 1px solid %10; border-radius: %11; padding: 6px 16px;"
        "}")
        .arg(t.btnPrimaryNormal, t.btnPrimaryHover, t.btnPrimaryPressed, focus_ring,
             t.accentDark.name(), acc_dark_fg, t.accentLight.name(),
             pri_dis_bg, dis_fg, pri_dis_bd, t.btnRadius);
    qss += QStringLiteral(
        "QPushButton[stormVariant=\"secondary\"], QToolButton[stormVariant=\"secondary\"] {"
        "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %1, stop:1 %2);"
        "  color: %3; border: 1px solid %4; border-radius: %5;"
        "  padding: 6px 16px; font-weight: 600; min-height: 24px;"
        "}"
        "QPushButton[stormVariant=\"secondary\"]:hover, QToolButton[stormVariant=\"secondary\"]:hover {"
        "  background: %6; color: %3; border: 1px solid %7;"
        "}"
        "QPushButton[stormVariant=\"secondary\"]:pressed, QToolButton[stormVariant=\"secondary\"]:pressed {"
        "  background: %8; color: %3; border: 1px solid %7; padding: 7px 16px 5px 16px;"
        "}"
        "QPushButton[stormVariant=\"secondary\"]:focus, QToolButton[stormVariant=\"secondary\"]:focus {"
        "  border: 1.5px solid %9;"
        "}"
        "QPushButton[stormVariant=\"secondary\"]:checked, QToolButton[stormVariant=\"secondary\"]:checked {"
        "  background: %10; color: %11; border: 1px solid %7; font-weight: 700;"
        "}"
        "QPushButton[stormVariant=\"secondary\"]:checked:hover, QToolButton[stormVariant=\"secondary\"]:checked:hover {"
        "  background: %12; color: %11; border: 1px solid %9;"
        "}"
        "QPushButton[stormVariant=\"secondary\"]:disabled, QToolButton[stormVariant=\"secondary\"]:disabled {"
        "  background: %13; color: %14; border: 1px solid %15; border-radius: %5; padding: 6px 16px;"
        "}")
        .arg(sec_top.name(), sec_bot.name(), pal.textPrimary, sec_border.name(), t.btnRadius,
             pal.cardAlt, pal.accent, pal.surface, focus_ring, sec_checked_bg, sec_checked_fg)
        .arg(chip_press_bg, dis_input_bg, dis_fg, dis_input_bd);
    qss += QStringLiteral(
        "QPushButton[stormVariant=\"success\"], QToolButton[stormVariant=\"success\"] {"
        "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %1, stop:1 %2);"
        "  color: %3; border: 1px solid %12; border-radius: %4;"
        "  padding: 6px 16px; font-weight: 700; min-height: 24px;"
        "}"
        "QPushButton[stormVariant=\"success\"]:hover, QToolButton[stormVariant=\"success\"]:hover {"
        "  background: %13; color: %5; border: 1px solid %6;"
        "}"
        "QPushButton[stormVariant=\"success\"]:pressed, QToolButton[stormVariant=\"success\"]:pressed {"
        "  background: %7; color: %8; border: 1px solid %12; padding: 7px 16px 5px 16px;"
        "}"
        "QPushButton[stormVariant=\"success\"]:focus, QToolButton[stormVariant=\"success\"]:focus {"
        "  border: 1.5px solid %6;"
        "}"
        "QPushButton[stormVariant=\"success\"]:checked, QToolButton[stormVariant=\"success\"]:checked {"
        "  background: %7; color: %8; border: 1px solid %12;"
        "}"
        "QPushButton[stormVariant=\"success\"]:disabled, QToolButton[stormVariant=\"success\"]:disabled {"
        "  background: %9; color: %10; border: 1px solid %11; border-radius: %4; padding: 6px 16px;"
        "}")
        .arg(succ_top_col.name(), succ_col.name(), succ_fg, t.btnRadius, succ_hover_fg,
             succ_focus_bd, succ_press_col.name(), succ_press_fg, succ_dis_bg, dis_fg, succ_dis_bd)
        .arg(succ_border_col, succ_hover_col.name());
    qss += QStringLiteral(
        "QPushButton[stormVariant=\"danger\"], QToolButton[stormVariant=\"danger\"] {"
        "  background: %1; color: %2; border: 1px solid %3; border-radius: %4;"
        "  padding: 6px 16px; font-weight: 700; min-height: 24px;"
        "}"
        "QPushButton[stormVariant=\"danger\"]:hover, QToolButton[stormVariant=\"danger\"]:hover {"
        "  background: %3; color: %5; border: 1px solid %6;"
        "}"
        "QPushButton[stormVariant=\"danger\"]:pressed, QToolButton[stormVariant=\"danger\"]:pressed {"
        "  background: %7; color: %8; border: 1px solid %6; padding: 7px 16px 5px 16px;"
        "}"
        "QPushButton[stormVariant=\"danger\"]:focus, QToolButton[stormVariant=\"danger\"]:focus {"
        "  border: 1.5px solid %6;"
        "}"
        "QPushButton[stormVariant=\"danger\"]:checked, QToolButton[stormVariant=\"danger\"]:checked {"
        "  background: %3; color: %5; border: 1px solid %6;"
        "}"
        "QPushButton[stormVariant=\"danger\"]:disabled, QToolButton[stormVariant=\"danger\"]:disabled {"
        "  background: %9; color: %10; border: 1px solid %11; border-radius: %4; padding: 6px 16px;"
        "}")
        .arg(dng_soft_bg, dng_soft_fg, dng_col.name(), t.btnRadius, dng_hover_fg,
             dng_focus_bd, dng_press_col.name(), dng_press_fg, dng_dis_bg, dis_fg, dng_dis_bd);

    const QString chip_acc_hover = pal.accentHover.isEmpty() ? pal.accent : pal.accentHover;
    qss += QStringLiteral(
        "QPushButton[stormVariant=\"chip\"], QToolButton[stormVariant=\"chip\"] {"
        "  background: %1; color: %2; border: 1px solid %3; border-radius: 6px;"
        "  padding: 4px 12px; font-weight: 600; font-size: 8.5pt; min-height: 22px;"
        "}"
        "QPushButton[stormVariant=\"chip\"]:hover, QToolButton[stormVariant=\"chip\"]:hover {"
        "  background: %4; color: %5; border: 1px solid %6;"
        "}"
        "QPushButton[stormVariant=\"chip\"]:pressed, QToolButton[stormVariant=\"chip\"]:pressed {"
        "  background: %7; color: %5; border: 1px solid %6;"
        "}"
        "QPushButton[stormVariant=\"chip\"]:focus, QToolButton[stormVariant=\"chip\"]:focus {"
        "  border: 1.5px solid %8;"
        "}"
        "QPushButton[stormVariant=\"chip\"]:checked, QToolButton[stormVariant=\"chip\"]:checked {"
        "  background: %4; color: %5; border: 1.5px solid %6; font-weight: 700;"
        "}"
        "QPushButton[stormVariant=\"chip\"]:checked:hover, QToolButton[stormVariant=\"chip\"]:checked:hover {"
        "  background: %7; color: %5; border: 1.5px solid %9;"
        "}"
        "QPushButton[stormVariant=\"chip\"]:disabled, QToolButton[stormVariant=\"chip\"]:disabled {"
        "  background: %10; color: %11; border: 1px solid %12; border-radius: 6px; padding: 4px 12px;"
        "}")
        .arg(pal.surface, pal.textPrimary, pal.border, chip_hover_bg, pal.textPrimary, pal.accent,
             chip_press_bg, focus_ring, chip_acc_hover, dis_input_bg, dis_fg, dis_input_bd);

    // Themed Progress Bars & ComboBox Dropdown Popups
    qss += QStringLiteral(
        "QProgressBar {"
        "  background-color: %1; color: %2; border: 1px solid %3; border-radius: %4;"
        "  text-align: center; min-height: 18px; font-weight: 600;"
        "}"
        "QProgressBar::chunk {"
        "  background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 %5, stop:1 %6);"
        "  border-radius: %4;"
        "}"
        "")
        .arg(pal.inputBg, pal.textPrimary, pal.border, t.btnRadius,
             pal.accent, RgbaCss(t.accent, 210));
    return qss;
}

bool IsNativeSystemDialog(const QDialog* dlg) {
    return !dlg || dlg->inherits("QFileDialog") || dlg->inherits("QColorDialog") ||
           dlg->inherits("QFontDialog") || dlg->inherits("QPrintDialog") ||
           dlg->inherits("QErrorMessage");
}

QString ComputeThemeSignature(const StormTheme::Palette& pal) {
    return QStringLiteral("%1|%2|%3|%4|%5|%6").arg(
        QString::fromStdString(GetActiveDesignId()),
        pal.bg, pal.surface, pal.accent, pal.textPrimary,
        QString::fromStdString(UISettings::values.ui_font.GetValue()));
}

class GlobalDesignAnimator final : public QObject {
public:
    explicit GlobalDesignAnimator(QObject* parent = nullptr) : QObject(parent) {}

private:
    std::unordered_map<QWidget*, QPointer<QPropertyAnimation>> m_fade_anims;
    std::unordered_map<QObject*, QPointer<QWidget>> m_last_pages;

    void StopPageFadeAnim(QWidget* page) {
        if (!page) {
            return;
        }
        if (const auto it = m_fade_anims.find(page); it != m_fade_anims.end()) {
            if (QPropertyAnimation* prev = it->second.data()) {
                prev->stop();
                prev->deleteLater();
            }
            m_fade_anims.erase(it);
        }
        if (auto* prev_eff = qobject_cast<QGraphicsOpacityEffect*>(page->graphicsEffect())) {
            prev_eff->setOpacity(1.0);
            page->setGraphicsEffect(nullptr);
        }
    }

    void StartPageFadeIn(QObject* container, QWidget* page) {
        if (const auto lit = m_last_pages.find(container); lit != m_last_pages.end()) {
            if (QWidget* prev_page = lit->second.data(); prev_page && prev_page != page) {
                StopPageFadeAnim(prev_page);
            }
        }
        if (!page || page->inherits("GRenderWindow") || page->property("isGameView").toBool() ||
            page->inherits("ConfigureInput") || page->inherits("ConfigureInputPlayer") ||
            page->objectName() == QLatin1String("controllerFrame") ||
            page->findChild<QWidget*>(QStringLiteral("controllerFrame")) != nullptr ||
            page->findChild<QWidget*>(QStringLiteral("ConfigureInput")) != nullptr ||
            page->findChild<QWidget*>(QStringLiteral("ConfigureInputPlayer")) != nullptr) {
            if (page) { StopPageFadeAnim(page); }
            return;
        }
        // W-12: stop any running animation and reset opacity to 1.0 before starting a new fade.
        StopPageFadeAnim(page);
        if (!page->property("_stormFadeTracked").toBool()) {
            page->setProperty("_stormFadeTracked", true);
            connect(page, &QObject::destroyed, this, [this, page]() { m_fade_anims.erase(page); });
        }

        auto* effect = new QGraphicsOpacityEffect(page);
        effect->setOpacity(1.0);
        page->setGraphicsEffect(effect);
        auto* anim = new QPropertyAnimation(effect, "opacity", page);
        anim->setDuration(80);
        anim->setStartValue(0.65);
        anim->setEndValue(1.0);
        anim->setEasingCurve(QEasingCurve::OutQuad);

        QPointer<QWidget> safe_page(page);
        QPointer<QPropertyAnimation> safe_anim(anim);
        m_fade_anims[page] = safe_anim;
        m_last_pages[container] = safe_page;
        connect(anim, &QPropertyAnimation::finished, page, [this, safe_page, safe_anim]() {
            if (safe_page) {
                const auto it = m_fade_anims.find(safe_page.data());
                if (it != m_fade_anims.end() && it->second == safe_anim) {
                    if (auto* eff = qobject_cast<QGraphicsOpacityEffect*>(safe_page->graphicsEffect())) {
                        eff->setOpacity(1.0);
                    }
                    safe_page->setGraphicsEffect(nullptr);
                    m_fade_anims.erase(it);
                }
            }
            if (safe_anim) {
                safe_anim->deleteLater();
            }
        });
        anim->start();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (!watched || !event) {
            return QObject::eventFilter(watched, event);
        }

        const QEvent::Type type = event->type();
        // A-10: fast exit for all hot events (MouseMove, Paint, Timer, etc.) so this app-wide
        // filter does not run qobject_cast on every event in the application.
        if (type != QEvent::Show && type != QEvent::Hide && type != QEvent::Polish &&
            type != QEvent::EnabledChange && type != QEvent::DynamicPropertyChange &&
            type != QEvent::LayoutRequest && type != QEvent::PaletteChange &&
            type != QEvent::ThemeChange && type != QEvent::ApplicationPaletteChange &&
            type != QEvent::ApplicationFontChange && type != QEvent::FontChange &&
            type != QEvent::StyleChange && type != QEvent::LanguageChange) {
            return QObject::eventFilter(watched, event);
        }
        if (type == QEvent::LayoutRequest) {
            if (auto* w = qobject_cast<QWidget*>(watched)) {
                for (QAbstractButton* btn : w->findChildren<QAbstractButton*>(Qt::FindDirectChildrenOnly)) {
                    EnsureButtonTextFit(btn);
                }
            }
            return QObject::eventFilter(watched, event);
        }

        if (type == QEvent::Show) {
            if (auto* btn = qobject_cast<QAbstractButton*>(watched)) {
                EnsureButtonTextFit(btn);
            }
            if (auto* themed_w = qobject_cast<QWidget*>(watched)) {
                if (auto* dialog = qobject_cast<QDialog*>(themed_w)) {
                    if (dialog->isWindow() && dialog->windowType() != Qt::SubWindow &&
                        !IsNativeSystemDialog(dialog)) {
                        // V-08: auto-theme all non-native QDialogs that haven't been prepared yet
                        if (!dialog->property("_stormDialogThemed").toBool()) {
                            PrepareDialog(dialog);
                        }
                        EnsureDialogButtonsFit(dialog);
                        // 1. Smooth 130ms windowOpacity fade-in for top-level QDialogs (Zero-Idle-CPU)
                        if (!dialog->property("_stormAnimRunning").toBool()) {
                            dialog->setProperty("_stormAnimRunning", true);
                            dialog->setWindowOpacity(0.0);
                            auto* anim = new QVariantAnimation(dialog);
                            anim->setDuration(130);
                            anim->setStartValue(0.0);
                            anim->setEndValue(1.0);
                            anim->setEasingCurve(QEasingCurve::OutCubic);
                            QPointer<QDialog> safe_dialog(dialog);
                            connect(anim, &QVariantAnimation::valueChanged, dialog, [safe_dialog](const QVariant& value) {
                                if (safe_dialog) { safe_dialog->setWindowOpacity(value.toReal()); }
                            });
                            connect(anim, &QVariantAnimation::finished, dialog, [safe_dialog, anim]() {
                                if (safe_dialog) { safe_dialog->setWindowOpacity(1.0); safe_dialog->setProperty("_stormAnimRunning", false); }
                                anim->deleteLater();
                            });
                            anim->start();
                        }
                    }
                }
                if (themed_w->property("_stormDialogThemed").toBool() &&
                    themed_w->property("_stormThemeSig").toString().isEmpty()) {
                    const auto pal = StormTheme::GetThemePalette();
                    themed_w->setProperty("_stormThemeSig", ComputeThemeSignature(pal));
                    themed_w->setProperty("_stormLastBaseQss", BuildDialogStylesheet(pal));
                }
            }

            // 2. Pixel-smooth 120 FPS scrolling on all QAbstractItemView tables/lists/trees (Zero idle CPU)
            if (auto* itemView = qobject_cast<QAbstractItemView*>(watched)) {
                itemView->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
                itemView->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
            }

            // 3. Tab & Stacked transitions inside QDialog / config widgets (NEVER attach to GRenderWindow or game viewport!)
            if (auto* tabWidget = qobject_cast<QTabWidget*>(watched)) {
                if (!tabWidget->property("_stormTabHooked").toBool() &&
                    (tabWidget->window() && tabWidget->window()->inherits("QDialog"))) {
                    tabWidget->setProperty("_stormTabHooked", true);
                    connect(tabWidget, &QTabWidget::currentChanged, tabWidget,
                            [this, tabWidget](int index) { StartPageFadeIn(tabWidget, tabWidget->widget(index)); });
                }
            } else if (auto* stacked = qobject_cast<QStackedWidget*>(watched)) {
                if (!stacked->property("_stormStackHooked").toBool() &&
                    (stacked->window() && stacked->window()->inherits("QDialog"))) {
                    stacked->setProperty("_stormStackHooked", true);
                    connect(stacked, &QStackedWidget::currentChanged, stacked,
                            [this, stacked](int index) { StartPageFadeIn(stacked, stacked->widget(index)); });
                }
            }
        } else if (type == QEvent::Hide) {
            if (auto* dialog = qobject_cast<QDialog*>(watched); dialog && dialog->isWindow()) {
                dialog->setWindowOpacity(1.0);
                dialog->setProperty("_stormAnimRunning", false);
            }
        } else if (type == QEvent::Polish || type == QEvent::EnabledChange ||
                   type == QEvent::DynamicPropertyChange || type == QEvent::PaletteChange ||
                   type == QEvent::ThemeChange || type == QEvent::ApplicationPaletteChange ||
                   type == QEvent::ApplicationFontChange || type == QEvent::FontChange ||
                   type == QEvent::StyleChange || type == QEvent::LanguageChange) {
            if (type == QEvent::DynamicPropertyChange) {
                const auto* pe = static_cast<const QDynamicPropertyChangeEvent*>(event);
                if (pe && pe->propertyName().startsWith("_storm")) { return QObject::eventFilter(watched, event); }
            }
            if (auto* btn = qobject_cast<QAbstractButton*>(watched)) { EnsureButtonTextFit(btn); }
            if (type == QEvent::Polish || type == QEvent::StyleChange || type == QEvent::LanguageChange ||
                type == QEvent::FontChange || type == QEvent::ApplicationFontChange) {
                if (auto* dlg = qobject_cast<QDialog*>(watched)) { EnsureDialogButtonsFit(dlg); }
            }
            if (auto* w = qobject_cast<QWidget*>(watched)) {
                if (w->property("_stormDialogThemed").toBool() && !w->property("_stormCustomConfigDialog").toBool() &&
                    w->isVisible() && !w->property("_stormRefreshingStylesheet").toBool()) {
                    const auto pal = StormTheme::GetThemePalette();
                    const QString sig = ComputeThemeSignature(pal);
                    const QString prev_sig = w->property("_stormThemeSig").toString();
                    if (prev_sig.isEmpty()) {
                        w->setProperty("_stormThemeSig", sig);
                        w->setProperty("_stormLastBaseQss", BuildDialogStylesheet(pal));
                    } else if (prev_sig != sig) {
                        w->setProperty("_stormThemeSig", sig);
                        w->setProperty("_stormRefreshingStylesheet", true);
                        QPointer<QWidget> safe_w(w);
                        QTimer::singleShot(0, w, [safe_w]() {
                            if (!safe_w) { return; }
                            const QString new_base = BuildDialogStylesheet(StormTheme::GetThemePalette());
                            const QString last_base = safe_w->property("_stormLastBaseQss").toString();
                            const QString cur_qss = safe_w->styleSheet();
                            const QString extra_prop = safe_w->property("stormExtraQss").toString();
                            const QString suffix = !extra_prop.isEmpty()
                                                       ? (QStringLiteral("\n") + extra_prop)
                                                       : ((!last_base.isEmpty() && cur_qss.startsWith(last_base))
                                                              ? cur_qss.mid(last_base.size())
                                                              : QString());
                            const QString next_qss = new_base + suffix;
                            safe_w->setProperty("_stormLastBaseQss", new_base);
                            if (cur_qss != next_qss) { safe_w->setStyleSheet(next_qss); }
                            safe_w->setProperty("_stormRefreshingStylesheet", false);
                            EnsureDialogButtonsFit(safe_w);
                        });
                    }
                }
            }
        }

        return QObject::eventFilter(watched, event);
    }
};

QString MakeQssCacheKey(const StormTheme::Palette& pal, Preset preset, const QString& font,
                        int kind) {
    return QStringLiteral("%1|%2|%3|%4|%5|%6|%7|%8|%9")
        .arg(kind)
        .arg(static_cast<int>(preset))
        .arg(pal.is_light ? 1 : 0)
        .arg(QString::fromStdString(pal.theme_id), pal.bg, pal.surface, pal.accent,
             pal.textPrimary, font);
}

QString BuildSharedStructureQss(const StormTheme::Palette& pal) {
    const QString accentHex = pal.accent.isEmpty() ? QStringLiteral("#8B5CF6") : pal.accent;
    const QColor accCol(accentHex);
    const QString accFg = StormTheme::ContrastTextForHex(accentHex);
    const QString accentRgba15 = RgbaCss(accCol, pal.is_light ? 28 : 38);
    const QString accentRgba22 = RgbaCss(accCol, pal.is_light ? 48 : 58);
    const QString pillBg =
        pal.is_light ? QStringLiteral("rgba(0, 0, 0, 0.05)") : QStringLiteral("rgba(255, 255, 255, 0.08)");
    const QString pillBorder =
        pal.is_light ? QStringLiteral("rgba(0, 0, 0, 0.12)") : QStringLiteral("rgba(255, 255, 255, 0.16)");
    const QString listHoverFg = pal.is_light ? pal.accentHover : accentHex;
    const QString shaderBg =
        pal.is_light ? QStringLiteral("rgba(225, 29, 72, 30)") : QStringLiteral("rgba(255, 64, 129, 30)");
    const QString shaderFg = pal.is_light ? QStringLiteral("#BE123C") : QStringLiteral("#FF4081");
    const QString shaderBorder =
        pal.is_light ? QStringLiteral("rgba(225, 29, 72, 102)") : QStringLiteral("rgba(255, 64, 129, 90)");

    QString out = QStringLiteral(
        "QLabel#StormSectionBadge, QLabel[stormSectionBadge=\"true\"] {"
        "  background: %1; border: 1px solid %2; color: %2; border-radius: 4px;"
        "  padding: 2px 6px; font-weight: bold; font-size: 8.5pt;"
        "}"
        "QLabel#StormSectionSubtitle, QLabel[stormSectionSubtitle=\"true\"] {"
        "  color: %3; font-size: 8.5pt; background: transparent; border: none;"
        "}"
        "QLabel#StormGameTitle, QLabel[stormGameTitle=\"true\"] {"
        "  color: %4; font-weight: bold; background: transparent; border: none;"
        "}"
        "QPushButton#StormGamePill, QPushButton[stormGamePill=\"true\"] {"
        "  background: %5; border: 1px solid %6; color: %4; border-radius: 6px;"
        "  padding: 3px 10px; font-weight: 600; font-size: 8.5pt;"
        "}"
        "QPushButton#StormGamePill:hover, QPushButton[stormGamePill=\"true\"]:hover {"
        "  background: %7; border-color: %2; color: %4;"
        "}"
        "QLineEdit#SettingsSearchEdit, QLineEdit#HotkeysSearchEdit, QLineEdit[stormSearchBox=\"true\"] {"
        "  background-color: %8; border: 1px solid %9; border-radius: 6px;"
        "  padding: 4px 12px; color: %4; font-size: 12.5px; min-height: 32px;"
        "}"
        "QLineEdit#SettingsSearchEdit:focus, QLineEdit#HotkeysSearchEdit:focus, QLineEdit[stormSearchBox=\"true\"]:focus {"
        "  border: 1.5px solid %2; background-color: %10;"
        "}"
        "QListWidget#SettingsSearchResultsList {"
        "  background-color: %10; color: %4; border: 1.5px solid %2; border-radius: 6px; padding: 4px; outline: none;"
        "}"
        "QListWidget#SettingsSearchResultsList::item {"
        "  padding: 6px 10px; border-radius: 5px; border: 1px solid transparent; margin: 1px 0px; color: %4;"
        "}"
        "QListWidget#SettingsSearchResultsList::item:hover, QListWidget#SettingsSearchResultsList::item:selected {"
        "  background-color: %7; color: %4; border: 1.5px solid %2;"
        "}")
        .arg(accentRgba15, accentHex, pal.textSecondary, pal.textPrimary, pillBg, pillBorder,
             accentRgba22, pal.inputBg, pal.border, pal.surface);

    out += QStringLiteral(
        "QListWidget#PerGameSelectorList, QListWidget[stormList=\"true\"] {"
        "  background-color: %1; border: 1px solid %2; border-radius: 6px; outline: none; padding: 4px;"
        "}"
        "QListWidget#PerGameSelectorList::item, QListWidget[stormList=\"true\"]::item {"
        "  padding: 8px 12px; border-radius: 5px; margin: 2px 0px; color: %3; font-weight: 600;"
        "}"
        "QListWidget#PerGameSelectorList::item:hover, QListWidget[stormList=\"true\"]::item:hover {"
        "  background-color: %4; color: %5;"
        "}"
        "QListWidget#PerGameSelectorList::item:selected, QListWidget[stormList=\"true\"]::item:selected {"
        "  background-color: %6; border-left: 3px solid %7; color: %5; font-weight: 700;"
        "}"
        "QGroupBox[stormCard=\"true\"], QGroupBox#groupBox[stormHeroCard=\"true\"], QGroupBox#BentoGameHeaderCard {"
        "  background-color: %8; border: 1px solid %2; border-radius: 8px; margin-top: 10px; padding: 18px 10px 10px 10px;"
        "}"
        "QGroupBox[stormCard=\"true\"]::title, QGroupBox#groupBox[stormHeroCard=\"true\"]::title, QGroupBox#BentoGameHeaderCard::title {"
        "  subcontrol-origin: margin; subcontrol-position: top left; left: 14px; padding: 2px 10px;"
        "  color: %5; font-size: 12px; font-weight: bold; background-color: %1; border: 1px solid %2; border-radius: 4px;"
        "}"
        "QWidget[stormOverrideRow=\"true\"], ConfigurationShared--Widget[stormOverrideRow=\"true\"] {"
        "  border-left: 3px solid %7; background-color: %4; border-radius: 4px;"
        "}"
        "QLabel#ShaderBuildingLabel[compiling=\"true\"] {"
        "  background-color: %9; color: %10; border: 1px solid %11;"
        "  border-radius: 6px; padding: 3px 9px; min-height: 22px; max-height: 32px; font-size: 8pt; font-weight: 700;"
        "}")
        .arg(pal.surface, pal.border, pal.textPrimary, accentRgba15, listHoverFg,
             accentRgba22, accentHex, pal.card, shaderBg, shaderFg, shaderBorder);

    // V-08: Semantic [stormTone] rules (V-11) & input mapping button role (W-09)
    const QString okBg = pal.is_light ? QStringLiteral("rgba(16, 185, 129, 36)") : QStringLiteral("rgba(16, 185, 129, 38)");
    const QString okFg = pal.is_light ? QStringLiteral("#047857") : QStringLiteral("#34D399");
    const QString okBd = pal.is_light ? QStringLiteral("#059669") : QStringLiteral("#10B981");
    const QString errBg = pal.is_light ? QStringLiteral("rgba(239, 68, 68, 32)") : QStringLiteral("rgba(239, 68, 68, 38)");
    const QString errFg = pal.is_light ? QStringLiteral("#B91C1C") : QStringLiteral("#FCA5A5");
    const QString errBd = pal.is_light ? QStringLiteral("#DC2626") : QStringLiteral("#EF4444");
    const QString warnBg = pal.is_light ? QStringLiteral("rgba(245, 158, 11, 28)") : QStringLiteral("rgba(245, 158, 11, 38)");
    const QString warnFg = pal.is_light ? QStringLiteral("#B45309") : QStringLiteral("#FBBF24");
    const QString warnBd = pal.is_light ? QStringLiteral("#D97706") : QStringLiteral("#F59E0B");
    const QString warnHoverFg = StormTheme::ContrastTextForHex(warnBd);
    out += QStringLiteral(
        "QLabel[stormTone=\"success\"] { color: %2; background: transparent; font-weight: 600; }"
        "QLabel[stormTone=\"danger\"] { color: %5; background: transparent; font-weight: 600; }"
        "QLabel[stormTone=\"warning\"] { color: %8; background: transparent; font-weight: 600; }"
        "QLabel[stormTone=\"accent\"] { color: %11; background: transparent; font-weight: 600; }"
        "QLabel[stormTone=\"muted\"] { color: %15; background: transparent; font-weight: 600; }"
        "QLabel[stormBadge=\"success\"] { background-color: %1; color: %2; border: 1px solid %3; border-radius: 4px; padding: 2px 8px; font-weight: 700; font-size: 8.5pt; }"
        "QLabel[stormBadge=\"danger\"] { background-color: %4; color: %5; border: 1px solid %6; border-radius: 4px; padding: 2px 8px; font-weight: 700; font-size: 8.5pt; }"
        "QLabel[stormBadge=\"warning\"] { background-color: %7; color: %8; border: 1px solid %9; border-radius: 4px; padding: 2px 8px; font-weight: 700; font-size: 8.5pt; }"
        "QLabel[stormBadge=\"accent\"] { background-color: %12; color: %11; border: 1px solid %13; border-radius: 4px; padding: 2px 8px; font-weight: 700; font-size: 8.5pt; }"
        "QLabel[stormBadge=\"neutral\"] { background-color: %16; color: %17; border: 1px solid %18; border-radius: 4px; padding: 2px 8px; font-weight: 700; font-size: 8.5pt; }"
        "QPushButton[stormTone=\"success\"], QToolButton[stormTone=\"success\"] { background-color: %1; color: %2; border: 1px solid %3; font-weight: 700; }"
        "QPushButton[stormTone=\"success\"]:hover, QToolButton[stormTone=\"success\"]:hover { background-color: %3; color: #FFFFFF; border-color: %3; }"
        "QPushButton[stormTone=\"danger\"], QToolButton[stormTone=\"danger\"] { background-color: %4; color: %5; border: 1px solid %6; font-weight: 700; }"
        "QPushButton[stormTone=\"danger\"]:hover, QToolButton[stormTone=\"danger\"]:hover { background-color: %6; color: #FFFFFF; border-color: %6; }"
        "QPushButton[stormTone=\"warning\"], QToolButton[stormTone=\"warning\"] { background-color: %7; color: %8; border: 1px solid %9; font-weight: 700; }"
        "QPushButton[stormTone=\"warning\"]:hover, QToolButton[stormTone=\"warning\"]:hover { background-color: %9; color: %10; border-color: %9; }"
        "QPushButton[stormTone=\"accent\"], QToolButton[stormTone=\"accent\"] { background-color: %12; color: %11; border: 1px solid %13; font-weight: 700; }"
        "QPushButton[stormTone=\"accent\"]:hover, QToolButton[stormTone=\"accent\"]:hover { background-color: %13; color: %14; border-color: %13; }"
        "QPushButton[stormButtonRole=\"mapping\"] { min-width: 64px; padding: 4px 10px; font-weight: 600; }")
        .arg(okBg, okFg, okBd, errBg, errFg, errBd, warnBg, warnFg, warnBd, warnHoverFg,
             listHoverFg)
        .arg(accentRgba15, accentHex, accFg, pal.textSecondary, pal.cardAlt, pal.textPrimary, pal.border);
    return out;
}

} // namespace

Preset GetActivePreset(const std::string& explicit_id) {
    const std::string id = explicit_id.empty() ? GetActiveDesignId() : explicit_id;
    if (id == "hyperion_glass") { return Preset::HyperionGlass; }
    if (id == "cyber_deck") { return Preset::CyberDeck; }
    if (id == "aurora_quantum") { return Preset::AuroraQuantum; }
    if (id == "orbital_spatial") { return Preset::OrbitalSpatial; }
    if (id == "chrono_nexus") { return Preset::ChronoNexus; }
    return Preset::HyperVelvet;
}

std::string GetActiveDesignId() {
    const std::string val = UISettings::values.ui_design.GetValue();
    if (val == "hyper_velvet" || val == "storm_monolith") return "storm_prism";
    for (const auto& [id, _] : kDesigns) { if (val == id) return val; }
    return "storm_prism";
}

QString GetDesignSelectorLabel() {
    return StormLangStorm11(
        QStringLiteral("Дизайн интерфейса:"), QStringLiteral("UI Design:"), QStringLiteral("UI-Design:"),
        QStringLiteral("Design de l'interface :"), QStringLiteral("界面设计架构："), QStringLiteral("인터페이스 디자인:"),
        QStringLiteral("UIデザイン："), QStringLiteral("Diseño de interfaz:"), QStringLiteral("Design dell'interfaccia:"),
        QStringLiteral("Design da interface:"), QStringLiteral("इंटरफ़ेस डिज़ाइन:"));
}

QString GetLocalizedDesignName(const std::string& design_id) {
    if (design_id == "cyber_deck") {
        return StormLangStorm11(
            QStringLiteral("STORM CYBER-DECK TACTILE - Тактильная кибер-дека"), QStringLiteral("STORM CYBER-DECK TACTILE - Tactile Cyber-Deck"),
            QStringLiteral("STORM CYBER-DECK TACTILE - Taktiles Cyber-Deck"), QStringLiteral("STORM CYBER-DECK TACTILE - Cyber-Deck tactile"),
            QStringLiteral("STORM CYBER-DECK TACTILE - 战术赛博甲板"), QStringLiteral("STORM CYBER-DECK TACTILE - 택틸 사이버 덱"),
            QStringLiteral("STORM CYBER-DECK TACTILE - タクティカル・サイバーデッキ"), QStringLiteral("STORM CYBER-DECK TACTILE - Cyber-Deck táctil"),
            QStringLiteral("STORM CYBER-DECK TACTILE - Cyber-Deck tattile"), QStringLiteral("STORM CYBER-DECK TACTILE - Cyber-Deck tátil"),
            QStringLiteral("STORM CYBER-DECK TACTILE - टैक्टाइल साइबर-डेक"));
    }
    if (design_id == "aurora_quantum") {
        return StormLangStorm11(
            QStringLiteral("STORM AURORA QUANTUM - Жидкий металл и Аврора"), QStringLiteral("STORM AURORA QUANTUM - Liquid Metal and Aurora"),
            QStringLiteral("STORM AURORA QUANTUM - Flüssigmetall und Aurora"), QStringLiteral("STORM AURORA QUANTUM - Métal liquide et Aurore"),
            QStringLiteral("STORM AURORA QUANTUM - 液态金属与极光"), QStringLiteral("STORM AURORA QUANTUM - 리퀴드 메탈 및 오로라"),
            QStringLiteral("STORM AURORA QUANTUM - リキッドメタルとオーロラ"), QStringLiteral("STORM AURORA QUANTUM - Metal líquido y Aurora"),
            QStringLiteral("STORM AURORA QUANTUM - Metallo liquido e Aurora"), QStringLiteral("STORM AURORA QUANTUM - Metal líquido e Aurora"),
            QStringLiteral("STORM AURORA QUANTUM - लिक्विड मेटल और ऑरोरा"));
    }
    if (design_id == "orbital_spatial") {
        return StormLangStorm11(
            QStringLiteral("STORM ORBITAL SPATIAL UI - Пространственный 3D-интерфейс"), QStringLiteral("STORM ORBITAL SPATIAL UI - Spatial 3D Vision UI"),
            QStringLiteral("STORM ORBITAL SPATIAL UI - Räumliches 3D-Interface"), QStringLiteral("STORM ORBITAL SPATIAL UI - Interface spatiale 3D"),
            QStringLiteral("STORM ORBITAL SPATIAL UI - 空间立体 3D 界面"), QStringLiteral("STORM ORBITAL SPATIAL UI - 공간형 3D 인터페이스"),
            QStringLiteral("STORM ORBITAL SPATIAL UI - 空間 3D インターフェース"), QStringLiteral("STORM ORBITAL SPATIAL UI - Interfaz espacial 3D"),
            QStringLiteral("STORM ORBITAL SPATIAL UI - Interfaccia spaziale 3D"), QStringLiteral("STORM ORBITAL SPATIAL UI - Interface espacial 3D"),
            QStringLiteral("STORM ORBITAL SPATIAL UI - स्पेशियल 3D इंटरफ़ेस"));
    }
    if (design_id == "chrono_nexus") {
        return StormLangStorm11(
            QStringLiteral("STORM CHRONO-NEXUS COMMANDER - Командный центр киберспорта"), QStringLiteral("STORM CHRONO-NEXUS COMMANDER - Esports Command Center"),
            QStringLiteral("STORM CHRONO-NEXUS COMMANDER - E-Sport-Kommandozentrale"), QStringLiteral("STORM CHRONO-NEXUS COMMANDER - Centre de commandement Esports"),
            QStringLiteral("STORM CHRONO-NEXUS COMMANDER - 电竞指挥中心"), QStringLiteral("STORM CHRONO-NEXUS COMMANDER - 이스포츠 커맨드 센터"),
            QStringLiteral("STORM CHRONO-NEXUS COMMANDER - eスポーツ・コマンドセンター"), QStringLiteral("STORM CHRONO-NEXUS COMMANDER - Centro de mando Esports"),
            QStringLiteral("STORM CHRONO-NEXUS COMMANDER - Centro di comando Esports"), QStringLiteral("STORM CHRONO-NEXUS COMMANDER - Centro de comando Esports"),
            QStringLiteral("STORM CHRONO-NEXUS COMMANDER - ई-स्पोर्ट्स कमांड सेंटर"));
    }
    if (design_id == "storm_prism" || design_id == "storm_monolith" || design_id == "hyper_velvet") {
        return StormLangStorm11(QStringLiteral("STORM PRISM - Кристальная архитектура"), QStringLiteral("STORM PRISM - Crystal Glass Architecture"), QStringLiteral("STORM PRISM - Kristallglas-Architektur"), QStringLiteral("STORM PRISM - Architecture verre cristal"), QStringLiteral("STORM PRISM - 棱镜水晶架构"), QStringLiteral("STORM PRISM - 프리즘 글래스 아키텍처"), QStringLiteral("STORM PRISM - プリズムガラス建築"), QStringLiteral("STORM PRISM - Arquitectura de cristal"), QStringLiteral("STORM PRISM - Architettura cristallo"), QStringLiteral("STORM PRISM - Arquitetura cristal"), QStringLiteral("STORM PRISM - क्रिस्टल आर्किटेक्चर"));
    }
    return StormLangStorm11(QStringLiteral("STORM HYPERION GLASS - Голографическое стекло"), QStringLiteral("STORM HYPERION GLASS - Holographic Glass"), QStringLiteral("STORM HYPERION GLASS - Holografisches Glas"), QStringLiteral("STORM HYPERION GLASS - Verre holographique"), QStringLiteral("STORM HYPERION GLASS - 全息玻璃"), QStringLiteral("STORM HYPERION GLASS - 홀로그래픽 글래스"), QStringLiteral("STORM HYPERION GLASS - ホログラフィックグラス"), QStringLiteral("STORM HYPERION GLASS - Cristal holográfico"), QStringLiteral("STORM HYPERION GLASS - Vetro olografico"), QStringLiteral("STORM HYPERION GLASS - Vidro holográfico"), QStringLiteral("STORM HYPERION GLASS - होलोग्राफिक ग्लास"));
}

QString GetLocalizedDesignTooltip() {
    return StormLangStorm11(
        QStringLiteral("Полная архитектурная смена 3D-оформления интерфейса, формы объёмных кнопок, полей ввода, фасок, теней, фонов и плавных 60/120 FPS анимаций. Полностью совместима со всеми 13 цветовыми темами и 13 акцентами."),
        QStringLiteral("Complete architectural UI transformation changing 3D button geometry, input wells, bevels, shadows, ambient backdrops, and smooth 60/120 FPS animations. Works seamlessly across all 13 color themes and 13 accent colors."),
        QStringLiteral("Vollständige 3D-UI-Architektur für Tastenformen, Eingabefelder, Schatten, Hintergründe und flüssige Animationen - kompatibel mit allen 13 Farbthemen."),
        QStringLiteral("Architecture complète d'interface 3D transformant boutons, champs, ombres, arrière-plans et animations fluides - compatible avec les 13 thèmes."),
        QStringLiteral("完整切换 3D 立体按钮几何造型、输入框凹槽、阴影、动态背景与流畅动画，完美兼容全部 13 款配色主题与 13 种强调色。"),
        QStringLiteral("버튼 입체 형상, 입력창, 그림자, 배경 및 부드러운 애니메이션을 완전히 전환하며 모든 13개 컬러 테마와 완벽 호환됩니다."),
        QStringLiteral("3Dボタン形状、入力欄、陰影、背景、滑らかなアニメーションを全面的に切り替えます（全13カラーテーマ対応）。"),
        QStringLiteral("Transformación completa de la arquitectura 3D de botones, campos, sombras, fondos y animaciones fluidas, compatible con los 13 temas."),
        QStringLiteral("Trasformazione completa dell'architettura 3D di pulsanti, campi, ombre, sfondi e animazioni fluide, compatibile con tutti i 13 temi."),
        QStringLiteral("Transformação completa da arquitetura 3D de botões, campos, sombras, fundos e animações suaves, compatível com todos os 13 temas."),
        QStringLiteral("बटन, इनपुट फ़ील्ड, शैडो, बैकग्राउंड और स्मूथ एनिमेशन का पूर्ण 3D डिज़ाइन बदलाव - सभी 13 थीम के साथ संगत।"));
}

QString BuildDialogStylesheet(const StormTheme::Palette& pal, const std::string& explicit_design) {
    const Preset preset = GetActivePreset(explicit_design);
    const QString active_font = ResolveActiveUiFontFamily();
    const std::string cache_key = MakeQssCacheKey(pal, preset, active_font, 0).toStdString();
    static std::unordered_map<std::string, QString> s_cache;
    if (const auto it = s_cache.find(cache_key); it != s_cache.end()) {
        return it->second;
    }

    const DerivedTokens t = ComputeTokens(pal, preset);
    const QColor dlg_gbg(pal.bg), dlg_gacc(pal.accent.isEmpty() ? QStringLiteral("#8B5CF6") : pal.accent);
    QString dlg_gdir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (dlg_gdir.isEmpty()) dlg_gdir = QDir::tempPath();
    QDir().mkpath(dlg_gdir);
    const QString dlg_gpath = dlg_gdir + QStringLiteral("/storm_prism_grid22_%1_%2_%3.png").arg(dlg_gbg.name().mid(1), dlg_gacc.name().mid(1)).arg(pal.is_light ? 1 : 0);
    if (!QFileInfo::exists(dlg_gpath)) { QPixmap tile(176, 176); tile.fill(dlg_gbg); QPainter tp(&tile); tp.setRenderHint(QPainter::Antialiasing, true); tp.setPen(Qt::NoPen); const QColor dot = pal.is_light ? QColor(15, 23, 42, 26) : QColor(226, 232, 240, 24); QColor adot = dlg_gacc; adot.setAlpha(pal.is_light ? 64 : 84); for (int r = 0; r < 8; ++r) for (int c = 0; c < 8; ++c) { tp.setBrush(((r + c) & 7) == 0 ? adot : dot); tp.drawEllipse(QPointF(c * 22.0 + 11.0, r * 22.0 + 11.0), 1.0, 1.0); } tile.save(dlg_gpath, "PNG"); }
    const QString dlg_grid_url = QString::fromLatin1(QByteArray(dlg_gpath.toUtf8()).replace('\\', '/'));
    QString qss = QStringLiteral(
        "QDialog {"
        "  background: %1;"
        "  background-color: %2;"
        "  background-image: url(\"%4\"); background-repeat: repeat;"
        "  color: %3;"
        "}")
        .arg(t.windowBackdrop, pal.bg, pal.textPrimary, dlg_grid_url);

    qss += BuildCoreControlsQss(pal, t);
    qss += BuildSharedStructureQss(pal);
    qss += QStringLiteral("\nQGroupBox::title { subcontrol-origin: margin; subcontrol-position: top left; top: 0px; left: 12px; padding: 0 6px; }\n");
    qss += StormCancelButtonQssRule();

    if (s_cache.size() >= 64) {
        s_cache.clear();
    }
    s_cache.emplace(cache_key, qss);
    return qss;
}

QString BuildConfigDialogStylesheet(const StormTheme::Palette& pal, bool is_per_game,
                                    const std::string& explicit_design) {
    const Preset preset = GetActivePreset(explicit_design);
    const QString active_font = ResolveActiveUiFontFamily();
    const std::string cache_key =
        MakeQssCacheKey(pal, preset, active_font, is_per_game ? 2 : 1).toStdString();
    static std::unordered_map<std::string, QString> s_cache;
    if (const auto it = s_cache.find(cache_key); it != s_cache.end()) {
        return it->second;
    }

    const DerivedTokens t = ComputeTokens(pal, preset);
    const QColor cfg_gbg(pal.bg), cfg_gacc(pal.accent.isEmpty() ? QStringLiteral("#8B5CF6") : pal.accent);
    QString cfg_gdir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (cfg_gdir.isEmpty()) cfg_gdir = QDir::tempPath();
    QDir().mkpath(cfg_gdir);
    const QString cfg_gpath = cfg_gdir + QStringLiteral("/storm_prism_grid22_%1_%2_%3.png").arg(cfg_gbg.name().mid(1), cfg_gacc.name().mid(1)).arg(pal.is_light ? 1 : 0);
    if (!QFileInfo::exists(cfg_gpath)) { QPixmap tile(176, 176); tile.fill(cfg_gbg); QPainter tp(&tile); tp.setRenderHint(QPainter::Antialiasing, true); tp.setPen(Qt::NoPen); const QColor dot = pal.is_light ? QColor(15, 23, 42, 26) : QColor(226, 232, 240, 24); QColor adot = cfg_gacc; adot.setAlpha(pal.is_light ? 64 : 84); for (int r = 0; r < 8; ++r) for (int c = 0; c < 8; ++c) { tp.setBrush(((r + c) & 7) == 0 ? adot : dot); tp.drawEllipse(QPointF(c * 22.0 + 11.0, r * 22.0 + 11.0), 1.0, 1.0); } tile.save(cfg_gpath, "PNG"); }
    const QString cfg_grid_url = QString::fromLatin1(QByteArray(cfg_gpath.toUtf8()).replace('\\', '/'));

    QString qss = QStringLiteral(
        "QDialog#ConfigureDialog, QDialog#ConfigurePerGame {"
        "  background: %1;"
        "  background-color: %2;"
        "  background-image: url(\"%4\"); background-repeat: repeat;"
        "  color: %3;"
        "}")
        .arg(t.windowBackdrop, pal.bg, pal.textPrimary, cfg_grid_url);

    qss += BuildCoreControlsQss(pal, t);
    qss += BuildSharedStructureQss(pal);

    // A-10: consolidated config dialog child rules (quick action buttons, restore defaults,
    // conflict banner); search box and results list come from BuildSharedStructureQss.
    const QString accentHex = pal.accent.isEmpty() ? QStringLiteral("#8B5CF6") : pal.accent;
    qss += QStringLiteral(
        "QPushButton#StormQuickProfilesBtn, QPushButton#StormQuickAutoConfigBtn {"
        "  background: %5; color: %2; border: 1px solid %1; border-radius: 6px;"
        "  padding: 5px 14px; min-height: 20px; font-weight: 600; font-size: 11px;"
        "}"
        "QPushButton#StormQuickProfilesBtn:hover, QPushButton#StormQuickAutoConfigBtn:hover {"
        "  background: %6; color: %3; border: 1px solid %3;"
        "}"
        "QPushButton#RestoreDefaultsButton {"
        "  background-color: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %4, stop:1 %5);"
        "  color: %2; border: 1px solid %1; border-radius: 6px; padding: 6px 16px; font-weight: 600;"
        "}"
        "QPushButton#RestoreDefaultsButton:hover {"
        "  background-color: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #dc2626, stop:1 #991b1b);"
        "  border: 1px solid #ef4444; color: #FFFFFF;"
        "}"
        "QPushButton#RestoreDefaultsButton:pressed {"
        "  background-color: #7f1d1d; border: 1px solid #991b1b; padding: 6px 16px; color: #FFFFFF;"
        "}"
        "QWidget#ConflictBanner {"
        "  background-color: rgba(245, 158, 11, 0.14); border: 1px solid rgba(245, 158, 11, 0.55);"
        "  border-radius: 6px;"
        "}"
        "QLabel#ConflictBannerLabel {"
        "  border: none; background: transparent; color: %7; font-weight: 600; font-size: 9pt; padding: 0px;"
        "}"
        "QPushButton#ConflictBannerFixBtn {"
        "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #b45309, stop:1 #92400e);"
        "  color: #FFFFFF; font-weight: 700; padding: 4px 12px; min-height: 26px; border-radius: 6px;"
        "  border: 1px solid rgba(255,255,255,0.22); font-size: 8.5pt;"
        "}"
        "QPushButton#ConflictBannerFixBtn:hover { background: #b45309; color: #FFFFFF; }"
        "QPushButton#ConflictBannerFixBtn:pressed { background: #92400e; color: #FFFFFF; }"
    ).arg(pal.border, pal.textPrimary, accentHex, pal.surface, pal.card, pal.cardAlt,
          pal.is_light ? QStringLiteral("#92400E") : QStringLiteral("#FBBF24"));

    if (is_per_game) {
        const bool is_light = QColor(pal.bg).lightness() > 140;
        const QString titleIdColor = is_light
            ? QColor(pal.accent).darker(125).name()
            : QColor(t.accentLight).lighter(135).name();
        qss += QStringLiteral(
            "QFrame#gameInfoCard {"
            "  background-color: %1; border: none; border-radius: %2;"
            "}"
            "QLineEdit#display_name, QTextEdit#display_name, QTextEdit#display_filename {"
            "  background-color: %3; border: 1px solid %4; border-radius: %5; padding: 5px 8px; color: %6; font-size: 12px;"
            "}"
            "QLineEdit#display_developer, QLineEdit#display_version, QLineEdit#display_format, QLineEdit#display_size {"
            "  background-color: %3; border: 1px solid %4; border-radius: %5; padding: 4px 8px; color: %6; font-size: 11.5px;"
            "}"
            "QLineEdit#display_title_id {"
            "  background-color: %3; border: 1px solid %4; border-radius: %5; padding: 4px 8px; color: %7;"
            "  font-family: 'Consolas', 'Courier New', monospace; font-size: 12px; font-weight: 700;"
            "}")
            .arg(pal.surface, t.cardRadius, pal.inputBg, pal.border, t.inputRadius,
                 pal.textPrimary, titleIdColor);
    }

    qss += StormCancelButtonQssRule();

    if (s_cache.size() >= 64) {
        s_cache.clear();
    }
    s_cache.emplace(cache_key, qss);
    return qss;
}

QString BuildMainWindowDesignOverlay(const StormTheme::Palette& pal, const std::string& explicit_design) {
    const Preset preset = GetActivePreset(explicit_design);
    const QString ui_font = ResolveActiveUiFontFamily();
    const std::string cache_key = MakeQssCacheKey(pal, preset, ui_font, 3).toStdString();
    static std::unordered_map<std::string, QString> s_cache;
    if (const auto it = s_cache.find(cache_key); it != s_cache.end()) {
        return it->second;
    }

    const DerivedTokens t = ComputeTokens(pal, preset);
    const QString acc = pal.accent.isEmpty() ? QStringLiteral("#8B5CF6") : pal.accent;
    const QString acc_hover = pal.accentHover.isEmpty() ? acc : pal.accentHover;
    const QColor acc_col(acc);
    const QString acc_fg = StormTheme::ContrastTextForHex(acc);
    const QString dis_menu_fg = RgbaCss(QColor(pal.textPrimary), pal.is_light ? 105 : 108);
    const QString alt_row_bg = MixColors(QColor(pal.inputBg), QColor(pal.card), pal.is_light ? 0.55 : 0.48).name();
    const QString sel_tint_bg = RgbaCss(acc_col, pal.is_light ? 36 : 56);

    const QColor gbg(pal.bg), gacc(acc); QString gdir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation); if (gdir.isEmpty()) gdir = QDir::tempPath(); QDir().mkpath(gdir); const QString gpath = gdir + QStringLiteral("/storm_prism_grid22_%1_%2_%3.png").arg(gbg.name().mid(1), gacc.name().mid(1)).arg(pal.is_light ? 1 : 0);
    if (!QFileInfo::exists(gpath)) { QPixmap tile(176, 176); tile.fill(gbg); QPainter tp(&tile); tp.setRenderHint(QPainter::Antialiasing, true); tp.setPen(Qt::NoPen); const QColor dot = pal.is_light ? QColor(15, 23, 42, 26) : QColor(226, 232, 240, 24); QColor adot = gacc; adot.setAlpha(pal.is_light ? 64 : 84); for (int r = 0; r < 8; ++r) for (int c = 0; c < 8; ++c) { tp.setBrush(((r + c) & 7) == 0 ? adot : dot); tp.drawEllipse(QPointF(c * 22.0 + 11.0, r * 22.0 + 11.0), 1.0, 1.0); } tile.save(gpath, "PNG"); } const QString grid_url = QString::fromLatin1(QByteArray(gpath.toUtf8()).replace('\\', '/'));
    QString qss = QStringLiteral(
        "\n/* === STORM PRISM 5.0.0 UI ARCHITECTURE OVERLAY === */\n"
        "QWidget { color: %3; }"
        "QMainWindow, QDialog { background: %1; background-color: %2; background-image: url(\"%18\"); background-repeat: repeat; color: %3; }"
        "QStackedWidget, QWidget#centralwidget { background: transparent; color: %3; }"
        "QMenuBar { background-color: %4; color: %3; border-bottom: 1.5px solid %5; padding: 2px 6px; }"
        "QMenuBar::item { padding: 5px 11px; border-radius: %6; border: 1px solid transparent; background: transparent; color: %3; font-weight: 600; }"
        "QMenuBar::item:selected, QMenuBar::item:pressed { background-color: %17; color: %3; border: 1.5px solid %7; }"
        "QMenu { background-color: %12; color: %3; border: 1px solid %5; border-radius: 8px; padding: 4px; }"
        "QMenu::item { padding: 5px 18px 5px 12px; border-radius: 5px; border: 1px solid transparent; color: %3; }"
        "QMenu::item:selected { background-color: %17; color: %3; border: 1.5px solid %7; font-weight: 600; }"
        "QMenu::item:disabled { color: %13; background-color: transparent; }"
        "QMenu::item:disabled:selected { color: %13; background-color: transparent; border: 1px solid transparent; font-weight: normal; }"
        "QMenu::separator { height: 1px; background-color: %5; margin: 4px 6px; }"
        "QToolBar { background-color: %4; border: none; border-bottom: 2px solid %8; spacing: 6px; padding: 4px 8px; }"
        "QToolBar QToolButton { %9 color: %3; }"
        "QToolBar QToolButton:hover { %10 color: %3; }"
        "QToolBar QToolButton:pressed { %11 color: %3; }"
        "QTreeView, QListView, QTableView, QTreeWidget, QTableWidget { background-color: %14; alternate-background-color: %15; color: %3; border: 1px solid %5; gridline-color: %5; selection-background-color: %17; selection-color: %3; }"
        "QTreeView::item:hover, QListView::item:hover, QTableView::item:hover, QTreeWidget::item:hover, QTableWidget::item:hover { background-color: %16; color: %3; }"
        "QTreeView::item:selected, QListView::item:selected, QTableView::item:selected, QTreeWidget::item:selected, QTableWidget::item:selected { background-color: %17; color: %3; border: 1px solid %7; }"
        "QStatusBar { background-color: %4; color: %3; border-top: 1px solid %5; min-height: 50px; padding: 0px; }"
        "QStatusBar::item { border: none; }"
        "QScrollBar:vertical { background-color: %4; width: 9px; margin: 0px; border: none; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: %4; }"
        "QScrollBar:horizontal { background-color: %4; height: 9px; margin: 0px; border: none; }"
        "QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: %4; }"
        "QAbstractScrollArea::corner { background-color: %4; border: none; }"
        "QLabel[hvFieldLabel=\"true\"], QLabel[ovRole=\"fieldLabel\"] { font-weight: 700; }"
        "QHeaderView::section { background-color: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %12, stop:1 %4); color: %3; border: none; border-right: 1px solid %5; border-bottom: 1px solid %5; padding: 6px 10px; font-weight: 800; text-align: center; qproperty-alignment: AlignCenter; }"
        "QTableCornerButton::section, QTableView QTableCornerButton::section, QTableWidget QTableCornerButton::section { background-color: %4; border: none; border-right: 1px solid %5; border-bottom: 1px solid %5; }"
        "QGroupBox { background-color: %12; color: %3; border: 1px solid %5; border-radius: 8px; margin-top: 14px; padding-top: 10px; }"
        "QGroupBox::title { subcontrol-origin: margin; subcontrol-position: top left; left: 10px; top: 2px; padding: 0px 6px; }\n")
        .arg(t.windowBackdrop, pal.bg, pal.textPrimary, pal.surface, pal.border,
             t.btnRadius, acc, t.deepShadow.name(),
             t.btnNormal, t.btnHover, t.btnPressed, pal.card, dis_menu_fg,
             pal.inputBg, alt_row_bg, pal.itemHover, sel_tint_bg, grid_url);

    qss += BuildInputSubcontrolsQss(pal, t);
    qss += BuildIndicatorControlsQss(pal);
    qss += BuildSharedStructureQss(pal);

    // V-01: Theme-derived footer customize button, status bar capsules, section icons, status pills
    const QString grp_bg = RgbaCss(QColor(pal.card), pal.is_light ? 235 : 200);
    const QString grp_hover_bg = RgbaCss(QColor(pal.cardAlt), pal.is_light ? 245 : 225);
    const QString sec_hover_bg = RgbaCss(acc_col, pal.is_light ? 28 : 48);
    const QString sec_hover_bd = RgbaCss(acc_col, pal.is_light ? 115 : 145);
    const QString sec_press_bg = RgbaCss(acc_col, pal.is_light ? 52 : 82);
    const QString pill_hover_bg = RgbaCss(acc_col, pal.is_light ? 26 : 44);
    const QString pill_chk_bg = RgbaCss(acc_col, pal.is_light ? 34 : 58);
    const QString pill_chk_hover_bg = RgbaCss(acc_col, pal.is_light ? 52 : 84);
    const QString lbl_hover_bg = RgbaCss(acc_col, pal.is_light ? 24 : 40);

    auto pill_sel = [](const QString& st) {
        return QStringLiteral(
            "QStatusBar QPushButton[stormStatusPill=\"true\"]%1, QStatusBar QToolButton[stormStatusPill=\"true\"]%1,"
            "QStatusBar QPushButton#RefreshButton%1, QStatusBar QPushButton#RendererStatusBarButton%1,"
            "QStatusBar QPushButton#GPUStatusBarButton%1, QStatusBar QPushButton#DockingStatusBarButton%1,"
            "QStatusBar QPushButton#TogglableStatusBarButton%1, QStatusBar QPushButton#FirmwareButton%1,"
            "QStatusBar QPushButton#NetworkStatusButton%1, QStatusBar QPushButton#VolumeButton%1").arg(st);
    };
    qss += QStringLiteral(
        "QPushButton#FooterCustomizeButton { background-color: %1; color: %2; border: 1px solid %13; border-radius: 6px; font-size: 11pt; font-weight: bold; padding: 0px; min-width: 30px; max-width: 30px; min-height: 30px; max-height: 30px; }"
        "QPushButton#FooterCustomizeButton:hover { background-color: %4; color: %5; border-color: %4; }"
        "QWidget#StatusBarGroup { background-color: %6; border: 1px solid %3; border-radius: 8px; margin: 0px 2px; padding: 0px; min-height: 38px; }"
        "QWidget#StatusBarGroup:hover { background-color: %7; border: 1px solid %8; }"
        "QWidget#StatusBarBtnRow { background: transparent; border: none; }"
        "QToolButton[stormSectionIcon=\"true\"] { min-width: 28px; max-width: 28px; min-height: 28px; max-height: 28px; border-radius: 6px; padding: 0px; margin: 0px; border: 1px solid transparent; background: transparent; color: %2; }"
        "QToolButton[stormSectionIcon=\"true\"]::menu-indicator { image: none; width: 0px; }"
        "QToolButton[stormSectionIcon=\"true\"]:hover { background-color: %9; border: 1px solid %10; }"
        "QToolButton[stormSectionIcon=\"true\"]:pressed { background-color: %11; border: 1px solid %4; }"
        "QWidget#StatusBarGroup QLabel { color: %2; background: transparent; border: none; font-size: 8.5pt; font-weight: 700; padding: 0px 6px; }"
        "QWidget#StatusBarGroup QLabel:hover { background-color: %12; border-radius: 4px; }\n")
        .arg(pal.card, pal.textPrimary, pal.border, acc, acc_fg, grp_bg, grp_hover_bg,
             pal.borderHover, sec_hover_bg, sec_hover_bd, sec_press_bg, lbl_hover_bg, pal.buttonBorder);
    qss += QStringLiteral("%1 { background-color: %2; color: %3; border: 1px solid %4; border-radius: 6px; padding: 3px 10px; font-size: 8.5pt; font-weight: 600; min-height: 22px; max-height: 32px; }"
                          "%5 { background-color: %6; color: %3; border: 1px solid %7; padding: 3px 10px; }"
                          "%8 { background-color: %9; color: %3; border: 1px solid %7; padding: 3px 10px; }"
                          "%10 { background-color: %11; color: %3; border: 1px solid %7; padding: 3px 10px; }"
                          "%12 { background-color: %9; color: %3; border: 1px solid %13; padding: 3px 10px; }\n")
        .arg(pill_sel(QString{}), pal.surface, pal.textPrimary, pal.buttonBorder,
             pill_sel(QStringLiteral(":hover")), pill_hover_bg, acc,
             pill_sel(QStringLiteral(":pressed")), pill_chk_hover_bg,
             pill_sel(QStringLiteral(":checked")), pill_chk_bg,
             pill_sel(QStringLiteral(":checked:hover")), acc_hover);

    // Dynamic status button states (Add-ons & Auto-Fix) derived from pal.is_light
    const QString ok_bg = pal.is_light ? QStringLiteral("rgba(16, 185, 129, 36)") : QStringLiteral("rgba(16, 185, 129, 38)");
    const QString ok_fg = pal.is_light ? QStringLiteral("#047857") : QStringLiteral("#34D399");
    const QString ok_bd = pal.is_light ? QStringLiteral("#059669") : QStringLiteral("#10B981");
    const QString miss_bg = pal.is_light ? QStringLiteral("rgba(239, 68, 68, 32)") : QStringLiteral("rgba(239, 68, 68, 38)");
    const QString miss_fg = pal.is_light ? QStringLiteral("#B91C1C") : QStringLiteral("#FCA5A5");
    const QString miss_bd = pal.is_light ? QStringLiteral("#DC2626") : QStringLiteral("#EF4444");
    const QString act_bg = RgbaCss(acc_col, pal.is_light ? 34 : 52);
    const QString act_fg = pal.is_light ? acc_col.darker(135).name() : pal.textPrimary;
    auto state_rule = [](const QString& st, const QString& bg, const QString& fg, const QString& bd, const QString& hfg) {
        return QStringLiteral(
            "QStatusBar QPushButton[stormStatusState=\"%1\"], QStatusBar QToolButton[stormStatusState=\"%1\"] { background-color: %2; color: %3; border: 1px solid %4; font-weight: 700; }"
            "QStatusBar QPushButton[stormStatusState=\"%1\"]:hover, QStatusBar QToolButton[stormStatusState=\"%1\"]:hover { background-color: %4; color: %5; border: 1px solid %4; }\n")
            .arg(st, bg, fg, bd, hfg);
    };
    qss += state_rule(QStringLiteral("ok"), ok_bg, ok_fg, ok_bd, QStringLiteral("#FFFFFF"));
    qss += state_rule(QStringLiteral("missing"), miss_bg, miss_fg, miss_bd, QStringLiteral("#FFFFFF"));
    qss += state_rule(QStringLiteral("active"), act_bg, act_fg, acc, acc_fg);

    // V-02: Telemetry badges (Speed, FPS, Frametime, RAM) parameterized for Light/Dark contrast
    const QString spd_bg = pal.is_light ? QStringLiteral("rgba(4, 120, 87, 24)") : QStringLiteral("rgba(52, 211, 153, 30)");
    const QString spd_fg = pal.is_light ? QStringLiteral("#047857") : QStringLiteral("#34D399");
    const QString spd_bd = pal.is_light ? QStringLiteral("rgba(4, 120, 87, 96)") : QStringLiteral("rgba(52, 211, 153, 85)");
    const QString fps_bg = pal.is_light ? QStringLiteral("rgba(3, 105, 161, 24)") : QStringLiteral("rgba(56, 189, 248, 30)");
    const QString fps_fg = pal.is_light ? QStringLiteral("#0369A1") : QStringLiteral("#38BDF8");
    const QString fps_bd = pal.is_light ? QStringLiteral("rgba(3, 105, 161, 96)") : QStringLiteral("rgba(56, 189, 248, 85)");
    const QString ft_bg = pal.is_light ? QStringLiteral("rgba(217, 119, 6, 15)") : QStringLiteral("rgba(251, 191, 36, 30)");
    const QString ft_fg = pal.is_light ? QStringLiteral("#B45309") : QStringLiteral("#FBBF24");
    const QString ft_bd = pal.is_light ? QStringLiteral("rgba(180, 83, 9, 96)") : QStringLiteral("rgba(251, 191, 36, 85)");
    const QString ram_bg = pal.is_light ? QStringLiteral("rgba(109, 40, 217, 22)") : QStringLiteral("rgba(192, 132, 252, 30)");
    const QString ram_fg = pal.is_light ? QStringLiteral("#6D28D9") : QStringLiteral("#C084FC");
    const QString ram_bd = pal.is_light ? QStringLiteral("rgba(109, 40, 217, 96)") : QStringLiteral("rgba(192, 132, 252, 85)");

    qss += QStringLiteral(
        "QLabel#EmuSpeedLabel { background-color: %2; color: %3; border: 1px solid %4; border-radius: 6px; padding: 3px 9px; min-height: 22px; max-height: 32px; font-family: \"%1\", \"Segoe UI\", sans-serif; font-size: 8pt; font-weight: 700; }"
        "QLabel#GameFpsLabel, QLabel#EmuFpsLabel { background-color: %5; color: %6; border: 1px solid %7; border-radius: 6px; padding: 3px 9px; min-height: 22px; max-height: 32px; font-family: \"%1\", \"Segoe UI\", sans-serif; font-size: 8pt; font-weight: 700; }"
        "QLabel#EmuFrametimeLabel { background-color: %8; color: %9; border: 1px solid %10; border-radius: 6px; padding: 3px 9px; min-height: 22px; max-height: 32px; font-family: \"%1\", \"Segoe UI\", sans-serif; font-size: 8pt; font-weight: 700; }"
        "QLabel#EmuRamLabel { background-color: %11; color: %12; border: 1px solid %13; border-radius: 6px; padding: 3px 9px; min-height: 22px; max-height: 32px; font-family: \"%1\", \"Segoe UI\", sans-serif; font-size: 8pt; font-weight: 700; }\n")
        .arg(ui_font, spd_bg, spd_fg, spd_bd, fps_bg, fps_fg, fps_bd, ft_bg, ft_fg, ft_bd, ram_bg, ram_fg, ram_bd);

    qss += QStringLiteral(
        "QLabel#TASlabel, QLabel#TASlabel:hover {"
        "  background-color: %2; color: %3; border: 1px solid %4; border-radius: 6px;"
        "  padding: 3px 9px; min-height: 22px; max-height: 32px; font-family: \"%1\", \"Segoe UI\", sans-serif; font-size: 8pt; font-weight: 700;"
        "}\n")
        .arg(ui_font, pal.surface, pal.textPrimary, pal.border);

    // System tray menu & volume popup (100% pal-derived)
    qss += QStringLiteral(
        "QMenu#StormSystemTrayMenu {"
        "  background-color: %1; color: %2; border: 1px solid %3; padding: 4px 0px;"
        "  font-family: \"%4\", \"Segoe UI\", sans-serif; font-size: 9pt; border-radius: 8px;"
        "}"
        "QMenu#StormSystemTrayMenu::item { background-color: transparent; color: %2; padding: 6px 20px 6px 14px; margin: 0px; border: 1px solid transparent; }"
        "QMenu#StormSystemTrayMenu::item:disabled { color: %10; background-color: transparent; font-weight: 600; }"
        "QMenu#StormSystemTrayMenu::item:disabled:selected { color: %10; background-color: transparent; border: 1px solid transparent; font-weight: 600; }"
        "QMenu#StormSystemTrayMenu::item:selected { background-color: %9; color: %2; border: 1.5px solid %3; font-weight: 600; }"
        "QMenu#StormSystemTrayMenu::separator { height: 1px; background: %7; margin: 4px 8px; }"
        "QMenu#StormSystemTrayMenu::icon { width: 0px; padding: 0px; margin: 0px; }"
        "QWidget#StormVolumePopup {"
        "  background-color: %1; color: %2; font-family: \"%4\", \"Segoe UI\", sans-serif;"
        "  border: 1.5px solid %3; border-radius: 8px;"
        "}"
        "QWidget#StormVolumePopup QSlider::groove:horizontal { height: 6px; background: %6; border-radius: 3px; border: 1px solid %7; }"
        "QWidget#StormVolumePopup QSlider::sub-page:horizontal { background: %3; border-radius: 3px; }"
        "QWidget#StormVolumePopup QSlider::handle:horizontal { background: %3; border: 1px solid %1; width: 14px; margin-top: -5px; margin-bottom: -5px; border-radius: 7px; }"
        "QWidget#StormVolumePopup QSlider::handle:horizontal:hover { background: %8; }"
        "QWidget#StormVolumePopup QPushButton {"
        "  background-color: %6; color: %2; border: 1px solid %7; border-radius: 5px; padding: 2px 8px; font-size: 8pt; font-weight: bold;"
        "}"
        "QWidget#StormVolumePopup QPushButton:hover { background-color: %9; color: %2; border-color: %3; }"
        "QLabel#StormVolumeValLabel { font-family: \"%4\", \"Segoe UI\", sans-serif; font-weight: bold; color: %3; font-size: 9.5pt; border: none; background: transparent; }"
        "QLabel#StormVolumeTickLabel { color: %5; font-size: 7.5pt; border: none; background: transparent; }\n")
        .arg(pal.surface, pal.textPrimary, acc, ui_font, pal.textSecondary, pal.inputBg, pal.border, acc_hover, sel_tint_bg)
        .arg(dis_menu_fg);

    qss += StormCancelButtonQssRule();

    if (s_cache.size() >= 64) {
        s_cache.clear();
    }
    s_cache.emplace(cache_key, qss);
    return qss;
}

void PrepareDialog(QDialog* dialog) {
    if (!dialog || dialog->property("_stormDialogThemed").toBool() ||
        IsNativeSystemDialog(dialog) || dialog->windowType() == Qt::SubWindow) {
        return;
    }
    const auto pal = StormTheme::GetThemePalette();
    const QString base_qss = BuildDialogStylesheet(pal);
    const QString sig = ComputeThemeSignature(pal);
    const QString cur_qss = dialog->styleSheet();
    const QString extra_qss = dialog->property("stormExtraQss").toString();
    if (cur_qss.isEmpty()) {
        const QString full_qss = extra_qss.isEmpty() ? base_qss : (base_qss + QStringLiteral("\n") + extra_qss);
        SetStyleSheetIfChanged(dialog, full_qss);
        dialog->setProperty("_stormLastBaseQss", base_qss);
        dialog->setProperty("_stormThemeSig", sig);
        PropagateFontToWidgetTree(dialog, ResolveActiveUiFontFamily());
    } else if (cur_qss.startsWith(base_qss) || !extra_qss.isEmpty()) {
        if (!extra_qss.isEmpty() && !cur_qss.startsWith(base_qss)) {
            SetStyleSheetIfChanged(dialog, base_qss + QStringLiteral("\n") + extra_qss);
        }
        dialog->setProperty("_stormLastBaseQss", base_qss);
        dialog->setProperty("_stormThemeSig", sig);
    } else {
        dialog->setProperty("_stormCustomConfigDialog", true);
    }
    if (QtCommon::system && !dialog->property("_stormNoControllerNav").toBool() &&
        !dialog->findChild<ControllerNavigation*>()) {
        auto* nav = new ControllerNavigation(QtCommon::system->HIDCore(), dialog);
        QPointer<QDialog> safe_dlg(dialog);
        QObject::connect(nav, &ControllerNavigation::TriggerKeyboardEvent, dialog,
                         [safe_dlg](Qt::Key key) {
                             if (!safe_dlg || !safe_dlg->isActiveWindow() ||
                                 safe_dlg->property("_stormNoControllerNav").toBool() ||
                                 QWidget::keyboardGrabber() != nullptr ||
                                 safe_dlg->findChild<QWidget*>(QStringLiteral("ConfigureInput")) != nullptr) {
                                 return;
                             }
                             if (auto* f = safe_dlg->findChild<QWidget*>(QStringLiteral("controllerFrame")); f && f->isVisible()) {
                                 return;
                             }
                             QWidget* target = safe_dlg->focusWidget() ? safe_dlg->focusWidget() : safe_dlg.data();
                             QCoreApplication::postEvent(target, new QKeyEvent(QEvent::KeyPress, key, Qt::NoModifier));
                         });
    }
    dialog->setProperty("_stormDialogThemed", true);
}

void ApplyDialogDesign(QDialog* dialog) {
    if (!dialog || !dialog->isWindow() || IsNativeSystemDialog(dialog)) { return; }
    PrepareDialog(dialog);
    const QString cur_qss = dialog->styleSheet();
    if (!cur_qss.isEmpty() && !cur_qss.contains(QStringLiteral("isCancelButton"))) {
        SetStyleSheetIfChanged(dialog, cur_qss + QStringLiteral("\n") + StormCancelButtonQssRule());
    }
    EnsureDialogButtonsFit(dialog);
}

void InstallGlobalAnimator() {
    if (!qApp || qApp->property("_stormDesignAnimatorInstalled").toBool()) { return; }
    qApp->setProperty("_stormDesignAnimatorInstalled", true);
    qApp->installEventFilter(new GlobalDesignAnimator(qApp));
}

QString ResolveActiveUiFontFamily() {
    QString desired = QString::fromStdString(UISettings::values.ui_font.GetValue());
    desired.replace(QLatin1Char('"'), QString());
    desired = desired.trimmed();

    // A-10: cache the OS font family list and last resolved family; QFontDatabase::families()
    // used to enumerate all system fonts on every status bar tick and dialog open.
    static QString s_last_desired;
    static QString s_last_resolved;
    static bool s_has_cached = false;
    if (s_has_cached && desired == s_last_desired) { return s_last_resolved; }

    static QStringList s_installed;
    if (s_installed.isEmpty() && qApp) { s_installed = QFontDatabase::families(); }
    const QStringList& installed = s_installed;

    QString resolved;
    auto try_match = [&](const QString& cand) -> bool {
        if (cand.isEmpty()) return false;
        if (installed.contains(cand, Qt::CaseSensitive)) { resolved = cand; return true; }
        for (const QString& fam : installed) {
            if (fam.compare(cand, Qt::CaseInsensitive) == 0) { resolved = fam; return true; }
        }
        return false;
    };
    if (!try_match(desired)) {
        if (desired.compare(QStringLiteral("Inter Variable"), Qt::CaseInsensitive) == 0) {
            try_match(QStringLiteral("Inter"));
        } else if (desired.compare(QStringLiteral("Geist Sans"), Qt::CaseInsensitive) == 0) {
            try_match(QStringLiteral("Geist"));
        }
    }

    if (resolved.isEmpty()) {
        for (const QString& fb : {QStringLiteral("Century Gothic"), QStringLiteral("Segoe UI"),
                                  QStringLiteral("Segoe UI Variable"), QStringLiteral("Roboto"),
                                  QStringLiteral("Noto Sans"), QStringLiteral("Arial"), QStringLiteral("Tahoma")}) {
            if (try_match(fb)) { break; }
        }
    }
    if (resolved.isEmpty() && qApp) { resolved = qApp->font().family(); }
    if (resolved.isEmpty()) { resolved = QStringLiteral("Sans Serif"); }

    if (!s_installed.isEmpty()) {
        s_last_desired = desired;
        s_last_resolved = resolved;
        s_has_cached = true;
    }
    return resolved;
}

QString BuildUniversalFontQss(const QString& family) {
    QString fam = family.isEmpty() ? ResolveActiveUiFontFamily() : family;
    fam.replace(QLatin1Char('"'), QString());
    fam.replace(QLatin1Char('\''), QString());
    return QStringLiteral(
        "QWidget, QDialog, QMainWindow, QMenuBar, QMenu, QStatusBar, QToolBar, "
        "QLabel, QPushButton, QToolButton, QComboBox, QLineEdit, QSpinBox, QDoubleSpinBox, "
        "QCheckBox, QRadioButton, QTabWidget, QTabBar, QTreeView, QListView, QTableView, "
        "QHeaderView, QGroupBox, QToolTip, QScrollArea, QPlainTextEdit, QTextEdit, QTextBrowser {"
        "  font-family: \"%1\", \"Century Gothic\", \"Segoe UI\", \"Noto Sans\", \"Noto Sans Arabic\", \"Noto Sans Devanagari\", \"Noto Sans Bengali\", \"Yu Gothic UI\", \"Microsoft YaHei UI\", sans-serif;"
        "}"
    ).arg(fam);
}

void PropagateFontToWidgetTree(QWidget* root, const QString& family, const QWidget* skip_widget) {
    if (family.isEmpty()) {
        return;
    }

    const auto is_font_combo_popup = [](const QWidget* w) {
        for (const QObject* cur = w; cur != nullptr; cur = cur->parent()) {
            if (cur->property("_stormFontCombo").toBool() && cur != w) {
                // Do not clobber Qt::FontRole previews inside the font selector popup
                if (qobject_cast<const QAbstractItemView*>(w) != nullptr ||
                    QString::fromLatin1(w->metaObject()->className()).contains(QStringLiteral("ComboBox"))) {
                    return true;
                }
            }
        }
        return false;
    };

    const auto apply_to_widget = [&](QWidget* w) {
        if (!w || w == skip_widget || w->property("_stormSkipFontPropagate").toBool() || is_font_combo_popup(w)) { return; }
        QFont f = w->font();
        if (f.family() != family) { f.setFamily(family); w->setFont(f); }
        if (auto* view = qobject_cast<QAbstractItemView*>(w)) {
            if (view->viewport()) {
                QFont vf = view->viewport()->font();
                if (vf.family() != family) { vf.setFamily(family); view->viewport()->setFont(vf); }
                if (view->isVisible()) { view->viewport()->update(); }
            }
            if (view->isVisible()) { view->doItemsLayout(); }
        }
    };

    if (!root) {
        if (!qApp) { return; }
        for (QWidget* top_w : QApplication::topLevelWidgets()) {
            if (!top_w || (qobject_cast<QDialog*>(top_w) && !top_w->isVisible())) { continue; }
            apply_to_widget(top_w);
            for (QWidget* w : top_w->findChildren<QWidget*>()) { apply_to_widget(w); }
        }
        return;
    }
    apply_to_widget(root);
    for (QWidget* w : root->findChildren<QWidget*>()) { apply_to_widget(w); }
}

void ApplyDynamicProperty(QWidget* w, const char* name, const QVariant& value) {
    if (!w || !name || w->property(name) == value) { return; }
    w->setProperty(name, value);
    if (QStyle* st = w->style()) { st->unpolish(w); st->polish(w); }
}

void SetStyleSheetIfChanged(QWidget* w, const QString& qss) {
    if (w && w->styleSheet() != qss) { w->setStyleSheet(qss); }
}

void EnsureButtonTextFit(QAbstractButton* btn) {
    static thread_local QSet<const QAbstractButton*> s_active_fits;
    if (!btn || s_active_fits.contains(btn) ||
        btn->property("stormSectionIcon").toBool() || btn->property("stormSkipTextFit").toBool()) {
        return;
    }
    struct FitGuard { QSet<const QAbstractButton*>& s; const QAbstractButton* k; ~FitGuard() { s.remove(k); } };
    s_active_fits.insert(btn);
    const FitGuard guard{s_active_fits, btn};
    auto* pb = qobject_cast<QPushButton*>(btn);
    auto* tb = qobject_cast<QToolButton*>(btn);
    if (!pb && !tb) { return; }
    if (tb && tb->toolButtonStyle() == Qt::ToolButtonIconOnly) { return; }
    if (btn->window() && btn->window()->inherits("QtSoftwareKeyboard")) { return; }

    const QString raw_text = btn->text();
    QString clean = raw_text;
    clean.replace(QStringLiteral("&&"), QStringLiteral("\x01"));
    clean.remove(QLatin1Char('&'));
    clean.replace(QLatin1Char('\x01'), QStringLiteral("&"));
    clean = clean.trimmed();
    if (clean.isEmpty()) { return; }
    if (clean.size() <= 2 && !clean.at(0).isLetterOrNumber() && btn->maximumWidth() <= 44) { return; }

    const QWidget* parent_w = btn->parentWidget();
    const QString obj_name = btn->objectName();
    const bool is_compact = btn->property("stormStatusPill").toBool() ||
                            btn->property("stormGamePill").toBool() ||
                            btn->property("syncActionState").isValid() ||
                            btn->property("stormButtonRole").toString() == QLatin1String("mapping") ||
                            obj_name == QLatin1String("FilterPill") ||
                            (parent_w && (parent_w->objectName() == QLatin1String("StatusBarGroup") ||
                                          parent_w->objectName() == QLatin1String("StatusBarBtnRow") ||
                                          parent_w->objectName() == QLatin1String("StormVolumePopup")));

    btn->ensurePolished();

    QFont f = btn->font();
    if (!is_compact && f.pointSizeF() > 0.0) {
        const double min_pt = qApp ? std::max(9.0, qApp->font().pointSizeF()) : 9.0;
        if (f.pointSizeF() < min_pt) { f.setPointSizeF(min_pt); }
    }
    if (f.weight() < QFont::Bold) { f.setWeight(QFont::Bold); }

    const QString theme_sig = btn->window() ? btn->window()->property("_stormThemeSig").toString() : QString();
    const QString fit_sig = QStringLiteral("%1|%2|%3|%4|%5|%6|%7|%8|%9")
        .arg(clean, f.family()).arg(f.pointSizeF()).arg(f.pixelSize()).arg(f.weight())
        .arg(btn->icon().isNull() ? 0 : 1).arg(btn->iconSize().width()).arg(btn->styleSheet(), theme_sig);
    const int prev_auto_w = btn->property("_stormAutoMinW").toInt();
    const int prev_auto_h = btn->property("_stormAutoMinH").toInt();
    if (btn->property("_stormFitSig").toString() == fit_sig &&
        btn->minimumWidth() >= prev_auto_w && btn->maximumWidth() >= prev_auto_w &&
        (is_compact || (btn->minimumHeight() >= prev_auto_h && btn->maximumHeight() >= prev_auto_h))) {
        return;
    }

    const QFontMetrics fm(f);
    const int lb = std::max(0, -fm.leftBearing(clean.front()));
    const int rb = std::max(0, -fm.rightBearing(clean.back()));
    const int text_w = std::max(fm.horizontalAdvance(clean), fm.boundingRect(clean).width()) + lb + rb;
    const int text_h = std::max(fm.height(), fm.boundingRect(clean).height());

    int icon_w = 0, icon_h = 0;
    if (!btn->icon().isNull() && btn->style()) {
        const int sz = btn->iconSize().isValid() && btn->iconSize().width() > 0
                           ? btn->iconSize().width() : btn->style()->pixelMetric(QStyle::PM_ButtonIconSize, nullptr, btn);
        icon_w = is_compact ? (sz + 6) : (std::max(sz, 16) + 10);
        icon_h = btn->iconSize().isValid() && btn->iconSize().height() > 0 ? btn->iconSize().height() : sz;
    }

    int chrome_w = is_compact ? 20 : 34, chrome_h = is_compact ? 6 : 14;
    if (!is_compact && pb && pb->style()) {
        QStyleOptionButton opt;
        opt.initFrom(pb);
        opt.state |= QStyle::State_Enabled;
        opt.text = raw_text;
        opt.features |= QStyleOptionButton::DefaultButton;
        constexpr int kProbeW = 480, kProbeH = 80;
        opt.rect = QRect(0, 0, kProbeW, kProbeH);
        const QRect cr = pb->style()->subElementRect(QStyle::SE_PushButtonContents, &opt, pb);
        if (cr.isValid() && cr.width() > 0 && cr.width() < kProbeW) { chrome_w = std::max(chrome_w, kProbeW - cr.width()); }
        if (cr.isValid() && cr.height() > 0 && cr.height() < kProbeH) { chrome_h = std::max(chrome_h, kProbeH - cr.height()); }
    }

    int needed_w = text_w + icon_w + chrome_w + (is_compact ? 4 : 14);
    if (qobject_cast<const QDialogButtonBox*>(parent_w) != nullptr) { needed_w = std::max(needed_w, 84); }
    const int needed_h = std::max(text_h, icon_h) + chrome_h + (is_compact ? 2 : 4);

    btn->setProperty("_stormFitSig", fit_sig);
    bool changed = false;
    if (btn->maximumWidth() < needed_w) { btn->setMaximumWidth(QWIDGETSIZE_MAX); changed = true; }
    const int cur_min_w = btn->minimumWidth();
    const int final_min_w = std::max((cur_min_w == prev_auto_w) ? 0 : cur_min_w, needed_w);
    btn->setProperty("_stormAutoMinW", final_min_w);
    if (cur_min_w != final_min_w) { btn->setMinimumWidth(final_min_w); changed = true; }
    if (!is_compact) {
        if (btn->maximumHeight() < needed_h) { btn->setMaximumHeight(QWIDGETSIZE_MAX); changed = true; }
        const int cur_min_h = btn->minimumHeight();
        const int final_min_h = std::max((cur_min_h == prev_auto_h) ? 0 : cur_min_h, needed_h);
        btn->setProperty("_stormAutoMinH", final_min_h);
        if (cur_min_h != final_min_h) { btn->setMinimumHeight(final_min_h); changed = true; }
    }
    if (changed) { btn->updateGeometry(); }
}

void EnsureDialogButtonsFit(QWidget* root) {
    if (!root) { return; }
    for (QAbstractButton* btn : root->findChildren<QAbstractButton*>()) { EnsureButtonTextFit(btn); }
}

} // namespace StormDesign
