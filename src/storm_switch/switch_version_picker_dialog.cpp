// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/switch_version_picker_dialog.h"

#include <QCheckBox>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include "storm_switch/common/storm_design_engine.h"
#include "storm_switch/common/storm_icons.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"

SwitchVersionPickerDialog::SwitchVersionPickerDialog(const QString& game_title,
                                                     const QString& file_path,
                                                     bool recommended_switch2, QWidget* parent)
    : QDialog(parent) {
    setModal(true);
    setWindowTitle(StormLang(QStringLiteral("Выбор версии консоли - STORM SWITCH"),
                             QStringLiteral("Select Console Version - STORM SWITCH")));
    setMinimumWidth(520);

    const auto pal = StormTheme::GetThemePalette();
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(18, 18, 18, 16);
    root->setSpacing(12);

    auto* badge = new QLabel(QStringLiteral("STORM MONOLITH"), this);
    badge->setStyleSheet(
        QStringLiteral("color: %1; font-size: 10px; font-weight: 700; letter-spacing: 1px;")
            .arg(pal.accent));
    root->addWidget(badge);

    auto* heading = new QLabel(
        StormLang(QStringLiteral("Уточните версию Nintendo Switch для запуска"),
                  QStringLiteral("Choose Nintendo Switch Edition to Launch")),
        this);
    heading->setStyleSheet(
        QStringLiteral("color: %1; font-size: 16px; font-weight: 700;").arg(pal.textPrimary));
    heading->setWordWrap(true);
    root->addWidget(heading);

    const QString leaf = QFileInfo(file_path).fileName();
    auto* desc = new QLabel(
        StormLang(
            QStringLiteral("Игра «%1» (%2) находится вне явной папки Nintendo Switch или Nintendo Switch 2. Выберите целевую платформу для корректных частот, памяти и профиля совместимости.")
                .arg(game_title.isEmpty() ? leaf : game_title, leaf),
            QStringLiteral("The file \"%1\" (%2) is outside an explicit Nintendo Switch or Nintendo Switch 2 folder. Select the target platform for accurate clocks, memory layout, and compatibility profile.")
                .arg(game_title.isEmpty() ? leaf : game_title, leaf)),
        this);
    desc->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;").arg(pal.textSecondary));
    desc->setWordWrap(true);
    root->addWidget(desc);

    auto make_choice_btn = [&](const QString& label, const QString& sub, bool is_recommended,
                               StormIcons::IconId icon_id, Choice c) {
        auto* btn = new QPushButton(this);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setMinimumHeight(58);
        btn->setIcon(StormIcons::Get(icon_id, 24));
        btn->setIconSize(QSize(24, 24));
        const QString suffix =
            is_recommended
                ? StormLang(QStringLiteral("  [Рекомендуется]"), QStringLiteral("  [Recommended]"))
                : QString();
        btn->setText(QStringLiteral("%1%2\n%3").arg(label, suffix, sub));
        const QString border_col = is_recommended ? pal.accent : pal.border;
        btn->setStyleSheet(
            QStringLiteral("QPushButton { text-align: left; padding: 10px 14px; "
                           "background: %1; color: %2; border: %3px solid %4; "
                           "border-radius: 8px; font-weight: 700; font-size: 13px; }"
                           "QPushButton:hover { border-color: %5; background: %6; }")
                .arg(pal.card, pal.textPrimary, is_recommended ? QStringLiteral("2") : QStringLiteral("1"),
                     border_col, pal.accent, pal.itemHover));
        connect(btn, &QPushButton::clicked, this, [this, c] {
            m_choice = c;
            accept();
        });
        return btn;
    };

    m_switch1_btn = make_choice_btn(
        QStringLiteral("Nintendo Switch"),
        StormLang(QStringLiteral("Режим Switch (Tegra X1, 19,2 МГц, 4-8 ГБ)"),
                  QStringLiteral("Switch mode (Tegra X1, 19.2 MHz, 4-8 GB)")),
        !recommended_switch2, StormIcons::IconId::Gamepad, Choice::Switch1);
    m_switch2_btn = make_choice_btn(
        QStringLiteral("Nintendo Switch 2"),
        StormLang(QStringLiteral("Режим Switch 2 (Ampere T239, 31,25 МГц, 8-12 ГБ)"),
                  QStringLiteral("Switch 2 mode (Ampere T239, 31.25 MHz, 8-12 GB)")),
        recommended_switch2, StormIcons::IconId::BoltLightning, Choice::Switch2);

    root->addWidget(m_switch1_btn);
    root->addWidget(m_switch2_btn);

    m_remember_check = new QCheckBox(
        StormLang(QStringLiteral("Запомнить выбор для этого файла"),
                  QStringLiteral("Remember choice for this file")),
        this);
    m_remember_check->setChecked(true);
    root->addWidget(m_remember_check);

    auto* footer = new QHBoxLayout();
    footer->addStretch(1);
    auto* cancel_btn = new QPushButton(StormLang(QStringLiteral("Отмена"), QStringLiteral("Cancel")), this);
    cancel_btn->setMinimumHeight(32);
    connect(cancel_btn, &QPushButton::clicked, this, &QDialog::reject);
    footer->addWidget(cancel_btn);
    root->addLayout(footer);

    StormDesign::ApplyDialogDesign(this);
}

bool SwitchVersionPickerDialog::ShouldRememberChoice() const noexcept {
    return m_remember_check != nullptr && m_remember_check->isChecked();
}
