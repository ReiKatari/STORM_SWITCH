// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/render/quick_radial_overlay.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

#include "common/settings.h"
#include "core/gamepad_preset_engine.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"

QuickRadialOverlay::QuickRadialOverlay(QWidget* parent, Callbacks callbacks)
    : QWidget(parent), m_cb(std::move(callbacks)) {
    setWindowFlags(Qt::FramelessWindowHint | Qt::Tool);
    setAttribute(Qt::WA_TranslucentBackground);
    resize(420, 260);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(10);

    auto* hdr = new QHBoxLayout();
    auto* title = new QLabel(
        StormLang(QStringLiteral("Быстрое меню STORM"), QStringLiteral("STORM Quick Overlay")),
        this);
    title->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 13px; color: #ffffff;"));
    hdr->addWidget(title);
    hdr->addStretch(1);
    auto* close_btn = new QPushButton(QStringLiteral("ESC"), this);
    close_btn->setFixedSize(46, 26);
    connect(close_btn, &QPushButton::clicked, this, [this] {
        hide();
        if (m_cb.on_dismiss) {
            m_cb.on_dismiss();
        }
    });
    hdr->addWidget(close_btn);
    root->addLayout(hdr);

    auto* grid = new QGridLayout();
    grid->setSpacing(8);

    m_btn_scale = new QPushButton(this);
    connect(m_btn_scale, &QPushButton::clicked, this, [this] {
        const auto cur = Settings::values.resolution_setup.GetValue();
        Settings::ResolutionSetup next = Settings::ResolutionSetup::Res1X;
        if (cur == Settings::ResolutionSetup::Res1X) next = Settings::ResolutionSetup::Res3_2X;
        else if (cur == Settings::ResolutionSetup::Res3_2X) next = Settings::ResolutionSetup::Res2X;
        else if (cur == Settings::ResolutionSetup::Res2X) next = Settings::ResolutionSetup::Res3X;
        else if (cur == Settings::ResolutionSetup::Res3X) next = Settings::ResolutionSetup::Res3_4X;
        Settings::values.resolution_setup.SetValue(next);
        Settings::RequestResolutionUpdate();
        RefreshLabels();
    });
    grid->addWidget(m_btn_scale, 0, 0);

    m_btn_upscaler = new QPushButton(this);
    connect(m_btn_upscaler, &QPushButton::clicked, this, [this] {
        const int next = (static_cast<int>(Settings::values.scaling_filter.GetValue()) + 1) % 6;
        Settings::values.scaling_filter.SetValue(static_cast<Settings::ScalingFilter>(next));
        RefreshLabels();
    });
    grid->addWidget(m_btn_upscaler, 0, 1);

    m_btn_fps = new QPushButton(this);
    connect(m_btn_fps, &QPushButton::clicked, this, [this] {
        const auto cur = Settings::values.dynamic_fps_cap_ladder.GetValue();
        const int next = (static_cast<int>(cur) + 1) % 3;
        Settings::values.dynamic_fps_cap_ladder.SetValue(static_cast<Settings::DynamicFpsLadderMode>(next));
        RefreshLabels();
    });
    grid->addWidget(m_btn_fps, 1, 0);

    m_btn_layout = new QPushButton(this);
    connect(m_btn_layout, &QPushButton::clicked, this, [this] {
        m_layout_idx = (m_layout_idx + 1) % 3;
        Core::GamepadPresetEngine::ApplyQuickInputLayout(
            static_cast<Core::QuickInputLayout>(m_layout_idx), 0);
        RefreshLabels();
    });
    grid->addWidget(m_btn_layout, 1, 1);

    auto* btn_save = new QPushButton(
        StormLang(QStringLiteral("Быстрое сохранение"), QStringLiteral("Quick Save")), this);
    connect(btn_save, &QPushButton::clicked, this, [this] {
        if (m_cb.on_quick_save) m_cb.on_quick_save();
    });
    grid->addWidget(btn_save, 2, 0);

    auto* btn_load = new QPushButton(
        StormLang(QStringLiteral("Быстрая загрузка"), QStringLiteral("Quick Load")), this);
    connect(btn_load, &QPushButton::clicked, this, [this] {
        if (m_cb.on_quick_load) m_cb.on_quick_load();
    });
    grid->addWidget(btn_load, 2, 1);

    auto* btn_cheats = new QPushButton(
        StormLang(QStringLiteral("Читы и патчи"), QStringLiteral("Cheats")), this);
    connect(btn_cheats, &QPushButton::clicked, this, [this] {
        if (m_cb.on_open_cheats) m_cb.on_open_cheats();
    });
    grid->addWidget(btn_cheats, 3, 0);

    auto* btn_prof = new QPushButton(
        StormLang(QStringLiteral("Профилировщик / Bug Bundle"), QStringLiteral("Bottleneck / Bug Bundle")),
        this);
    connect(btn_prof, &QPushButton::clicked, this, [this] {
        if (m_cb.on_open_bottleneck) m_cb.on_open_bottleneck();
    });
    grid->addWidget(btn_prof, 3, 1);

    root->addLayout(grid);
    RefreshLabels();
}

void QuickRadialOverlay::ToggleOverlay() {
    if (isVisible()) {
        hide();
        if (m_cb.on_dismiss) m_cb.on_dismiss();
        return;
    }
    RefreshLabels();
    if (parentWidget()) {
        const auto center = parentWidget()->frameGeometry().center();
        move(center.x() - width() / 2, center.y() - height() / 2);
    }
    show();
    raise();
    activateWindow();
}

void QuickRadialOverlay::RefreshLabels() {
    const auto res = Settings::values.resolution_setup.GetValue();
    QString rtxt = QStringLiteral("1x");
    if (res == Settings::ResolutionSetup::Res3_4X) rtxt = QStringLiteral("0.75x");
    else if (res == Settings::ResolutionSetup::Res3_2X) rtxt = QStringLiteral("1.5x");
    else if (res == Settings::ResolutionSetup::Res2X) rtxt = QStringLiteral("2x");
    else if (res == Settings::ResolutionSetup::Res3X) rtxt = QStringLiteral("3x");
    m_btn_scale->setText(QStringLiteral("Scale: %1").arg(rtxt));

    const auto flt = Settings::values.scaling_filter.GetValue();
    m_btn_upscaler->setText(QStringLiteral("Filter: %1").arg(static_cast<int>(flt)));

    const auto lad = Settings::values.dynamic_fps_cap_ladder.GetValue();
    QString ftxt = QStringLiteral("Auto");
    if (lad == Settings::DynamicFpsLadderMode::Off) ftxt = QStringLiteral("Off");
    else if (lad == Settings::DynamicFpsLadderMode::Aggressive) ftxt = QStringLiteral("40/30");
    m_btn_fps->setText(QStringLiteral("FPS Ladder: %1").arg(ftxt));

    m_btn_layout->setText(QStringLiteral("Input: %1").arg(
        QString::fromLatin1(Core::GamepadPresetEngine::LayoutDisplayName(
            static_cast<Core::QuickInputLayout>(m_layout_idx)))));
}

void QuickRadialOverlay::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        hide();
        if (m_cb.on_dismiss) m_cb.on_dismiss();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void QuickRadialOverlay::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const auto pal = StormTheme::GetThemePalette();
    QColor bg(pal.bg);
    bg.setAlpha(232);
    p.setBrush(bg);
    p.setPen(QPen(QColor(pal.accent), 1.5));
    p.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 14, 14);
}
