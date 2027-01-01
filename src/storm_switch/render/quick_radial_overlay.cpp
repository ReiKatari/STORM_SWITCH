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
#include "storm_switch/common/storm_icons.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"

namespace {

QString ScalingFilterDisplayName(Settings::ScalingFilter flt) {
    switch (flt) {
    case Settings::ScalingFilter::NearestNeighbor:
        return StormLang(QStringLiteral("Ближайший"), QStringLiteral("Nearest"),
                         QStringLiteral("Nächster"), QStringLiteral("Plus proche"),
                         QStringLiteral("邻近"), QStringLiteral("ニアレスト"));
    case Settings::ScalingFilter::Bilinear:
        return StormLang(QStringLiteral("Билинейный"), QStringLiteral("Bilinear"),
                         QStringLiteral("Bilinear"), QStringLiteral("Bilinéaire"),
                         QStringLiteral("双线性"), QStringLiteral("バイリニア"));
    case Settings::ScalingFilter::Bicubic:
        return StormLang(QStringLiteral("Бикубический"), QStringLiteral("Bicubic"),
                         QStringLiteral("Bikubisch"), QStringLiteral("Bicubique"),
                         QStringLiteral("双三次"), QStringLiteral("バイキュービック"));
    case Settings::ScalingFilter::Gaussian:
        return StormLang(QStringLiteral("Гаусс"), QStringLiteral("Gaussian"),
                         QStringLiteral("Gauß"), QStringLiteral("Gaussien"),
                         QStringLiteral("高斯"), QStringLiteral("ガウス"));
    case Settings::ScalingFilter::Lanczos:
        return QStringLiteral("Lanczos");
    case Settings::ScalingFilter::ScaleForce:
        return QStringLiteral("ScaleForce");
    case Settings::ScalingFilter::Fsr:
        return QStringLiteral("AMD FSR 1");
    case Settings::ScalingFilter::Cas:
        return QStringLiteral("AMD CAS");
    case Settings::ScalingFilter::Fsr3:
        return QStringLiteral("AMD FSR 3");
    case Settings::ScalingFilter::Fsr31:
        return QStringLiteral("AMD FSR 3.1");
    default:
        return QStringLiteral("Auto");
    }
}

Settings::ScalingFilter CycleScalingFilter(Settings::ScalingFilter cur) {
    switch (cur) {
    case Settings::ScalingFilter::NearestNeighbor: return Settings::ScalingFilter::Bilinear;
    case Settings::ScalingFilter::Bilinear:        return Settings::ScalingFilter::Bicubic;
    case Settings::ScalingFilter::Bicubic:         return Settings::ScalingFilter::ScaleForce;
    case Settings::ScalingFilter::ScaleForce:      return Settings::ScalingFilter::Fsr;
    case Settings::ScalingFilter::Fsr:             return Settings::ScalingFilter::Cas;
    case Settings::ScalingFilter::Cas:             return Settings::ScalingFilter::Fsr31;
    default:                                       return Settings::ScalingFilter::NearestNeighbor;
    }
}

QString QuickInputLayoutLocalizedName(Core::QuickInputLayout layout) {
    switch (layout) {
    case Core::QuickInputLayout::Gamepad:
        return StormLang(QStringLiteral("Геймпад"), QStringLiteral("Gamepad"),
                         QStringLiteral("Controller"), QStringLiteral("Manette"),
                         QStringLiteral("手柄"), QStringLiteral("ゲームパッド"));
    case Core::QuickInputLayout::KeyboardMouseFps:
        return StormLang(QStringLiteral("Клавиатура и мышь"), QStringLiteral("Keyboard & Mouse"),
                         QStringLiteral("Tastatur & Maus"), QStringLiteral("Clavier et souris"),
                         QStringLiteral("键鼠"), QStringLiteral("キーボードとマウス"));
    case Core::QuickInputLayout::Touch:
        return StormLang(QStringLiteral("Сенсор"), QStringLiteral("Touch"),
                         QStringLiteral("Touch"), QStringLiteral("Tactile"),
                         QStringLiteral("触控"), QStringLiteral("タッチ"));
    default:
        return QString::fromLatin1(Core::GamepadPresetEngine::LayoutDisplayName(layout));
    }
}

} // namespace

QuickRadialOverlay::QuickRadialOverlay(QWidget* parent, Callbacks callbacks)
    : QWidget(parent), m_cb(std::move(callbacks)) {
    setWindowFlags(Qt::FramelessWindowHint | Qt::Tool);
    setAttribute(Qt::WA_TranslucentBackground);
    resize(480, 290);

    const auto pal = StormTheme::GetThemePalette();
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(10);

    auto* hdr = new QHBoxLayout();
    hdr->setSpacing(8);
    auto* ico = new QLabel(this);
    ico->setPixmap(StormIcons::GetPixmap(StormIcons::IconId::BoltLightning, 18));
    hdr->addWidget(ico);
    auto* title = new QLabel(
        StormLang(QStringLiteral("Быстрое меню оверлея"), QStringLiteral("Quick Overlay Menu"),
                  QStringLiteral("Schnell-Overlay-Menü"), QStringLiteral("Menu rapide"),
                  QStringLiteral("快捷悬浮菜单"), QStringLiteral("クイックオーバーレイ")),
        this);
    title->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 13px; color: %1;").arg(pal.textPrimary));
    hdr->addWidget(title);
    hdr->addStretch(1);
    auto* close_btn = new QPushButton(QStringLiteral("Esc"), this);
    close_btn->setFixedSize(48, 26);
    close_btn->setStyleSheet(QStringLiteral("border-radius: 6px;"));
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

    const QString btn_css = QStringLiteral(
        "QPushButton { border-radius: 6px; padding: 8px 10px; font-weight: bold; text-align: left; }");

    m_btn_scale = new QPushButton(StormIcons::Get(StormIcons::IconId::ResolutionScale, 16), {}, this);
    m_btn_scale->setStyleSheet(btn_css);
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

    m_btn_upscaler = new QPushButton(StormIcons::Get(StormIcons::IconId::UpscaleFilter, 16), {}, this);
    m_btn_upscaler->setStyleSheet(btn_css);
    connect(m_btn_upscaler, &QPushButton::clicked, this, [this] {
        const auto next = CycleScalingFilter(Settings::values.scaling_filter.GetValue());
        Settings::values.scaling_filter.SetValue(next);
        RefreshLabels();
    });
    grid->addWidget(m_btn_upscaler, 0, 1);

    m_btn_fps = new QPushButton(StormIcons::Get(StormIcons::IconId::FpsMeter, 16), {}, this);
    m_btn_fps->setStyleSheet(btn_css);
    connect(m_btn_fps, &QPushButton::clicked, this, [this] {
        const auto cur = Settings::values.dynamic_fps_cap_ladder.GetValue();
        const int next = (static_cast<int>(cur) + 1) % 3;
        Settings::values.dynamic_fps_cap_ladder.SetValue(static_cast<Settings::DynamicFpsLadderMode>(next));
        RefreshLabels();
    });
    grid->addWidget(m_btn_fps, 1, 0);

    m_btn_layout = new QPushButton(StormIcons::Get(StormIcons::IconId::Gamepad, 16), {}, this);
    m_btn_layout->setStyleSheet(btn_css);
    connect(m_btn_layout, &QPushButton::clicked, this, [this] {
        m_layout_idx = (m_layout_idx + 1) % 3;
        Core::GamepadPresetEngine::ApplyQuickInputLayout(
            static_cast<Core::QuickInputLayout>(m_layout_idx), 0);
        RefreshLabels();
    });
    grid->addWidget(m_btn_layout, 1, 1);

    auto* btn_save = new QPushButton(
        StormIcons::Get(StormIcons::IconId::SaveDisk, 16),
        StormLang(QStringLiteral("Быстрое сохранение"), QStringLiteral("Quick Save"),
                  QStringLiteral("Schnellspeichern"), QStringLiteral("Sauvegarde rapide"),
                  QStringLiteral("快速存档"), QStringLiteral("クイックセーブ")),
        this);
    btn_save->setStyleSheet(btn_css);
    connect(btn_save, &QPushButton::clicked, this, [this] {
        if (m_cb.on_quick_save) m_cb.on_quick_save();
    });
    grid->addWidget(btn_save, 2, 0);

    auto* btn_load = new QPushButton(
        StormIcons::Get(StormIcons::IconId::DownloadArrow, 16),
        StormLang(QStringLiteral("Быстрая загрузка"), QStringLiteral("Quick Load"),
                  QStringLiteral("Schnellladen"), QStringLiteral("Chargement rapide"),
                  QStringLiteral("快速读档"), QStringLiteral("クイックロード")),
        this);
    btn_load->setStyleSheet(btn_css);
    connect(btn_load, &QPushButton::clicked, this, [this] {
        if (m_cb.on_quick_load) m_cb.on_quick_load();
    });
    grid->addWidget(btn_load, 2, 1);

    auto* btn_cheats = new QPushButton(
        StormIcons::Get(StormIcons::IconId::Cheats, 16),
        StormLang(QStringLiteral("Читы и патчи"), QStringLiteral("Cheats and Patches"),
                  QStringLiteral("Cheats und Patches"), QStringLiteral("Codes et correctifs"),
                  QStringLiteral("金手指与补丁"), QStringLiteral("チートとパッチ")),
        this);
    btn_cheats->setStyleSheet(btn_css);
    connect(btn_cheats, &QPushButton::clicked, this, [this] {
        if (m_cb.on_open_cheats) m_cb.on_open_cheats();
    });
    grid->addWidget(btn_cheats, 3, 0);

    auto* btn_prof = new QPushButton(
        StormIcons::Get(StormIcons::IconId::Frametime, 16),
        StormLang(QStringLiteral("Профилировщик кадров"), QStringLiteral("Frame Profiler"),
                  QStringLiteral("Frame-Profiler"), QStringLiteral("Profileur d'images"),
                  QStringLiteral("帧率分析器"), QStringLiteral("フレームプロファイラ")),
        this);
    btn_prof->setStyleSheet(btn_css);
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
    m_btn_scale->setText(
        StormLang(QStringLiteral("Масштаб: %1"), QStringLiteral("Scale: %1"),
                  QStringLiteral("Skalierung: %1"), QStringLiteral("Échelle : %1"),
                  QStringLiteral("缩放: %1"), QStringLiteral("解像度: %1")).arg(rtxt));

    const auto flt = Settings::values.scaling_filter.GetValue();
    m_btn_upscaler->setText(
        StormLang(QStringLiteral("Фильтр: %1"), QStringLiteral("Filter: %1"),
                  QStringLiteral("Filter: %1"), QStringLiteral("Filtre : %1"),
                  QStringLiteral("滤镜: %1"), QStringLiteral("フィルタ: %1"))
            .arg(ScalingFilterDisplayName(flt)));

    const auto lad = Settings::values.dynamic_fps_cap_ladder.GetValue();
    QString ftxt = StormLang(QStringLiteral("Авто"), QStringLiteral("Auto"),
                             QStringLiteral("Auto"), QStringLiteral("Auto"),
                             QStringLiteral("自动"), QStringLiteral("自動"));
    if (lad == Settings::DynamicFpsLadderMode::Off) {
        ftxt = StormLang(QStringLiteral("Выкл."), QStringLiteral("Off"),
                         QStringLiteral("Aus"), QStringLiteral("Désactivé"),
                         QStringLiteral("关闭"), QStringLiteral("オフ"));
    } else if (lad == Settings::DynamicFpsLadderMode::Aggressive) {
        ftxt = QStringLiteral("40/30");
    }
    m_btn_fps->setText(
        StormLang(QStringLiteral("Лимит FPS: %1"), QStringLiteral("FPS Cap: %1"),
                  QStringLiteral("FPS-Limit: %1"), QStringLiteral("Limite FPS : %1"),
                  QStringLiteral("FPS 上限: %1"), QStringLiteral("FPS 上限: %1")).arg(ftxt));

    m_btn_layout->setText(
        StormLang(QStringLiteral("Ввод: %1"), QStringLiteral("Input: %1"),
                  QStringLiteral("Eingabe: %1"), QStringLiteral("Entrée : %1"),
                  QStringLiteral("输入: %1"), QStringLiteral("入力: %1"))
            .arg(QuickInputLayoutLocalizedName(static_cast<Core::QuickInputLayout>(m_layout_idx))));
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
    bg.setAlpha(236);
    p.setBrush(bg);
    p.setPen(QPen(QColor(pal.accent), 1.5));
    p.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 8, 8);
}
