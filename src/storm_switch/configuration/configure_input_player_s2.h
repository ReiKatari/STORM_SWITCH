// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QLayout>
#include "common/settings_input.h"
#include "storm_switch/common/storm_lang.h"

namespace StormSwitch2InputUI {

// S2-UI-29: Creates bindable Nintendo Switch 2 C (GameChat), GL, and GR grip buttons
// inside ConfigureInputPlayer without growing configure_input_player.cpp past L-02 limits.
inline void AttachSwitch2ExtraButtons(
    QWidget* parent, QLayout* target_layout,
    std::array<QPushButton*, Settings::NativeButton::NumButtons>& button_map) {
    if (!parent || !target_layout) {
        return;
    }
    auto* box = new QGroupBox(
        StormLang(QStringLiteral("Кнопки Nintendo Switch 2 (C / GL / GR)"),
                  QStringLiteral("Nintendo Switch 2 Buttons (C / GL / GR)"),
                  QStringLiteral("Nintendo Switch 2-Tasten (C / GL / GR)"),
                  QStringLiteral("Boutons Nintendo Switch 2 (C / GL / GR)"),
                  QStringLiteral("Nintendo Switch 2 按键 (C / GL / GR)"),
                  QStringLiteral("Nintendo Switch 2 ボタン (C / GL / GR)"),
                  QStringLiteral("أزرار Nintendo Switch 2 (C / GL / GR)"),
                  QStringLiteral("Botones de Nintendo Switch 2 (C / GL / GR)")),
        parent);
    auto* row = new QHBoxLayout(box);
    row->setContentsMargins(6, 4, 6, 4);
    row->setSpacing(6);

    auto make_btn = [&](const QString& label_text, int button_idx) {
        auto* lbl = new QLabel(label_text, box);
        auto* btn = new QPushButton(box);
        btn->setProperty("stormInputBtn", true);
        btn->setMinimumSize(72, 22);
        btn->setMaximumSize(104, 25);
        row->addWidget(lbl);
        row->addWidget(btn);
        if (button_idx >= 0 && button_idx < Settings::NativeButton::NumButtons) {
            button_map[static_cast<std::size_t>(button_idx)] = btn;
        }
    };

    make_btn(QStringLiteral("C"), Settings::NativeButton::C);
    make_btn(QStringLiteral("GL"), Settings::NativeButton::GL);
    make_btn(QStringLiteral("GR"), Settings::NativeButton::GR);
    row->addStretch(1);
    target_layout->addWidget(box);
}

} // namespace StormSwitch2InputUI
