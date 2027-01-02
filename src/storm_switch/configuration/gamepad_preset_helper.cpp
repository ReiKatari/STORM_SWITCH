// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/configuration/gamepad_preset_helper.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QPushButton>
#include <QSizePolicy>
#include <QVBoxLayout>
#include <QWidget>

#include "core/gamepad_preset_engine.h"
#include "storm_switch/common/storm_design_engine.h"
#include "storm_switch/common/storm_lang.h"

namespace GamepadPresetHelper {

void AttachAutoPresetBar(QWidget* host, QLayout* target_layout, size_t player_index,
                         std::function<void()> on_applied) {
    if (!host || !target_layout) {
        return;
    }
    auto* bar = new QWidget(host);
    auto* col = new QVBoxLayout(bar);
    col->setContentsMargins(0, 4, 0, 2);
    col->setSpacing(4);

    auto* lbl = new QLabel(
        StormLang(QStringLiteral("Пресет геймпада:"), QStringLiteral("Gamepad Preset:"),
                  QStringLiteral("Controller-Preset:"), QStringLiteral("Préréglage manette :"),
                  QStringLiteral("手柄预设："), QStringLiteral("ゲームパッドプリセット:")),
        bar);
    lbl->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 11px;"));
    col->addWidget(lbl);

    auto* row = new QHBoxLayout();
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(6);

    auto* combo = new QComboBox(bar);
    combo->setObjectName(QStringLiteral("GamepadPresetCombo"));
    combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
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
        StormLang(QStringLiteral("Применить"), QStringLiteral("Apply"),
                  QStringLiteral("Anwenden"), QStringLiteral("Appliquer"),
                  QStringLiteral("应用"), QStringLiteral("適用")),
        bar);
    apply_btn->setCursor(Qt::PointingHandCursor);
    apply_btn->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    apply_btn->setMinimumWidth(apply_btn->sizeHint().width() + 8);
    StormDesign::EnsureButtonTextFit(apply_btn);
    QObject::connect(apply_btn, &QPushButton::clicked, bar, [combo, player_index, on_applied] {
        const auto fam = static_cast<Core::GamepadFamily>(combo->currentData().toInt());
        const auto spec = Core::GamepadPresetEngine::GetPresetSpec(fam);
        if (Core::GamepadPresetEngine::ApplyPresetToPlayer(player_index, spec) && on_applied) {
            on_applied();
        }
    });
    row->addWidget(apply_btn, 0);

    col->addLayout(row);
    if (auto* box = qobject_cast<QBoxLayout*>(target_layout)) {
        const int insert_idx = (std::max)(0, box->count() - 1);
        box->insertWidget(insert_idx, bar);
    } else {
        target_layout->addWidget(bar);
    }
}

} // namespace GamepadPresetHelper
