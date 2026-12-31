// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/configuration/gamepad_preset_helper.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QPushButton>
#include <QWidget>

#include "core/gamepad_preset_engine.h"
#include "storm_switch/common/storm_lang.h"

namespace GamepadPresetHelper {

void AttachAutoPresetBar(QWidget* host, QLayout* target_layout, size_t player_index,
                         std::function<void()> on_applied) {
    if (!host || !target_layout) {
        return;
    }
    auto* bar = new QWidget(host);
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(0, 2, 0, 2);
    row->setSpacing(6);

    auto* lbl = new QLabel(
        StormLang(QStringLiteral("Пресет геймпада:"), QStringLiteral("Gamepad Preset:")), bar);
    row->addWidget(lbl);

    auto* combo = new QComboBox(bar);
    combo->setObjectName(QStringLiteral("GamepadPresetCombo"));
    combo->addItem(QStringLiteral("Xbox Series / One"),
                   static_cast<int>(Core::GamepadFamily::Xbox));
    combo->addItem(QStringLiteral("DualSense (PS5)"),
                   static_cast<int>(Core::GamepadFamily::DualSense));
    combo->addItem(QStringLiteral("DualShock 4 (PS4)"),
                   static_cast<int>(Core::GamepadFamily::DualShock4));
    combo->addItem(QStringLiteral("Nintendo Switch Pro"),
                   static_cast<int>(Core::GamepadFamily::SwitchPro));
    combo->addItem(QStringLiteral("8BitDo Pro / Ultimate"),
                   static_cast<int>(Core::GamepadFamily::EightBitDo));
    combo->addItem(QStringLiteral("Flydigi Vader / Apex"),
                   static_cast<int>(Core::GamepadFamily::Flydigi));
    combo->addItem(QStringLiteral("Bebocool MC500 / BSP"),
                   static_cast<int>(Core::GamepadFamily::Bebocool));
    row->addWidget(combo, 1);

    auto* apply_btn = new QPushButton(
        StormLang(QStringLiteral("Применить в 1 клик"), QStringLiteral("Apply 1-Click")), bar);
    apply_btn->setCursor(Qt::PointingHandCursor);
    QObject::connect(apply_btn, &QPushButton::clicked, bar, [combo, player_index, on_applied] {
        const auto fam = static_cast<Core::GamepadFamily>(combo->currentData().toInt());
        const auto spec = Core::GamepadPresetEngine::GetPresetSpec(fam);
        if (Core::GamepadPresetEngine::ApplyPresetToPlayer(player_index, spec) && on_applied) {
            on_applied();
        }
    });
    row->addWidget(apply_btn);

    target_layout->addWidget(bar);
}

} // namespace GamepadPresetHelper
