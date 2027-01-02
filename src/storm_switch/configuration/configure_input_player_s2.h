// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <initializer_list>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLayout>
#include <QPushButton>
#include <QVBoxLayout>
#include "common/settings_input.h"
#include "hid_core/hid_types.h"
#include "storm_switch/common/storm_lang.h"

namespace StormSwitch2InputUI {

struct Switch2ButtonWidgets {
    QWidget* row_container{nullptr};
    QGroupBox* outer_box{nullptr};
    QGroupBox* gl_group{nullptr};
    QGroupBox* c_group{nullptr};
    QGroupBox* gr_group{nullptr};
};

// S2-UI-29: Places bindable Nintendo Switch 2 GL, C (GameChat), and GR buttons inside
// bottomRightLayout directly under mousePanningWidget using compact titled cells
// so GL, C, and GR sit cleanly side-by-side with zero clipping or width blow-up.
inline Switch2ButtonWidgets AttachSwitch2ExtraButtons(
    QWidget* parent, QVBoxLayout* bottom_right_layout,
    std::array<QPushButton*, Settings::NativeButton::NumButtons>& button_map) {
    Switch2ButtonWidgets result{};
    if (!parent || !bottom_right_layout) {
        return result;
    }

    auto* row_container = new QWidget(parent);
    row_container->setObjectName(QStringLiteral("switch2ExtraRow"));
    row_container->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    auto* center_row = new QHBoxLayout(row_container);
    center_row->setContentsMargins(0, 4, 0, 0);
    center_row->setSpacing(0);

    auto* outer_box = new QGroupBox(QStringLiteral("Nintendo Switch 2"), row_container);
    outer_box->setObjectName(QStringLiteral("switch2ButtonsGroup"));
    outer_box->setProperty("stormCompactGroup", true);
    outer_box->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    outer_box->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    auto* cells_row = new QHBoxLayout(outer_box);
    cells_row->setContentsMargins(5, 9, 5, 4);
    cells_row->setSpacing(4);

    auto make_cell = [&](const QString& title, const QString& obj_name,
                         const QString& tooltip, int button_idx) -> QGroupBox* {
        auto* cell = new QGroupBox(title, outer_box);
        cell->setObjectName(obj_name);
        cell->setProperty("stormCompactGroup", true);
        cell->setAlignment(Qt::AlignHCenter);
        cell->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        cell->setMinimumWidth(62);

        auto* vlay = new QVBoxLayout(cell);
        vlay->setContentsMargins(3, 9, 3, 3);
        vlay->setSpacing(0);

        auto* btn = new QPushButton(cell);
        btn->setProperty("stormButtonRole", QStringLiteral("mapping"));
        btn->setProperty("stormS2Btn", true);
        btn->setMinimumSize(54, 22);
        btn->setMaximumHeight(26);
        btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setToolTip(tooltip);
        vlay->addWidget(btn);

        if (button_idx >= 0 && button_idx < Settings::NativeButton::NumButtons) {
            button_map[static_cast<std::size_t>(button_idx)] = btn;
        }
        cells_row->addWidget(cell, 1);
        return cell;
    };

    result.gl_group = make_cell(
        QStringLiteral("GL"), QStringLiteral("buttonSwitch2GLGroup"),
        StormLang(QStringLiteral("Левая задняя кнопка GL"), QStringLiteral("Left rear grip button GL"),
                  QStringLiteral("Linke Rücktaste GL"), QStringLiteral("Bouton arrière gauche GL"),
                  QStringLiteral("左背键 GL"), QStringLiteral("左背面ボタン GL")),
        Settings::NativeButton::GL);

    result.c_group = make_cell(
        QStringLiteral("C"), QStringLiteral("buttonSwitch2CGroup"),
        StormLang(QStringLiteral("Кнопка C Nintendo Switch 2"), QStringLiteral("Nintendo Switch 2 C button"),
                  QStringLiteral("Nintendo Switch 2 C-Taste"), QStringLiteral("Bouton C Nintendo Switch 2"),
                  QStringLiteral("Nintendo Switch 2 C 键"), QStringLiteral("Nintendo Switch 2 Cボタン")),
        Settings::NativeButton::C);

    result.gr_group = make_cell(
        QStringLiteral("GR"), QStringLiteral("buttonSwitch2GRGroup"),
        StormLang(QStringLiteral("Правая задняя кнопка GR"), QStringLiteral("Right rear grip button GR"),
                  QStringLiteral("Rechte Rücktaste GR"), QStringLiteral("Bouton arrière droit GR"),
                  QStringLiteral("右背键 GR"), QStringLiteral("右背面ボタン GR")),
        Settings::NativeButton::GR);

    center_row->addWidget(outer_box, 1);
    const int insert_idx = (std::max)(0, bottom_right_layout->count() - 1);
    bottom_right_layout->insertWidget(insert_idx, row_container);

    result.row_container = row_container;
    result.outer_box = outer_box;
    return result;
}

inline void ApplyCompactInputLayout(
    QWidget* host, QVBoxLayout* main_layout, QHBoxLayout* misc_layout, QWidget* controller_frame,
    const std::array<QPushButton*, Settings::NativeButton::NumButtons>& button_map,
    const std::array<std::array<QPushButton*, 4>, Settings::NativeAnalog::NumAnalogs>& analog_btns,
    const std::array<QPushButton*, Settings::NativeAnalog::NumAnalogs>& mod_btns,
    std::initializer_list<QGroupBox*> shoulder_groups,
    std::initializer_list<QPushButton*> shoulder_btns,
    std::initializer_list<QGroupBox*> misc_groups,
    std::initializer_list<QPushButton*> misc_btns) {
    host->setStyleSheet(host->styleSheet() + QStringLiteral(
        "ConfigureInputPlayer QGroupBox { margin-top: 8px; padding: 11px 5px 5px 5px; border-radius: 6px; }"
        "ConfigureInputPlayer QGroupBox::title { subcontrol-origin: margin; subcontrol-position: top left; top: 0px; left: 6px; padding: 0px 5px; font-size: 7.8pt; font-weight: 700; }"
        "ConfigureInputPlayer QGroupBox QGroupBox { margin-top: 6px; padding: 10px 4px 4px 4px; border-radius: 5px; border: 1px solid rgba(255, 255, 255, 0.08); }"
        "ConfigureInputPlayer QGroupBox QGroupBox::title { font-size: 7.4pt; padding: 0px 4px; left: 5px; }"
        "ConfigureInputPlayer QPushButton[stormInputBtn=\"true\"] { text-align: center; padding: 1px 6px; min-height: 22px; max-height: 26px; min-width: 82px; max-width: 140px; font-weight: 600; font-size: 8pt; border-radius: 5px; }"
        "ConfigureInputPlayer QPushButton[stormS2Btn=\"true\"] { text-align: center; padding: 1px 4px; min-height: 22px; max-height: 26px; min-width: 54px; max-width: 78px; font-weight: 600; font-size: 7.8pt; border-radius: 5px; }"
        "ConfigureInputPlayer QPushButton[stormShoulderBtn=\"true\"] { text-align: center; padding: 1px 5px; min-height: 22px; max-height: 26px; min-width: 74px; max-width: 132px; font-weight: 600; font-size: 7.8pt; border-radius: 5px; }"
        "ConfigureInputPlayer QSpinBox[stormInputSpin=\"true\"] { padding: 2px 18px 2px 6px; font-weight: 600; font-size: 9pt; }"));

    for (auto* gb : host->findChildren<QGroupBox*>()) {
        gb->setProperty("stormCompactGroup", true);
    }
    for (auto* lay : host->findChildren<QLayout*>()) {
        lay->setSpacing(4);
        lay->setContentsMargins(4, 3, 4, 3);
    }
    if (main_layout) {
        main_layout->setSpacing(5);
        main_layout->setContentsMargins(4, 3, 4, 3);
    }
    auto style_btn = [](QPushButton* b, const char* prop, int min_w, int max_w) {
        if (!b) return;
        b->setProperty("stormButtonRole", QStringLiteral("mapping"));
        b->setProperty(prop, true);
        b->setMinimumSize(min_w, 22);
        b->setMaximumSize(max_w, 26);
        b->setCursor(Qt::PointingHandCursor);
    };
    for (std::size_t i = 0; i < button_map.size(); ++i) {
        if (i == Settings::NativeButton::GL || i == Settings::NativeButton::C ||
            i == Settings::NativeButton::GR) {
            style_btn(button_map[i], "stormS2Btn", 54, 78);
        } else {
            style_btn(button_map[i], "stormInputBtn", 82, 140);
        }
    }
    for (const auto& sg : analog_btns) {
        for (auto* btn : sg) style_btn(btn, "stormInputBtn", 82, 140);
    }
    for (auto* btn : mod_btns) style_btn(btn, "stormInputBtn", 82, 140);
    for (auto* grp : shoulder_groups) {
        if (grp) {
            grp->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
            grp->setMinimumWidth(88);
            grp->setMaximumWidth(156);
            grp->setAlignment(Qt::AlignHCenter);
        }
    }
    for (auto* btn : shoulder_btns) style_btn(btn, "stormShoulderBtn", 74, 132);
    if (controller_frame) {
        controller_frame->setMinimumSize(400, 290);
        controller_frame->setMaximumSize(16777215, 16777215);
        controller_frame->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    for (auto* grp : misc_groups) {
        if (grp) {
            grp->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
            grp->setMinimumWidth(98);
            grp->setMaximumWidth(120);
            grp->setAlignment(Qt::AlignHCenter);
        }
    }
    for (auto* btn : misc_btns) style_btn(btn, "stormInputBtn", 80, 110);
    if (misc_layout) {
        misc_layout->setAlignment(Qt::AlignHCenter);
        misc_layout->setSpacing(4);
        misc_layout->setContentsMargins(0, 0, 0, 0);
    }
}

inline void UpdateSwitch2Visibility(const Switch2ButtonWidgets& w, Core::HID::NpadStyleIndex layout) {
    if (!w.row_container) return;
    w.row_container->setVisible(layout != Core::HID::NpadStyleIndex::GameCube);
    if (w.gl_group) w.gl_group->setVisible(layout != Core::HID::NpadStyleIndex::JoyconRight);
    if (w.c_group) w.c_group->setVisible(layout != Core::HID::NpadStyleIndex::JoyconLeft);
    if (w.gr_group) w.gr_group->setVisible(layout != Core::HID::NpadStyleIndex::JoyconLeft);
}

} // namespace StormSwitch2InputUI
