// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cmath>
#include <numeric>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTabWidget>
#include <QGroupBox>
#include <QKeyEvent>
#include <QSlider>
#include <QTextStream>
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"
#include "storm_switch/common/storm_design_engine.h"
#include <QVBoxLayout>

#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/settings.h"
#include "core/arm/dynarmic/storm_tier2_compiler.h"
#include "core/core.h"
#include "core/dynamic_performance_scaler.h"
#include "core/hle/service/game_engine_detector.h"
#include "core/memory/cheat_engine.h"
#include "core/perf_bottleneck.h"
#include "core/perf_stats.h"
#include "core/save_state.h"
#include "video_core/texture_cache/custom_texture_pack.h"
#include "input_common/drivers/virtual_amiibo.h"
#include "input_common/main.h"
#include "qt_common/abstract/frontend.h"
#include "storm_switch/main_window.h"
#include "storm_switch/render/performance_overlay.h"
#include "video_core/gpu.h"
#include "video_core/shader_notify.h"
#include <QIcon>
#include <QPixmap>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#endif

namespace {
QIcon MakeVectorCloseIcon(int size = 16, const QColor& color = QColor(148, 163, 184)) {
    QPixmap px(size, size);
    px.fill(Qt::transparent);
    QPainter p(&px);
    p.setRenderHint(QPainter::Antialiasing);
    QPen pen(color, 1.8, Qt::SolidLine, Qt::RoundCap);
    p.setPen(pen);
    const qreal m = size * 0.25;
    const qreal s = size - m;
    p.drawLine(QPointF(m, m), QPointF(s, s));
    p.drawLine(QPointF(s, m), QPointF(m, s));
    return QIcon(px);
}
} // namespace

// Custom lightweight FPS / Frametime Graph Widget
class FpsGraphWidget : public QWidget {
public:
    explicit FpsGraphWidget(QWidget* parent = nullptr, int min_height = 80)
        : QWidget(parent) {
        setMinimumHeight(min_height);
        setAttribute(Qt::WA_OpaquePaintEvent, false);
    }

    void setSamples(const std::deque<double>& samples, double max_fps) {
        m_samples = samples;
        m_max_fps = std::max(30.0, max_fps);
        update();
    }

protected:
    void paintEvent(QPaintEvent* event) override {
        Q_UNUSED(event);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);

        const int w = width();
        const int h = height();

        const auto gpal = StormTheme::GetThemePalette();
        const QColor gbg_base(gpal.inputBg);
        const QColor ggrid_base(gpal.border);
        painter.fillRect(rect(), QColor(gbg_base.red(), gbg_base.green(), gbg_base.blue(), 220));
        painter.setPen(QPen(QColor(ggrid_base.red(), ggrid_base.green(), ggrid_base.blue(), 180), 1, Qt::DashLine));
        painter.drawLine(0, h / 2, w, h / 2);
        painter.drawLine(0, h / 4, w, h / 4);
        painter.drawLine(0, 3 * h / 4, w, 3 * h / 4);

        if (m_samples.size() < 2) {
            return;
        }

        // Compute polyline points
        QVector<QPointF> points;
        points.reserve(static_cast<int>(m_samples.size()));

        const double step = static_cast<double>(w) / static_cast<double>(NUM_FPS_SAMPLES_GRAPH);
        const double startX = w - static_cast<double>(m_samples.size() - 1) * step;

        for (size_t i = 0; i < m_samples.size(); ++i) {
            const double x = startX + static_cast<double>(i) * step;
            const double norm = std::clamp(m_samples[i] / m_max_fps, 0.0, 1.0);
            const double y = static_cast<double>(h) - (norm * static_cast<double>(h - 8)) - 4.0;
            points.append(QPointF(x, y));
        }

        QColor gacc(gpal.accent);
        if (!gacc.isValid()) gacc = QColor(0, 210, 255);
        if (!points.isEmpty()) {
            QPainterPath fillPath;
            fillPath.moveTo(points.first().x(), static_cast<double>(h));
            for (const auto& pt : points) {
                fillPath.lineTo(pt);
            }
            fillPath.lineTo(points.last().x(), static_cast<double>(h));
            fillPath.closeSubpath();

            QLinearGradient fillGrad(0, 0, 0, h);
            fillGrad.setColorAt(0.0, QColor(gacc.red(), gacc.green(), gacc.blue(), 90));
            fillGrad.setColorAt(1.0, QColor(gacc.red(), gacc.green(), gacc.blue(), 5));
            painter.fillPath(fillPath, fillGrad);
        }

        painter.setPen(QPen(gacc, 2));
        painter.drawPolyline(points.data(), points.size());
    }

private:
    static constexpr size_t NUM_FPS_SAMPLES_GRAPH = 120;
    std::deque<double> m_samples;
    double m_max_fps = 60.0;
};

PerformanceOverlay::PerformanceOverlay(MainWindow* parent)
    : QWidget(parent), m_mainWindow{parent} {
    setAttribute(Qt::WA_TranslucentBackground);
    setWindowFlags(Qt::FramelessWindowHint | Qt::Tool);
    raise();

    SetupUI();

    resetPosition(m_mainWindow->pos());
    connect(parent, &MainWindow::positionChanged, this, &PerformanceOverlay::resetPosition);
    connect(m_mainWindow, &MainWindow::statsUpdated, this, &PerformanceOverlay::updateStats);
}

PerformanceOverlay::~PerformanceOverlay() = default;

void PerformanceOverlay::SetupUI() {
    const auto po_pal = StormTheme::GetThemePalette();
    const QColor card_c(po_pal.card), acc_c(po_pal.accent);
    auto* root_layout = new QVBoxLayout(this);
    root_layout->setContentsMargins(0, 0, 0, 0);
    root_layout->setSpacing(0);

    // A-10: single consolidated OSD + Sidebar stylesheet matching dynamic STORM palette
    setStyleSheet(QStringLiteral(
        "QWidget { color: %1; font-size: 12px; }"
        "QTabWidget::pane { border: 1px solid %2; background: %3; border-radius: 8px; }"
        "QTabBar::tab { background: %4; color: %1; padding: 7px 14px; border: 1px solid %2; "
        "border-top-left-radius: 6px; border-top-right-radius: 6px; margin-right: 2px; font-weight: bold; }"
        "QTabBar::tab:selected { background: %2; color: %5; border-bottom: 2px solid %5; }"
        "QPushButton { background: %6; border: 1px solid %2; border-radius: 6px; color: %1; padding: 6px 12px; font-weight: 500; }"
        "QPushButton:hover { border: 1px solid %5; color: %5; background: %2; }"
        "QPushButton:pressed { background: %5; color: %8; }"
        "QPushButton:disabled { background: %4; border: 1px solid %2; color: %7; }"
        "QListWidget { background: %3; border: 1px solid %2; border-radius: 6px; padding: 4px; color: %1; }"
        "QListWidget::item { padding: 5px; border-radius: 4px; margin-bottom: 2px; }"
        "QListWidget::item:hover { background: %2; color: %5; }"
        "QComboBox { background: %4; border: 1px solid %2; border-radius: 6px; padding: 5px 10px; color: %1; }"
        "QComboBox::drop-down { border: none; width: 20px; }"
        "QCheckBox { spacing: 8px; color: %1; }"
        "QScrollArea#SidebarScroll { background: transparent; border: none; }"
        "QWidget#SidebarScrollContents { background: transparent; }"
        "QGroupBox[ovRole=\"bento\"] {"
        "  background: %14; border: 1px solid %2;"
        "  border-radius: 8px; margin-top: 14px; padding: 18px 10px 10px 10px; font-weight: bold; color: %5;"
        "}"
        "QGroupBox[ovRole=\"bento\"]::title {"
        "  subcontrol-origin: margin; subcontrol-position: top left; left: 10px; padding: 2px 8px;"
        "  color: %5; font-size: 11px; font-weight: bold; background: %4;"
        "  border: 1px solid %2; border-radius: 4px;"
        "}"
        "QLabel[ovRole=\"compactTitle\"] { color: %5; font-weight: bold; font-size: 11px; }"
        "QLabel[ovRole=\"compactFps\"] { font-size: 15px; font-weight: bold; color: %9; }"
        "QLabel[ovRole=\"compactFt\"] { font-size: 13px; font-weight: bold; color: %5; }"
        "QLabel[ovRole=\"compactDps\"] { font-size: 11px; font-weight: bold; color: %10; }"
        "QLabel[ovRole=\"compactRam\"] { font-size: 11px; font-weight: bold; color: %9; }"
        "QLabel[ovRole=\"expTitle\"] { font-size: 14px; font-weight: bold; color: %5; }"
        "QLabel[ovRole=\"gameTitle\"] { font-size: 11px; color: %1; }"
        "QLabel[ovRole=\"ftTitle\"] { font-weight: bold; color: %5; font-size: 13px; }"
        "QLabel[ovRole=\"ftValue\"] { font-weight: bold; font-size: 14px; color: %1; }"
        "QLabel[ovRole=\"statWhite\"] { color: %1; }"
        "QLabel[ovRole=\"fpsTitle\"] { font-weight: bold; color: %9; font-size: 13px; }"
        "QLabel[ovRole=\"fpsValue\"] { font-weight: bold; font-size: 15px; color: %5; }"
        "QLabel[ovRole=\"boldAmber\"] { font-weight: bold; color: %11; }"
        "QLabel[ovRole=\"boldGreen\"] { font-weight: bold; color: %10; }"
        "QLabel[ovRole=\"boldSky\"] { font-weight: bold; color: %9; }"
        "QLabel[ovRole=\"textPrimary\"] { color: %1; }"
        "QLabel[ovRole=\"textAccent\"] { color: %5; }"
        "QLabel[ovRole=\"infoSmall\"] { color: %1; font-size: 11px; }"
        "QLabel[ovRole=\"fieldLabel\"] { font-weight: 500; }"
        "QLabel[ovRole=\"cheatStatus\"] { font-weight: bold; color: %9; }"
        "QLabel[ovRole=\"cheatStatus\"][ovTone=\"empty\"] { font-weight: normal; color: %1; }"
        "QLabel[ovRole=\"cheatStatus\"][ovTone=\"active\"] { font-weight: bold; color: %10; }"
        "QLabel[ovRole=\"cheatStatus\"][ovTone=\"updated\"] { font-weight: bold; color: %5; }"
        "QLabel[ovRole=\"slotLabel\"] { font-weight: 500; min-width: 280px; }"
        "QLabel[ovRole=\"slotLabel\"][ovTone=\"occupied\"] { font-weight: bold; color: %9; }"
        "QLabel[ovRole=\"slotLabel\"][ovTone=\"empty\"] { font-weight: normal; color: %1; }"
        "QLabel[ovRole=\"saveStatus\"] { font-weight: bold; color: %10; font-size: 12px; }"
        "QLabel[ovRole=\"saveStatus\"][ovTone=\"error\"] { font-weight: bold; color: %13; font-size: 12px; }"
        "QLabel[ovRole=\"amiiboStatus\"] { font-size: 12px; font-weight: normal; color: %1; }"
        "QLabel[ovRole=\"amiiboStatus\"][ovTone=\"active\"] { font-size: 12px; font-weight: bold; color: %10; }"
        "QLabel[ovRole=\"dockedStatus\"] { font-weight: bold; font-size: 13px; color: %9; }"
        "QLabel[ovRole=\"dockedStatus\"][ovTone=\"handheld\"] { color: %10; }"
        "QLabel[ovRole=\"sidebarTitle\"] { font-weight: 800; font-size: 13px; color: %5; letter-spacing: 0.5px; }"
        "QLabel[ovRole=\"sidebarSubtitle\"] { font-size: 11px; color: %7; font-weight: 600; padding-bottom: 2px; }"
        "QLabel[ovRole=\"sidebarField\"] { font-size: 11px; font-weight: 600; }"
        "QLabel[ovRole=\"sidebarHint\"] { font-size: 10px; color: %7; }"
        "QCheckBox[ovRole=\"chkSky\"] { font-weight: bold; color: %9; }"
        "QCheckBox[ovRole=\"chkAccent\"] { font-weight: bold; color: %5; }"
        "QCheckBox[ovRole=\"chkGreen\"] { font-weight: bold; color: %10; }"
        "QCheckBox[ovRole=\"chkAmber\"] { font-weight: bold; color: %11; }"
        "QCheckBox[ovRole=\"chkPink\"] { font-weight: bold; color: %12; }"
        "QPushButton[ovRole=\"sidebarBtn\"] {"
        "  background: %15; border: 1px solid %5; border-radius: 4px;"
        "  color: %1; font-weight: bold; font-size: 10px; padding: 2px 6px; min-height: 18px;"
        "}"
        "QPushButton[ovRole=\"sidebarBtn\"]:hover { background: %5; color: %8; border: 1px solid %5; }"
        "QPushButton[ovRole=\"expandBtn\"] { padding: 2px 8px; font-size: 10px; font-weight: bold; border-color: %5; color: %5; }"
        "QPushButton[ovRole=\"compactClose\"] { padding: 0; font-size: 11px; }"
        "QPushButton[ovRole=\"compactBtn\"] { padding: 3px 10px; font-size: 11px; }"
        "QPushButton[ovRole=\"expClose\"] { padding: 0; font-size: 12px; font-weight: bold; }"
        "QPushButton[ovRole=\"reloadBtn\"] { padding: 4px 10px; font-size: 11px; }"
        "QPushButton[ovRole=\"slotSave\"] { padding: 4px 12px; font-weight: bold; }"
        "QPushButton[ovRole=\"slotLoad\"] { padding: 4px 12px; font-weight: bold; color: %9; }"
        "QPushButton[ovRole=\"slotLoad\"]:disabled { background: %4; border: 1px solid %2; color: %7; }"
        "QPushButton[ovRole=\"injectAmiibo\"] { background: %5; color: %8; font-weight: bold; padding: 7px 16px; }"
        "QPushButton[ovRole=\"ejectAmiibo\"] { padding: 7px 16px; }"
        "QPushButton[ovRole=\"toggleDocked\"] { padding: 5px 14px; font-weight: bold; border-color: %5; color: %5; }"
        "QPushButton[ovRole=\"healGpuBtn\"] {"
        "  background: %5; border: 1px solid %9; border-radius: 6px; color: %8; font-weight: bold; padding: 6px 12px;"
        "}"
        "QPushButton[ovRole=\"healGpuBtn\"]:hover { background: %9; color: %8; border: 1px solid %5; }"
        "QPushButton[ovRole=\"sidebarToHud\"] { padding: 3px 8px; font-size: 10.5px; font-weight: bold; border-radius: 5px; }"
        "QPushButton[ovRole=\"sidebarClose\"] { padding: 0; font-size: 11px; font-weight: bold; border-radius: 4px; }"
        "QPushButton[ovRole=\"sidebarStop\"] { color: %13; border-color: %13; }"
    ).arg(
        po_pal.textPrimary, po_pal.border, po_pal.card, po_pal.surface, po_pal.accent,
        po_pal.buttonBg, po_pal.textSecondary, StormTheme::ContrastTextForHex(po_pal.accent), po_pal.accentHover
    ).arg(
        po_pal.is_light ? QStringLiteral("#047857") : QStringLiteral("#34D399"), po_pal.is_light ? QStringLiteral("#B45309") : QStringLiteral("#F59E0B"),
        po_pal.is_light ? QStringLiteral("#BE185D") : QStringLiteral("#F472B6"), po_pal.is_light ? QStringLiteral("#B91C1C") : QStringLiteral("#EF4444"),
        QStringLiteral("rgba(%1, %2, %3, 210)").arg(card_c.red()).arg(card_c.green()).arg(card_c.blue()),
        QStringLiteral("rgba(%1, %2, %3, 45)").arg(acc_c.red()).arg(acc_c.green()).arg(acc_c.blue())));

    m_stack = new QStackedWidget(this);

    // ==========================================
    // 1. Compact Mode Widget (Mini HUD)
    // ==========================================
    m_compact_widget = new QWidget(this);
    m_compact_widget->setFixedSize(280, 185);
    auto* compact_layout = new QVBoxLayout(m_compact_widget);
    compact_layout->setContentsMargins(10, 8, 10, 8);
    compact_layout->setSpacing(6);

    auto* compact_header = new QHBoxLayout();
    auto* compact_title = new QLabel(QStringLiteral("STORM OSD"), m_compact_widget);
    compact_title->setProperty("ovRole", QStringLiteral("compactTitle"));
    compact_header->addWidget(compact_title);
    compact_header->addStretch(1);

    auto* btn_storm_sidebar = new QPushButton(StormLang(QStringLiteral("F10"), QStringLiteral("F10")), m_compact_widget);
    btn_storm_sidebar->setProperty("ovRole", QStringLiteral("sidebarBtn"));
    btn_storm_sidebar->setCursor(Qt::PointingHandCursor);
    btn_storm_sidebar->setToolTip(StormLang(QStringLiteral("Быстрые настройки (F10)"), QStringLiteral("Quick Settings (F10)")));
    compact_header->addWidget(btn_storm_sidebar);
    connect(btn_storm_sidebar, &QPushButton::clicked, this, &PerformanceOverlay::ToggleSidebar);

    auto* btn_to_expanded = new QPushButton(StormLang(QStringLiteral("Меню (F6)"), QStringLiteral("Menu (F6)")), m_compact_widget);
    btn_to_expanded->setProperty("ovRole", QStringLiteral("expandBtn"));
    compact_header->addWidget(btn_to_expanded);

    auto* btn_compact_close = new QPushButton(m_compact_widget);
    btn_compact_close->setProperty("ovRole", QStringLiteral("compactClose"));
    btn_compact_close->setIcon(MakeVectorCloseIcon(16));
    btn_compact_close->setFixedSize(20, 20);
    compact_header->addWidget(btn_compact_close);
    compact_layout->addLayout(compact_header);

    auto* compact_stats_row = new QHBoxLayout();
    m_compact_fps = new QLabel(tr("0 fps"), m_compact_widget);
    m_compact_fps->setProperty("ovRole", QStringLiteral("compactFps"));
    compact_stats_row->addWidget(m_compact_fps);

    m_compact_ft = new QLabel(StormLang(QStringLiteral("0.0 мс"), QStringLiteral("0.0 ms")), m_compact_widget);
    m_compact_ft->setProperty("ovRole", QStringLiteral("compactFt"));
    compact_stats_row->addWidget(m_compact_ft);

    m_compact_dps = new QLabel(m_compact_widget);
    m_compact_dps->setProperty("ovRole", QStringLiteral("compactDps"));
    compact_stats_row->addWidget(m_compact_dps);
    compact_stats_row->addStretch(1);
    compact_layout->addLayout(compact_stats_row);

    m_compact_ram = new QLabel(m_compact_widget);
    m_compact_ram->setProperty("ovRole", QStringLiteral("compactRam"));
    compact_layout->addWidget(m_compact_ram);

    m_compact_fpsGraph = new FpsGraphWidget(m_compact_widget, 90);
    compact_layout->addWidget(m_compact_fpsGraph, 1);

    connect(btn_to_expanded, &QPushButton::clicked, this, &PerformanceOverlay::OnToggleExpand);
    connect(btn_compact_close, &QPushButton::clicked, this, &QWidget::close);

    // ==========================================
    // 2. Expanded Mode Widget (Full Tesla OSD Menu)
    // ==========================================
    m_expanded_widget = new QWidget(this);
    m_expanded_widget->setFixedSize(650, 470);
    auto* exp_layout = new QVBoxLayout(m_expanded_widget);
    exp_layout->setContentsMargins(12, 10, 12, 10);
    exp_layout->setSpacing(8);

    // Header bar
    auto* exp_header = new QHBoxLayout();
    auto* exp_title = new QLabel(tr("STORM SWITCH - Tesla OSD"), m_expanded_widget);
    exp_title->setProperty("ovRole", QStringLiteral("expTitle"));
    exp_header->addWidget(exp_title);

    m_game_title_lbl = new QLabel(m_expanded_widget);
    m_game_title_lbl->setProperty("ovRole", QStringLiteral("gameTitle"));
    exp_header->addWidget(m_game_title_lbl);
    exp_header->addStretch(1);

    auto* btn_to_compact = new QPushButton(tr("Minimize to HUD"), m_expanded_widget);
    btn_to_compact->setProperty("ovRole", QStringLiteral("compactBtn"));
    exp_header->addWidget(btn_to_compact);

    auto* btn_exp_close = new QPushButton(m_expanded_widget);
    btn_exp_close->setProperty("ovRole", QStringLiteral("expClose"));
    btn_exp_close->setIcon(MakeVectorCloseIcon(18));
    btn_exp_close->setFixedSize(24, 24);
    exp_header->addWidget(btn_exp_close);
    exp_layout->addLayout(exp_header);

    connect(btn_to_compact, &QPushButton::clicked, this, &PerformanceOverlay::OnToggleExpand);
    connect(btn_exp_close, &QPushButton::clicked, this, &QWidget::close);

    // Tab widget
    m_tabs = new QTabWidget(m_expanded_widget);

    auto* tab_monitoring = new QWidget();
    SetupMonitoringTab(tab_monitoring);
    m_tabs->addTab(tab_monitoring, tr("Monitoring"));

    auto* tab_cheats = new QWidget();
    SetupCheatsTab(tab_cheats);
    m_tabs->addTab(tab_cheats, StormLang(QStringLiteral("Читы"), QStringLiteral("Cheats")));

    auto* tab_saves = new QWidget();
    SetupSaveStatesTab(tab_saves);
    m_tabs->addTab(tab_saves, tr("Save states"));

    auto* tab_amiibo = new QWidget();
    SetupAmiiboTab(tab_amiibo);
    m_tabs->addTab(tab_amiibo, tr("Amiibo"));

    auto* tab_cfw = new QWidget();
    SetupCfwTab(tab_cfw);
    m_tabs->addTab(tab_cfw, tr("CFW tweaks"));

    exp_layout->addWidget(m_tabs, 1);

    // Add to stack
    m_stack->addWidget(m_compact_widget);
    m_stack->addWidget(m_expanded_widget);

    SetupSidebarUI();

    m_stack->setCurrentWidget(m_compact_widget);

    root_layout->addWidget(m_stack);
    adjustSize();
}

void PerformanceOverlay::SetupMonitoringTab(QWidget* tab) {
    auto* layout = new QVBoxLayout(tab);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(10);

    // Row 1: Frametime
    auto* ft_box = new QHBoxLayout();
    auto* ft_title = new QLabel(tr("Frametime:"), tab);
    ft_title->setProperty("ovRole", QStringLiteral("ftTitle"));
    ft_box->addWidget(ft_title);

    m_lbl_ft = new QLabel(StormLang(QStringLiteral("0.00 мс"), QStringLiteral("0.00 ms")), tab);
    m_lbl_ft->setProperty("ovRole", QStringLiteral("ftValue"));
    ft_box->addWidget(m_lbl_ft);

    ft_box->addSpacing(15);
    m_lbl_ft_min = new QLabel(tr("Min: 0.0"), tab);
    m_lbl_ft_max = new QLabel(tr("Max: 0.0"), tab);
    m_lbl_ft_avg = new QLabel(tr("Avg: 0.0"), tab);
    m_lbl_ft_min->setProperty("ovRole", QStringLiteral("statWhite"));
    m_lbl_ft_max->setProperty("ovRole", QStringLiteral("statWhite"));
    m_lbl_ft_avg->setProperty("ovRole", QStringLiteral("statWhite"));
    ft_box->addWidget(m_lbl_ft_min);
    ft_box->addWidget(m_lbl_ft_max);
    ft_box->addWidget(m_lbl_ft_avg);
    ft_box->addStretch(1);
    layout->addLayout(ft_box);

    // Row 2: FPS + 1% Low
    auto* fps_box = new QHBoxLayout();
    auto* fps_title = new QLabel(StormLang(QStringLiteral("Кадры в секунду:"), QStringLiteral("Game FPS:")), tab);
    fps_title->setProperty("ovRole", QStringLiteral("fpsTitle"));
    fps_box->addWidget(fps_title);

    m_lbl_fps = new QLabel(tr("0 fps"), tab);
    m_lbl_fps->setProperty("ovRole", QStringLiteral("fpsValue"));
    fps_box->addWidget(m_lbl_fps);

    fps_box->addSpacing(12);
    m_lbl_fps_min = new QLabel(tr("Min: 0"), tab);
    m_lbl_fps_max = new QLabel(tr("Max: 0"), tab);
    m_lbl_fps_avg = new QLabel(tr("Avg: 0"), tab);
    m_lbl_fps_1low = new QLabel(tr("1% Low: 0"), tab);
    m_lbl_fps_min->setProperty("ovRole", QStringLiteral("statWhite"));
    m_lbl_fps_max->setProperty("ovRole", QStringLiteral("statWhite"));
    m_lbl_fps_avg->setProperty("ovRole", QStringLiteral("statWhite"));
    m_lbl_fps_1low->setProperty("ovRole", QStringLiteral("boldAmber"));
    fps_box->addWidget(m_lbl_fps_min);
    fps_box->addWidget(m_lbl_fps_max);
    fps_box->addWidget(m_lbl_fps_avg);
    fps_box->addWidget(m_lbl_fps_1low);
    fps_box->addStretch(1);
    layout->addLayout(fps_box);

    // Row 3: DPS, Resolution, LSFG & Shaders
    auto* info_box = new QHBoxLayout();
    m_lbl_dps = new QLabel(StormLang(QStringLiteral("Динамическое разрешение: Выкл"), QStringLiteral("DPS: Off")), tab);
    m_lbl_dps->setProperty("ovRole", QStringLiteral("boldGreen"));
    info_box->addWidget(m_lbl_dps);

    m_lbl_res = new QLabel(StormLang(QStringLiteral("Масштаб: 1.0x"), QStringLiteral("Scale: 1.0x")), tab);
    m_lbl_res->setProperty("ovRole", QStringLiteral("textPrimary"));
    info_box->addWidget(m_lbl_res);

    m_lbl_lsfg = new QLabel(StormLang(QStringLiteral("Генерация кадров: Выкл"), QStringLiteral("LSFG: Off")), tab);
    m_lbl_lsfg->setProperty("ovRole", QStringLiteral("boldSky"));
    info_box->addWidget(m_lbl_lsfg);

    m_lbl_shaders = new QLabel(StormLang(QStringLiteral("Шейдеры: 0"), QStringLiteral("Shaders: 0")), tab);
    m_lbl_shaders->setProperty("ovRole", QStringLiteral("textAccent"));
    info_box->addWidget(m_lbl_shaders);

    m_lbl_ram = new QLabel(StormLang(QStringLiteral("ОЗУ: 0.00 ГБ"), QStringLiteral("RAM: 0.00 GB")), tab);
    m_lbl_ram->setProperty("ovRole", QStringLiteral("boldSky"));
    info_box->addWidget(m_lbl_ram);

    info_box->addStretch(1);
    layout->addLayout(info_box);

    // Row 4: Live Bottleneck telemetry, detected engine & HD Texture Pack hot-reload
    auto* tele_box = new QHBoxLayout();
    m_lbl_bottleneck = new QLabel(
        StormLang(QStringLiteral("Профиль: OK | CPU 0.0мс | RBK 0.0мс | SHD 0.0мс"),
                  QStringLiteral("Profile: OK | CPU 0.0ms | RBK 0.0ms | SHD 0.0ms")),
        tab);
    m_lbl_bottleneck->setProperty("ovRole", QStringLiteral("infoSmall"));
    tele_box->addWidget(m_lbl_bottleneck, 1);

    m_btn_reload_hd_tex = new QPushButton(
        StormLang(QStringLiteral("Обновить HD-текстуры"), QStringLiteral("Reload HD Textures")),
        tab);
    m_btn_reload_hd_tex->setProperty("ovRole", QStringLiteral("reloadBtn"));
    m_btn_reload_hd_tex->setCursor(Qt::PointingHandCursor);
    connect(m_btn_reload_hd_tex, &QPushButton::clicked, this, [this]() {
        const u64 tid = (QtCommon::system && QtCommon::system->IsPoweredOn())
                            ? QtCommon::system->GetApplicationProcessProgramID()
                            : 0ULL;
        const size_t count = VideoCommon::CustomTexturePackIndex::Instance().HotReload(tid);
        if (m_btn_reload_hd_tex) {
            m_btn_reload_hd_tex->setText(
                StormLang(QStringLiteral("HD-текстуры: %1").arg(count),
                          QStringLiteral("HD Textures: %1").arg(count)));
        }
    });
    tele_box->addWidget(m_btn_reload_hd_tex);
    layout->addLayout(tele_box);

    // FPS Graph
    m_fpsGraph = new FpsGraphWidget(tab, 160);
    layout->addWidget(m_fpsGraph, 1);
}

void PerformanceOverlay::SetupCheatsTab(QWidget* tab) {
    auto* layout = new QVBoxLayout(tab);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);

    auto* top_row = new QHBoxLayout();
    m_cheat_status = new QLabel(StormLang(QStringLiteral("Чит-коды для текущей игры:"), QStringLiteral("Cheats for current game:")), tab);
    m_cheat_status->setProperty("ovRole", QStringLiteral("cheatStatus"));
    top_row->addWidget(m_cheat_status);
    top_row->addStretch(1);

    auto* btn_reload = new QPushButton(tr("Reload cheats"), tab);
    btn_reload->setProperty("ovRole", QStringLiteral("reloadBtn"));
    connect(btn_reload, &QPushButton::clicked, this, &PerformanceOverlay::OnReloadCheats);
    top_row->addWidget(btn_reload);
    layout->addLayout(top_row);

    m_cheat_list = new QListWidget(tab);
    layout->addWidget(m_cheat_list, 1);

    connect(m_cheat_list, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        int row = m_cheat_list->row(item);
        OnCheatToggled(row);
    });
}

void PerformanceOverlay::SetupSaveStatesTab(QWidget* tab) {
    auto* layout = new QVBoxLayout(tab);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);

    auto* info_lbl = new QLabel(tr("Quick saves work instantly without exiting the game (F5 to save, F7 to load):"), tab);
    info_lbl->setProperty("ovRole", QStringLiteral("infoSmall"));
    layout->addWidget(info_lbl);

    for (int i = 0; i < 5; ++i) {
        auto* row = new QHBoxLayout();
        row->setSpacing(8);

        m_slots[i].label = new QLabel(StormLang(QStringLiteral("Слот %1: [Пусто]"), QStringLiteral("Slot %1: [Empty]")).arg(i + 1), tab);
        m_slots[i].label->setProperty("ovRole", QStringLiteral("slotLabel"));
        row->addWidget(m_slots[i].label, 1);

        m_slots[i].btn_save = new QPushButton(tr("Save"), tab);
        m_slots[i].btn_save->setProperty("ovRole", QStringLiteral("slotSave"));
        connect(m_slots[i].btn_save, &QPushButton::clicked, this, [this, i]() { OnSaveSlot(i + 1); });
        row->addWidget(m_slots[i].btn_save);

        m_slots[i].btn_load = new QPushButton(tr("Load"), tab);
        m_slots[i].btn_load->setProperty("ovRole", QStringLiteral("slotLoad"));
        connect(m_slots[i].btn_load, &QPushButton::clicked, this, [this, i]() { OnLoadSlot(i + 1); });
        row->addWidget(m_slots[i].btn_load);

        layout->addLayout(row);
    }

    m_save_status = new QLabel(tab);
    m_save_status->setProperty("ovRole", QStringLiteral("saveStatus"));
    layout->addWidget(m_save_status);
    layout->addStretch(1);
}

void PerformanceOverlay::SetupAmiiboTab(QWidget* tab) {
    auto* layout = new QVBoxLayout(tab);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(10);

    auto* desc = new QLabel(StormLang(QStringLiteral("Инжектор виртуальных фигурок Amiibo:"), QStringLiteral("Virtual Amiibo Injector:")), tab);
    desc->setProperty("ovRole", QStringLiteral("boldAmber"));
    layout->addWidget(desc);

    auto* select_row = new QHBoxLayout();
    m_amiibo_combo = new QComboBox(tab);
    m_amiibo_combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    select_row->addWidget(m_amiibo_combo, 1);

    m_btn_browse_amiibo = new QPushButton(StormLang(QStringLiteral("Обзор..."), QStringLiteral("Browse...")), tab);
    connect(m_btn_browse_amiibo, &QPushButton::clicked, this, &PerformanceOverlay::OnBrowseAmiibo);
    select_row->addWidget(m_btn_browse_amiibo);
    layout->addLayout(select_row);

    auto* btn_row = new QHBoxLayout();
    m_btn_inject_amiibo = new QPushButton(tr("Inject Amiibo"), tab);
    m_btn_inject_amiibo->setProperty("ovRole", QStringLiteral("injectAmiibo"));
    connect(m_btn_inject_amiibo, &QPushButton::clicked, this, &PerformanceOverlay::OnInjectAmiibo);
    btn_row->addWidget(m_btn_inject_amiibo);

    m_btn_eject_amiibo = new QPushButton(tr("Eject Amiibo"), tab);
    m_btn_eject_amiibo->setProperty("ovRole", QStringLiteral("ejectAmiibo"));
    connect(m_btn_eject_amiibo, &QPushButton::clicked, this, &PerformanceOverlay::OnEjectAmiibo);
    btn_row->addWidget(m_btn_eject_amiibo);
    btn_row->addStretch(1);
    layout->addLayout(btn_row);

    m_amiibo_status = new QLabel(StormLang(QStringLiteral("Amiibo не подключен"), QStringLiteral("No Amiibo Loaded")), tab);
    m_amiibo_status->setProperty("ovRole", QStringLiteral("amiiboStatus"));
    layout->addWidget(m_amiibo_status);
    layout->addStretch(1);
}

void PerformanceOverlay::SetupCfwTab(QWidget* tab) {
    auto* layout = new QVBoxLayout(tab);
    layout->setContentsMargins(12, 10, 12, 10);
    layout->setSpacing(8);

    // 1. ReverseNX (Docked / Handheld on the fly)
    auto* docked_box = new QHBoxLayout();
    m_docked_status = new QLabel(StormLang(QStringLiteral("Режим Switch: ТВ (Docked)"), QStringLiteral("Switch Mode: Docked")), tab);
    m_docked_status->setProperty("ovRole", QStringLiteral("dockedStatus"));
    docked_box->addWidget(m_docked_status, 1);

    m_btn_toggle_docked = new QPushButton(tr("Toggle (ReverseNX)"), tab);
    m_btn_toggle_docked->setProperty("ovRole", QStringLiteral("toggleDocked"));
    connect(m_btn_toggle_docked, &QPushButton::clicked, this, &PerformanceOverlay::OnToggleDocked);
    docked_box->addWidget(m_btn_toggle_docked);
    layout->addLayout(docked_box);

    // 2. Universal Aspect Ratio Selector (All 17 formats)
    auto* aspect_box = new QHBoxLayout();
    auto* aspect_lbl = new QLabel(StormLang(QStringLiteral("Формат экрана (Все режимы):"), QStringLiteral("Aspect Ratio (All Modes):")), tab);
    aspect_lbl->setProperty("ovRole", QStringLiteral("fieldLabel"));
    aspect_box->addWidget(aspect_lbl);

    m_aspect_combo = new QComboBox(tab);
    m_aspect_combo->addItem(StormLang(QStringLiteral("16:9 (Стандарт)"), QStringLiteral("16:9 (Default)")), static_cast<u32>(Settings::AspectRatio::R16_9));
    m_aspect_combo->addItem(StormLang(QStringLiteral("4:3 (Классический)"), QStringLiteral("4:3 (Classic)")), static_cast<u32>(Settings::AspectRatio::R4_3));
    m_aspect_combo->addItem(tr("21:9 (UltraWide)"), static_cast<u32>(Settings::AspectRatio::R21_9));
    m_aspect_combo->addItem(tr("16:10 (Steam Deck / WUXGA)"), static_cast<u32>(Settings::AspectRatio::R16_10));
    m_aspect_combo->addItem(StormLang(QStringLiteral("Растянуть во всё окно (Stretch)"), QStringLiteral("Stretch to Window")), static_cast<u32>(Settings::AspectRatio::Stretch));
    m_aspect_combo->addItem(tr("32:9 (Super UltraWide)"), static_cast<u32>(Settings::AspectRatio::R32_9));
    m_aspect_combo->addItem(StormLang(QStringLiteral("1:1 (Квадрат)"), QStringLiteral("1:1 (Square)")), static_cast<u32>(Settings::AspectRatio::R1_1));
    m_aspect_combo->addItem(StormLang(QStringLiteral("3:2 (Surface / Портатив)"), QStringLiteral("3:2 (Surface / Handheld)")), static_cast<u32>(Settings::AspectRatio::R3_2));
    m_aspect_combo->addItem(tr("5:4 (SXGA)"), static_cast<u32>(Settings::AspectRatio::R5_4));
    m_aspect_combo->addItem(tr("18:9 (2:1 Univisium)"), static_cast<u32>(Settings::AspectRatio::R18_9));
    m_aspect_combo->addItem(StormLang(QStringLiteral("19.5:9 (Смартфоны)"), QStringLiteral("19.5:9 (Smartphones)")), static_cast<u32>(Settings::AspectRatio::R19_5_9));
    m_aspect_combo->addItem(StormLang(QStringLiteral("20:9 (Киноформат)"), QStringLiteral("20:9 (Cinema)")), static_cast<u32>(Settings::AspectRatio::R20_9));
    m_aspect_combo->addItem(StormLang(QStringLiteral("21:10 (Широкий 16:10)"), QStringLiteral("21:10 (Wide 16:10)")), static_cast<u32>(Settings::AspectRatio::R21_10));
    m_aspect_combo->addItem(tr("24:10 (3840x1600 UltraWide+)"), static_cast<u32>(Settings::AspectRatio::R24_10));
    m_aspect_combo->addItem(tr("32:10 (Super UltraWide 16:10)"), static_cast<u32>(Settings::AspectRatio::R32_10));
    m_aspect_combo->addItem(StormLang(QStringLiteral("48:9 (Три монитора 3x16:9)"), QStringLiteral("48:9 (Triple Monitor 3x16:9)")), static_cast<u32>(Settings::AspectRatio::R48_9));
    m_aspect_combo->addItem(StormLang(QStringLiteral("Авто по размеру окна (3D Fit)"), QStringLiteral("Auto Window Fit (3D Fit)")), static_cast<u32>(Settings::AspectRatio::Auto_Window));
    connect(m_aspect_combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &PerformanceOverlay::OnAspectRatioChanged);
    aspect_box->addWidget(m_aspect_combo, 1);
    layout->addLayout(aspect_box);

    // 3. FPS Locker / Speed limit
    auto* fps_limit_box = new QHBoxLayout();
    auto* fps_limit_lbl = new QLabel(StormLang(QStringLiteral("Лимит частоты кадров (FPS Locker):"), QStringLiteral("Framerate Limit (FPS Locker):")), tab);
    fps_limit_lbl->setProperty("ovRole", QStringLiteral("fieldLabel"));
    fps_limit_box->addWidget(fps_limit_lbl);

    m_speed_limit_combo = new QComboBox(tab);
    m_speed_limit_combo->addItem(tr("60 FPS (100%)"), 100);
    m_speed_limit_combo->addItem(tr("30 FPS (50%)"), 50);
    m_speed_limit_combo->addItem(tr("120 FPS (200%)"), 200);
    m_speed_limit_combo->addItem(StormLang(QStringLiteral("Разблокирован (Без лимита)"), QStringLiteral("Unlocked (No Limit)")), 0);
    connect(m_speed_limit_combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &PerformanceOverlay::OnSpeedLimitChanged);
    fps_limit_box->addWidget(m_speed_limit_combo, 1);
    layout->addLayout(fps_limit_box);

    // 4. Toggles Grid (DPS, Auto-Aspect 3D Patch, Auto 60 FPS Unlock, LSFG, HDR10)
    m_chk_auto_aspect = new QCheckBox(StormLang(QStringLiteral("Авто-патч 3D-камеры под формат экрана (без растяжения)"), QStringLiteral("Auto 3D Camera Aspect Patch (No Stretch)")), tab);
    m_chk_auto_aspect->setChecked(Settings::values.auto_aspect_ratio_patch.GetValue());
    m_chk_auto_aspect->setProperty("ovRole", QStringLiteral("chkSky"));
    connect(m_chk_auto_aspect, &QCheckBox::toggled, this, &PerformanceOverlay::OnAutoAspectPatchToggled);
    layout->addWidget(m_chk_auto_aspect);

    m_chk_60fps_unlock = new QCheckBox(StormLang(QStringLiteral("Авто-разблокировка 60/120 FPS (Снятие лимита 30 FPS VSync)"), QStringLiteral("Auto 60/120 FPS Unlock (Remove 30 FPS Cap)")), tab);
    m_chk_60fps_unlock->setChecked(Settings::values.auto_60fps_unlock.GetValue());
    m_chk_60fps_unlock->setProperty("ovRole", QStringLiteral("chkAccent"));
    connect(m_chk_60fps_unlock, &QCheckBox::toggled, this, &PerformanceOverlay::OnAuto60FpsToggled);
    layout->addWidget(m_chk_60fps_unlock);

    auto* row_toggles = new QHBoxLayout();
    m_chk_dps = new QCheckBox(StormLang(QStringLiteral("Динамическое разрешение (DPS)"), QStringLiteral("Dynamic Resolution Scaling (DPS)")), tab);
    m_chk_dps->setChecked(Settings::values.dynamic_performance_scaler.GetValue());
    m_chk_dps->setProperty("ovRole", QStringLiteral("chkGreen"));
    connect(m_chk_dps, &QCheckBox::toggled, this, &PerformanceOverlay::OnDpsToggled);
    row_toggles->addWidget(m_chk_dps);

    m_chk_lsfg = new QCheckBox(StormLang(QStringLiteral("Генерация кадров LSFG"), QStringLiteral("Frame Generation (LSFG)")), tab);
    m_chk_lsfg->setChecked(Settings::values.frame_gen.GetValue());
    m_chk_lsfg->setProperty("ovRole", QStringLiteral("chkAmber"));
    connect(m_chk_lsfg, &QCheckBox::toggled, this, &PerformanceOverlay::OnLsfgToggled);
    row_toggles->addWidget(m_chk_lsfg);

    m_chk_hdr10 = new QCheckBox(tr("Auto-HDR10"), tab);
    m_chk_hdr10->setChecked(Settings::values.enable_hdr10.GetValue());
    m_chk_hdr10->setProperty("ovRole", QStringLiteral("chkPink"));
    connect(m_chk_hdr10, &QCheckBox::toggled, this, &PerformanceOverlay::OnHdr10Toggled);
    row_toggles->addWidget(m_chk_hdr10);
    layout->addLayout(row_toggles);

    // 5. GPU Accuracy & 1-Click Artifact Auto-Healer
    auto* gpu_acc_box = new QHBoxLayout();
    auto* gpu_acc_lbl = new QLabel(StormLang(QStringLiteral("Точность графики:"), QStringLiteral("Graphics Accuracy:")), tab);
    gpu_acc_lbl->setProperty("ovRole", QStringLiteral("fieldLabel"));
    gpu_acc_box->addWidget(gpu_acc_lbl);

    m_btn_gpu_acc = new QPushButton(StormLang(QStringLiteral("Точность графики: Высокая"), QStringLiteral("Graphics Accuracy: High")), tab);
    connect(m_btn_gpu_acc, &QPushButton::clicked, this, &PerformanceOverlay::OnToggleGpuAccuracy);
    gpu_acc_box->addWidget(m_btn_gpu_acc, 1);

    m_btn_heal_gpu = new QPushButton(tr("Auto-heal artifacts"), tab);
    m_btn_heal_gpu->setProperty("ovRole", QStringLiteral("healGpuBtn"));
    m_btn_heal_gpu->setToolTip(StormLang(QStringLiteral("Мгновенно устраняет полосы, засветы и битые текстуры (GPU High + Safe DMA + Accurate Barriers + Reactive Flushing)"), QStringLiteral("Instantly repairs striping, bloom glow, and broken textures (GPU High + Safe DMA + Accurate Barriers + Reactive Flushing)")));
    connect(m_btn_heal_gpu, &QPushButton::clicked, this, &PerformanceOverlay::OnAutoHealGraphicsArtifacts);
    gpu_acc_box->addWidget(m_btn_heal_gpu, 1);
    layout->addLayout(gpu_acc_box);

    layout->addStretch(1);
}

void PerformanceOverlay::SetMode(OverlayMode mode) {
    m_mode = mode;
    m_is_expanded = (m_mode != OverlayMode::Compact);

    if (m_mode == OverlayMode::Sidebar) {
        if (m_sidebar_widget) {
            m_stack->setCurrentWidget(m_sidebar_widget);
        }
        const int h = std::clamp(m_mainWindow ? m_mainWindow->height() - 40 : 640, 520, 920);
        setFixedSize(350, h);
        if (m_mainWindow) {
            const auto m_pos = m_mainWindow->pos();
            move(m_pos.x() + m_mainWindow->width() - 365, m_pos.y() + 30);
        }
        RefreshSidebarState();
    } else if (m_mode == OverlayMode::Expanded) {
        m_stack->setCurrentWidget(m_expanded_widget);
        setFixedSize(670, 500);
        RefreshCheats();
        RefreshSaveSlots();
        RefreshAmiiboList();
        RefreshCfwInfo();
    } else {
        m_stack->setCurrentWidget(m_compact_widget);
        setFixedSize(280, 185);
    }
    update();
}

void PerformanceOverlay::ToggleSidebar() {
    if (isVisible() && m_mode == OverlayMode::Sidebar) {
        SetMode(OverlayMode::Compact);
    } else {
        SetMode(OverlayMode::Sidebar);
        show();
        raise();
        activateWindow();
    }
}

void PerformanceOverlay::SetExpanded(bool expanded) {
    SetMode(expanded ? OverlayMode::Expanded : OverlayMode::Compact);
}

void PerformanceOverlay::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape || event->key() == Qt::Key_F10 || event->key() == Qt::Key_F9) {
        if (m_mode == OverlayMode::Sidebar) {
            SetMode(OverlayMode::Compact);
            event->accept();
            return;
        }
    }
    QWidget::keyPressEvent(event);
}

void PerformanceOverlay::OnToggleExpand() {
    SetExpanded(!m_is_expanded);
}

void PerformanceOverlay::resetPosition(const QPoint& _) {
    auto pos = m_mainWindow->pos();
    move(pos.x() + m_offset.x(), pos.y() + m_offset.y());
}

void PerformanceOverlay::updateStats(const Core::PerfStatsResults& results,
                                     const VideoCore::ShaderNotify& shaders) {
    if (!isVisible()) return;

    auto fps = results.average_game_fps;
    if (!std::isnan(fps)) {
        static constexpr double FPS_SAMPLE_THRESHOLD = 3.0;

        QString fpsText = tr("%1 fps").arg(std::round(fps), 0, 'f', 0);
        m_compact_fps->setText(fpsText);
        if (m_lbl_fps) m_lbl_fps->setText(fpsText);

        if (fps > FPS_SAMPLE_THRESHOLD) {
            m_fpsSamples.push_back(fps);
        }

        if (m_fpsSamples.size() > NUM_FPS_SAMPLES) {
            m_fpsSamples.pop_front();
        }

        if (m_fpsSamples.size() >= 2) {
            const int back_search = static_cast<int>(std::min(size_t(10), m_fpsSamples.size() - 1));
            double sum = std::accumulate(m_fpsSamples.end() - back_search, m_fpsSamples.end(), 0.0);
            double avg = sum / back_search;

            if (m_lbl_fps_avg) m_lbl_fps_avg->setText(tr("Avg: %1").arg(avg, 0, 'f', 0));
        }

        if (!m_fpsSamples.empty()) {
            auto [min_it, max_it] = std::minmax_element(m_fpsSamples.begin(), m_fpsSamples.end());
            double min_fps = *min_it;
            double max_fps = *max_it;

            if (m_lbl_fps_min) m_lbl_fps_min->setText(tr("Min: %1").arg(min_fps, 0, 'f', 0));
            if (m_lbl_fps_max) m_lbl_fps_max->setText(tr("Max: %1").arg(max_fps, 0, 'f', 0));

            if (m_lbl_fps_1low) {
                std::vector<double> sorted_fps(m_fpsSamples.begin(), m_fpsSamples.end());
                std::sort(sorted_fps.begin(), sorted_fps.end());
                const size_t low_count = std::max<size_t>(1, sorted_fps.size() / 10);
                double low_sum = 0.0;
                for (size_t i = 0; i < low_count; ++i) {
                    low_sum += sorted_fps[i];
                }
                m_lbl_fps_1low->setText(tr("1% Low: %1").arg(low_sum / static_cast<double>(low_count), 0, 'f', 0));
            }

            m_compact_fpsGraph->setSamples(m_fpsSamples, max_fps);
            if (m_fpsGraph) m_fpsGraph->setSamples(m_fpsSamples, max_fps);
        }
    }

    auto ft = results.frametime;
    if (!std::isnan(ft)) {
        static constexpr double FT_SAMPLE_THRESHOLD = 500.0;

        double ft_ms = results.frametime * 1000.0;
        QString ftText = StormLang(QStringLiteral("%1 мс"), QStringLiteral("%1 ms")).arg(ft_ms, 0, 'f', 2);
        m_compact_ft->setText(ftText);
        if (m_lbl_ft) m_lbl_ft->setText(ftText);

        if (ft_ms <= FT_SAMPLE_THRESHOLD)
            m_frametimeSamples.push_back(ft_ms);

        if (m_frametimeSamples.size() > NUM_FRAMETIME_SAMPLES)
            m_frametimeSamples.pop_front();

        if (!m_frametimeSamples.empty()) {
            auto [min_it, max_it] =
                std::minmax_element(m_frametimeSamples.begin(), m_frametimeSamples.end());
            if (m_lbl_ft_min) m_lbl_ft_min->setText(tr("Min: %1").arg(*min_it, 0, 'f', 1));
            if (m_lbl_ft_max) m_lbl_ft_max->setText(tr("Max: %1").arg(*max_it, 0, 'f', 1));
        }

        if (m_frametimeSamples.size() >= 2) {
            const int back_search = static_cast<int>(std::min(size_t(10), m_frametimeSamples.size() - 1));
            double sum = std::accumulate(m_frametimeSamples.end() - back_search,
                                         m_frametimeSamples.end(), 0.0);
            double avg = sum / back_search;

            if (m_lbl_ft_avg) m_lbl_ft_avg->setText(tr("Avg: %1").arg(avg, 0, 'f', 1));
        }
    }

    // Dynamic Performance Scaler status (live adaptive scale factor)
    if (Settings::values.dynamic_performance_scaler.GetValue()) {
        const float scale = Core::DynamicPerformanceScaler::GetEffectiveScaleFactor();
        QString dpsText = tr("DPS: %1x").arg(scale, 0, 'f', 2);
        m_compact_dps->setText(dpsText);
        m_compact_dps->setVisible(true);
        if (m_lbl_dps) m_lbl_dps->setText(dpsText);
    } else {
        m_compact_dps->setVisible(false);
        if (m_lbl_dps) m_lbl_dps->setText(StormLang(QStringLiteral("Динамическое разрешение: Выкл"), QStringLiteral("DPS: Off")));
    }

    // Resolution scale info
    if (m_lbl_res) {
        const auto& ri = Settings::values.resolution_info;
        const float res_scale = static_cast<float>(ri.up_scale) / static_cast<float>(1U << ri.down_shift);
        m_lbl_res->setText(StormLang(QStringLiteral("Масштаб: %1x"), QStringLiteral("Scale: %1x")).arg(res_scale, 0, 'f', 1));
    }

    if (m_lbl_lsfg) {
        if (Settings::values.frame_gen.GetValue()) {
            m_lbl_lsfg->setText(tr("LSFG: %1x").arg(Settings::values.frame_gen_multiplier.GetValue()));
        } else {
            m_lbl_lsfg->setText(StormLang(QStringLiteral("Генерация кадров: Выкл"), QStringLiteral("LSFG: Off")));
        }
    }

    if (m_lbl_shaders) {
        const int building = const_cast<VideoCore::ShaderNotify&>(shaders).ShadersBuilding();
        const u64 jit_opt = Core::ARM::StormTier2Compiler::GetRewrittenCount() +
                            Core::ARM::StormTier2Compiler::GetSuperblockOptCount();
        if (building > 0) {
            m_lbl_shaders->setText(StormLang(QStringLiteral("Шейдеры: +%1 | STORM COMPILER: %2"), QStringLiteral("Shaders: +%1 | STORM COMPILER: %2")).arg(building).arg(jit_opt));
        } else {
            m_lbl_shaders->setText(StormLang(QStringLiteral("Шейдеры: OK | STORM COMPILER: %1"), QStringLiteral("Shaders: OK | STORM COMPILER: %1")).arg(jit_opt));
        }
    }

    if (m_lbl_bottleneck) {
        const auto bn = Core::PerfBottleneck::Instance().TakeIntervalSnapshot();
        const u64 tid = (QtCommon::system && QtCommon::system->IsPoweredOn())
                            ? QtCommon::system->GetApplicationProcessProgramID()
                            : 0ULL;
        const auto engine = Core::DetectEngineForTitle(tid, {});
        const QString engine_tag = QString::fromLatin1(Core::EngineLabel(engine));
        const QString kind_tag = QString::fromLatin1(Core::PerfBottleneck::KindCode(bn.kind));
        QString text = StormLang(
            QStringLiteral("[%1] %2 | CPU %3мс | RBK %4мс | SHD %5мс")
                .arg(kind_tag, engine_tag)
                .arg(static_cast<double>(bn.cpu_us) / 1000.0, 0, 'f', 1)
                .arg(static_cast<double>(bn.readback_us) / 1000.0, 0, 'f', 1)
                .arg(static_cast<double>(bn.shader_compile_us) / 1000.0, 0, 'f', 1),
            QStringLiteral("[%1] %2 | CPU %3ms | RBK %4ms | SHD %5ms")
                .arg(kind_tag, engine_tag)
                .arg(static_cast<double>(bn.cpu_us) / 1000.0, 0, 'f', 1)
                .arg(static_cast<double>(bn.readback_us) / 1000.0, 0, 'f', 1)
                .arg(static_cast<double>(bn.shader_compile_us) / 1000.0, 0, 'f', 1));
        if (bn.vram_budget_mb > 0) {
            text += QStringLiteral(" | VRAM %1/%2 MB").arg(bn.vram_used_mb).arg(bn.vram_budget_mb);
        }
        m_lbl_bottleneck->setText(text);
    }

#ifdef _WIN32
    {
        double proc_gb = 0.0, used_gb = 0.0, total_gb = 0.0;
        PROCESS_MEMORY_COUNTERS pmc{};
        pmc.cb = sizeof(pmc);
        if (K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
            proc_gb = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0 * 1024.0);
        }
        MEMORYSTATUSEX mst{};
        mst.dwLength = sizeof(mst);
        if (GlobalMemoryStatusEx(&mst)) {
            total_gb = static_cast<double>(mst.ullTotalPhys) / (1024.0 * 1024.0 * 1024.0);
            used_gb = static_cast<double>(mst.ullTotalPhys - mst.ullAvailPhys) / (1024.0 * 1024.0 * 1024.0);
        }
        const QString ram_txt = StormLang(
            QStringLiteral("ОЗУ: %1 ГБ (%2/%3)").arg(QString::number(proc_gb, 'f', 2), QString::number(used_gb, 'f', 1), QString::number(total_gb, 'f', 1)),
            QStringLiteral("RAM: %1 GB (%2/%3)").arg(QString::number(proc_gb, 'f', 2), QString::number(used_gb, 'f', 1), QString::number(total_gb, 'f', 1)));
        if (m_compact_ram) m_compact_ram->setText(ram_txt);
        if (m_lbl_ram) m_lbl_ram->setText(ram_txt);
    }
#endif
}

void PerformanceOverlay::RefreshCheats() {
    if (!QtCommon::system || !QtCommon::system->IsPoweredOn()) return;
    const u64 title_id = QtCommon::system->GetApplicationProcessProgramID();
    if (title_id == 0) return;

    if (m_game_title_lbl) {
        m_game_title_lbl->setText(QStringLiteral("(ID: 0x%1)").arg(title_id, 16, 16, QLatin1Char('0')).toUpper());
    }

    m_cheats.clear();
    m_cheat_list->blockSignals(true);
    m_cheat_list->clear();

    const auto disabled = Settings::GetDisabledAddons(title_id);
    const bool has_explicit_enabled = std::any_of(disabled.begin(), disabled.end(), [](const std::string& s) {
        return s.rfind("__ENABLED__:", 0) == 0;
    });

    QStringList search_dirs;
    const QString load_dir = QString::fromStdString(Common::FS::PathToUTF8String(
        Common::FS::GetEdenPath(Common::FS::EdenPath::LoadDir)));
    search_dirs << QDir(load_dir).filePath(QStringLiteral("%1/cheats").arg(title_id, 16, 16, QLatin1Char('0')).toUpper());

    const QString sdmc_dir = QString::fromStdString(Common::FS::PathToUTF8String(
        Common::FS::GetEdenPath(Common::FS::EdenPath::SDMCDir)));
    search_dirs << QDir(sdmc_dir).filePath(QStringLiteral("atmosphere/contents/%1/cheats").arg(title_id, 16, 16, QLatin1Char('0')).toUpper());

    for (const auto& dir_path : search_dirs) {
        QDir dir(dir_path);
        if (!dir.exists()) continue;

        const auto files = dir.entryInfoList(QStringList{QStringLiteral("*.txt")}, QDir::Files);
        for (const auto& fi : files) {
            QFile file(fi.absoluteFilePath());
            if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) continue;

            QTextStream stream(&file);
            QString cur_name;
            QString cur_code;

            while (!stream.atEnd()) {
                QString line = stream.readLine().trimmed();
                if (line.isEmpty() || line.startsWith(QStringLiteral("#")) || line.startsWith(QStringLiteral("//")) || line.startsWith(QStringLiteral(";"))) continue;

                if (line.startsWith(QStringLiteral("[")) && line.contains(QStringLiteral("]"))) {
                    if (!cur_name.isEmpty() && !cur_code.isEmpty()) {
                        bool enabled = has_explicit_enabled
                            ? (std::find(disabled.begin(), disabled.end(), "__ENABLED__:" + cur_name.toStdString()) != disabled.end())
                            : false;
                        m_cheats.push_back({cur_name, cur_code.trimmed(), enabled});
                    }
                    int close_idx = line.indexOf(QLatin1Char(']'));
                    cur_name = line.mid(1, close_idx - 1).trimmed();
                    cur_code.clear();
                } else {
                    cur_code += line + QStringLiteral("\n");
                }
            }
            if (!cur_name.isEmpty() && !cur_code.isEmpty()) {
                bool enabled = has_explicit_enabled
                    ? (std::find(disabled.begin(), disabled.end(), "__ENABLED__:" + cur_name.toStdString()) != disabled.end())
                    : false;
                m_cheats.push_back({cur_name, cur_code.trimmed(), enabled});
            }
        }
    }

    int active_count = 0;
    for (const auto& c : m_cheats) {
        auto* item = new QListWidgetItem(c.name, m_cheat_list);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(c.enabled ? Qt::Checked : Qt::Unchecked);
        if (c.enabled) active_count++;
    }

    m_cheat_list->blockSignals(false);

    if (m_cheats.empty()) {
        m_cheat_status->setText(StormLang(QStringLiteral("Для данной игры читы не найдены в load/ или SDMC."), QStringLiteral("No cheats found in load/ or SDMC for this game.")));
        StormDesign::ApplyDynamicProperty(m_cheat_status, "ovTone", QStringLiteral("empty"));
    } else {
        m_cheat_status->setText(StormLang(QStringLiteral("Активно читов: %1 из %2 (Применяются на лету)"), QStringLiteral("Active cheats: %1 of %2 (Live applied)")).arg(active_count).arg(m_cheats.size()));
        StormDesign::ApplyDynamicProperty(m_cheat_status, "ovTone", QStringLiteral("active"));
    }
}

void PerformanceOverlay::OnCheatToggled(int row) {
    if (row < 0 || row >= static_cast<int>(m_cheats.size())) return;
    auto* item = m_cheat_list->item(row);
    if (!item) return;

    m_cheats[row].enabled = (item->checkState() == Qt::Checked);

    if (!QtCommon::system || !QtCommon::system->IsPoweredOn()) return;
    const u64 title_id = QtCommon::system->GetApplicationProcessProgramID();
    if (title_id == 0) return;

    std::scoped_lock disabled_lock{Settings::disabled_addons_mutex};
    auto& disabled = Settings::values.disabled_addons[title_id];
    std::vector<std::string> new_disabled;
    for (const auto& entry : disabled) {
        if (entry.rfind("__ENABLED__:", 0) != 0) {
            bool is_this_cheat = std::any_of(m_cheats.begin(), m_cheats.end(), [&](const CheatEntryUI& c) {
                return c.name.toStdString() == entry;
            });
            if (!is_this_cheat) new_disabled.push_back(entry);
        }
    }

    Core::Memory::CheatList active_cheat_list;
    const Core::Memory::TextCheatParser parser{true};
    int active_count = 0;

    for (const auto& c : m_cheats) {
        if (!c.enabled) {
            new_disabled.push_back(c.name.toStdString());
        } else {
            active_count++;
            new_disabled.push_back("__ENABLED__:" + c.name.toStdString());
            std::string formatted = fmt::format("[{}]\n{}\n", c.name.toStdString(), c.code.toStdString());
            active_cheat_list.Append(parser.Parse(formatted));
        }
    }

    disabled = std::move(new_disabled);

    // Dynamically apply to running game!
    QtCommon::system->ReloadCheatList(std::move(active_cheat_list));
    m_cheat_status->setText(StormLang(QStringLiteral("Читы обновлены на лету! Активно: %1 из %2"), QStringLiteral("Cheats updated live! Active: %1 of %2")).arg(active_count).arg(m_cheats.size()));
    StormDesign::ApplyDynamicProperty(m_cheat_status, "ovTone", QStringLiteral("updated"));
}

void PerformanceOverlay::OnReloadCheats() {
    RefreshCheats();
}

void PerformanceOverlay::RefreshSaveSlots() {
    if (!QtCommon::system || !QtCommon::system->IsPoweredOn()) return;
    const u64 title_id = QtCommon::system->GetApplicationProcessProgramID();
    if (title_id == 0) return;

    for (int slot = 1; slot <= 5; ++slot) {
        const auto path = Core::GetSaveStatePath(title_id, slot);
        Core::SaveStateHeader header{};
        const bool exists = Core::GetSaveStateInfo(path, header);

        auto& ui_slot = m_slots[slot - 1];
        if (exists && header.timestamp > 0) {
            const QDateTime dt = QDateTime::fromSecsSinceEpoch(header.timestamp);
            const double mb = static_cast<double>(header.dram_compressed_size) / (1024.0 * 1024.0);
            ui_slot.label->setText(StormLang(QStringLiteral("Слот %1: %2 (%3 МБ)"), QStringLiteral("Slot %1: %2 (%3 MB)")).arg(slot).arg(dt.toString(QStringLiteral("dd.MM.yyyy HH:mm"))).arg(mb, 0, 'f', 1));
            StormDesign::ApplyDynamicProperty(ui_slot.label, "ovTone", QStringLiteral("occupied"));
            ui_slot.btn_load->setEnabled(true);
        } else {
            ui_slot.label->setText(StormLang(QStringLiteral("Слот %1: [Пусто]"), QStringLiteral("Slot %1: [Empty]")).arg(slot));
            StormDesign::ApplyDynamicProperty(ui_slot.label, "ovTone", QStringLiteral("empty"));
            ui_slot.btn_load->setEnabled(false);
        }
    }
}

void PerformanceOverlay::OnSaveSlot(int slot) {
    if (m_mainWindow) {
        m_mainWindow->OnSaveStateSlot(slot);
        RefreshSaveSlots();
        return;
    }
    if (!QtCommon::system || !QtCommon::system->IsPoweredOn()) return;
    const u64 title_id = QtCommon::system->GetApplicationProcessProgramID();
    if (title_id == 0) return;

    const auto path = Core::GetSaveStatePath(title_id, slot);
    auto res = Core::CreateSaveState(*QtCommon::system, path);

    if (res == Core::SaveStateResult::Success) {
        m_save_status->setText(tr("Game state saved to Slot %1!").arg(slot));
        StormDesign::ApplyDynamicProperty(m_save_status, "ovTone", QStringLiteral("ok"));
        RefreshSaveSlots();
    } else {
        m_save_status->setText(tr("Failed to save to Slot %1.").arg(slot));
        StormDesign::ApplyDynamicProperty(m_save_status, "ovTone", QStringLiteral("error"));
    }
}

void PerformanceOverlay::OnLoadSlot(int slot) {
    if (m_mainWindow) {
        m_mainWindow->OnLoadStateSlot(slot);
        return;
    }
    if (!QtCommon::system || !QtCommon::system->IsPoweredOn()) return;
    const u64 title_id = QtCommon::system->GetApplicationProcessProgramID();
    if (title_id == 0) return;

    const auto path = Core::GetSaveStatePath(title_id, slot);
    auto res = Core::LoadSaveState(*QtCommon::system, path);

    if (res == Core::SaveStateResult::Success) {
        m_save_status->setText(tr("Game state loaded from Slot %1!").arg(slot));
        StormDesign::ApplyDynamicProperty(m_save_status, "ovTone", QStringLiteral("ok"));
    } else {
        m_save_status->setText(tr("Failed to load Slot %1.").arg(slot));
        StormDesign::ApplyDynamicProperty(m_save_status, "ovTone", QStringLiteral("error"));
    }
}

void PerformanceOverlay::RefreshAmiiboList() {
    m_amiibo_combo->clear();
    const QString amiibo_dir = QString::fromStdString(Common::FS::PathToUTF8String(
        Common::FS::GetEdenPath(Common::FS::EdenPath::AmiiboDir)));

    QDir dir(amiibo_dir);
    if (dir.exists()) {
        const auto files = dir.entryInfoList(QStringList{QStringLiteral("*.bin")}, QDir::Files, QDir::Name);
        for (const auto& fi : files) {
            m_amiibo_combo->addItem(fi.baseName(), fi.absoluteFilePath());
        }
    }

    if (m_mainWindow && m_mainWindow->IsAmiiboActive()) {
        m_amiibo_status->setText(tr("Virtual Amiibo active in game"));
        StormDesign::ApplyDynamicProperty(m_amiibo_status, "ovTone", QStringLiteral("active"));
    } else {
        m_amiibo_status->setText(StormLang(QStringLiteral("Amiibo не подключен"), QStringLiteral("No Amiibo Loaded")));
        StormDesign::ApplyDynamicProperty(m_amiibo_status, "ovTone", QStringLiteral("idle"));
    }
}

void PerformanceOverlay::OnInjectAmiibo() {
    if (m_amiibo_combo->currentIndex() < 0) return;
    const QString path = m_amiibo_combo->currentData().toString();
    if (path.isEmpty() || !QFile::exists(path)) return;

    if (m_mainWindow) {
        m_mainWindow->LoadAmiibo(path);
        RefreshAmiiboList();
    }
}

void PerformanceOverlay::OnEjectAmiibo() {
    if (m_mainWindow) {
        m_mainWindow->EjectAmiibo();
        RefreshAmiiboList();
    }
}

void PerformanceOverlay::OnBrowseAmiibo() {
    const QString path = QFileDialog::getOpenFileName(this, StormLang(QStringLiteral("Выберите файл Amiibo"), QStringLiteral("Select Amiibo File")), {}, StormLang(QStringLiteral("Файлы Amiibo (*.bin);;Все файлы (*.*)"), QStringLiteral("Amiibo Files (*.bin);;All Files (*.*)")));
    if (path.isEmpty()) return;

    m_amiibo_combo->addItem(QFileInfo(path).baseName(), path);
    m_amiibo_combo->setCurrentIndex(m_amiibo_combo->count() - 1);
    OnInjectAmiibo();
}

void PerformanceOverlay::RefreshCfwInfo() {
    const bool is_docked = Settings::values.use_docked_mode.GetValue() == Settings::ConsoleMode::Docked;
    m_docked_status->setText(is_docked ? StormLang(QStringLiteral("Режим Switch: ТВ (Docked)"), QStringLiteral("Switch Mode: Docked")) : StormLang(QStringLiteral("Режим Switch: Портативный (Handheld)"), QStringLiteral("Switch Mode: Handheld")));
    StormDesign::ApplyDynamicProperty(m_docked_status, "ovTone",
                                      is_docked ? QStringLiteral("docked") : QStringLiteral("handheld"));

    if (m_aspect_combo) {
        m_aspect_combo->blockSignals(true);
        const u32 cur_aspect = static_cast<u32>(Settings::values.aspect_ratio.GetValue());
        const int idx = m_aspect_combo->findData(cur_aspect);
        if (idx >= 0) {
            m_aspect_combo->setCurrentIndex(idx);
        }
        m_aspect_combo->blockSignals(false);
    }

    const bool has_speed_limit = Settings::values.use_speed_limit.GetValue();
    const u16 speed = Settings::values.speed_limit.GetValue();

    m_speed_limit_combo->blockSignals(true);
    if (!has_speed_limit) {
        m_speed_limit_combo->setCurrentIndex(3); // Unlocked
    } else if (speed == 50) {
        m_speed_limit_combo->setCurrentIndex(1); // 30 FPS
    } else if (speed == 200) {
        m_speed_limit_combo->setCurrentIndex(2); // 120 FPS
    } else {
        m_speed_limit_combo->setCurrentIndex(0); // 60 FPS
    }
    m_speed_limit_combo->blockSignals(false);

    if (m_chk_auto_aspect) {
        m_chk_auto_aspect->blockSignals(true);
        m_chk_auto_aspect->setChecked(Settings::values.auto_aspect_ratio_patch.GetValue());
        m_chk_auto_aspect->blockSignals(false);
    }
    if (m_chk_60fps_unlock) {
        m_chk_60fps_unlock->blockSignals(true);
        m_chk_60fps_unlock->setChecked(Settings::values.auto_60fps_unlock.GetValue());
        m_chk_60fps_unlock->blockSignals(false);
    }
    m_chk_dps->blockSignals(true);
    m_chk_dps->setChecked(Settings::values.dynamic_performance_scaler.GetValue());
    m_chk_dps->blockSignals(false);

    if (m_chk_lsfg) {
        m_chk_lsfg->blockSignals(true);
        m_chk_lsfg->setChecked(Settings::values.frame_gen.GetValue());
        m_chk_lsfg->blockSignals(false);
    }
    if (m_chk_hdr10) {
        m_chk_hdr10->blockSignals(true);
        m_chk_hdr10->setChecked(Settings::values.enable_hdr10.GetValue());
        m_chk_hdr10->blockSignals(false);
    }

    const auto gpu_acc = Settings::values.gpu_accuracy.GetValue();
    m_btn_gpu_acc->setText(gpu_acc == Settings::GpuAccuracy::High ? StormLang(QStringLiteral("Точность графики: Высокая"), QStringLiteral("Graphics Accuracy: High")) : StormLang(QStringLiteral("Точность графики: Обычная"), QStringLiteral("Graphics Accuracy: Normal")));
}

void PerformanceOverlay::OnToggleDocked() {
    if (m_mainWindow) {
        m_mainWindow->OnToggleDockedMode();
        RefreshCfwInfo();
    }
}

void PerformanceOverlay::OnAspectRatioChanged(int index) {
    if (!m_aspect_combo || index < 0) return;
    const u32 val = m_aspect_combo->itemData(index).toUInt();
    Settings::values.aspect_ratio.SetValue(static_cast<Settings::AspectRatio>(val));
    if (m_mainWindow) {
        m_mainWindow->OnDynamicSettingChangedFromUI();
    }
}

void PerformanceOverlay::OnSpeedLimitChanged(int index) {
    switch (index) {
    case 0: // 60 FPS (100%)
        Settings::values.use_speed_limit.SetValue(true);
        Settings::values.speed_limit.SetValue(100);
        break;
    case 1: // 30 FPS (50%)
        Settings::values.use_speed_limit.SetValue(true);
        Settings::values.speed_limit.SetValue(50);
        break;
    case 2: // 120 FPS (200%)
        Settings::values.use_speed_limit.SetValue(true);
        Settings::values.speed_limit.SetValue(200);
        break;
    case 3: // Unlocked
        Settings::values.use_speed_limit.SetValue(false);
        break;
    }
}

void PerformanceOverlay::OnDpsToggled(bool checked) {
    Settings::values.dynamic_performance_scaler.SetValue(checked);
}

void PerformanceOverlay::OnAutoAspectPatchToggled(bool checked) {
    Settings::values.auto_aspect_ratio_patch.SetValue(checked);
}

void PerformanceOverlay::OnAuto60FpsToggled(bool checked) {
    Settings::values.auto_60fps_unlock.SetValue(checked);
}

void PerformanceOverlay::OnLsfgToggled(bool checked) {
    Settings::values.frame_gen.SetValue(checked);
}

void PerformanceOverlay::OnHdr10Toggled(bool checked) {
    Settings::values.enable_hdr10.SetValue(checked);
}

void PerformanceOverlay::OnToggleGpuAccuracy() {
    if (m_mainWindow) {
        m_mainWindow->OnToggleGpuAccuracy();
        RefreshCfwInfo();
    }
}

void PerformanceOverlay::OnAutoHealGraphicsArtifacts() {
    if (m_mainWindow) {
        m_mainWindow->OnHealGraphicsArtifacts();
        RefreshCfwInfo();
        if (m_btn_heal_gpu) {
            m_btn_heal_gpu->setText(tr("Artifacts fixed!"));
        }
    }
}

void PerformanceOverlay::paintEvent(QPaintEvent* event) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    // Cyber translucent background with neon cyan border
    const auto pal = StormTheme::GetThemePalette();
    const QColor bg_c(pal.bg), bd_c(pal.accent);
    painter.setBrush(QColor(bg_c.red(), bg_c.green(), bg_c.blue(), 240));
    painter.setPen(QPen(QColor(bd_c.red(), bd_c.green(), bd_c.blue(), 140), 1.5));
    painter.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 10.0, 10.0);
}

void PerformanceOverlay::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        m_drag_start_pos = event->pos();
    }
}

void PerformanceOverlay::mouseMoveEvent(QMouseEvent* event) {
    if (event->buttons() & Qt::LeftButton) {
        QPoint new_global_pos = event->globalPosition().toPoint() - m_drag_start_pos;
        m_offset = new_global_pos - m_mainWindow->pos();
        move(new_global_pos);
    }
}

void PerformanceOverlay::closeEvent(QCloseEvent* event) {
    emit closed();
}


// =========================================================================
// In-Game Quick Settings Sidebar (F10)
// =========================================================================

void PerformanceOverlay::SetupSidebarUI() {
    m_sidebar_widget = new QWidget(this);
    m_sidebar_widget->setFixedWidth(350);
    auto* layout = new QVBoxLayout(m_sidebar_widget);
    layout->setContentsMargins(12, 10, 12, 10);
    layout->setSpacing(6);

    // Header bar
    auto* header = new QHBoxLayout();
    header->setSpacing(8);

    auto* title_lbl = new QLabel(StormLang(QStringLiteral("БЫСТРЫЕ НАСТРОЙКИ"), QStringLiteral("QUICK SETTINGS")), m_sidebar_widget);
    title_lbl->setProperty("ovRole", QStringLiteral("sidebarTitle"));
    header->addWidget(title_lbl);

    header->addStretch(1);

    auto* btn_to_hud = new QPushButton(StormLang(QStringLiteral("В HUD"), QStringLiteral("To HUD")), m_sidebar_widget);
    btn_to_hud->setProperty("ovRole", QStringLiteral("sidebarToHud"));
    btn_to_hud->setCursor(Qt::PointingHandCursor);
    connect(btn_to_hud, &QPushButton::clicked, this, [this]() {
        SetMode(OverlayMode::Compact);
    });
    header->addWidget(btn_to_hud);

    auto* btn_close = new QPushButton(m_sidebar_widget);
    btn_close->setProperty("ovRole", QStringLiteral("sidebarClose"));
    btn_close->setIcon(MakeVectorCloseIcon(16));
    btn_close->setFixedSize(22, 22);
    btn_close->setCursor(Qt::PointingHandCursor);
    connect(btn_close, &QPushButton::clicked, this, [this]() {
        SetMode(OverlayMode::Compact);
    });
    header->addWidget(btn_close);

    layout->addLayout(header);

    m_sidebar_game_title = new QLabel(StormLang(QStringLiteral("Сессия эмулятора"), QStringLiteral("Emulation Session")), m_sidebar_widget);
    m_sidebar_game_title->setProperty("ovRole", QStringLiteral("sidebarSubtitle"));
    layout->addWidget(m_sidebar_game_title);

    // Scroll Area for the Bento Blocks
    auto* scroll = new QScrollArea(m_sidebar_widget);
    scroll->setObjectName(QStringLiteral("SidebarScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);

    auto* scroll_contents = new QWidget(scroll);
    scroll_contents->setObjectName(QStringLiteral("SidebarScrollContents"));
    auto* blocks_layout = new QVBoxLayout(scroll_contents);
    blocks_layout->setContentsMargins(0, 4, 4, 4);
    blocks_layout->setSpacing(10);

    // -------------------------------------------------------------
    // Bento Block 1: Сохранения (SESS)
    // -------------------------------------------------------------
    auto* group_sess = new QGroupBox(StormLang(QStringLiteral("Быстрые сохранения (SESS)"), QStringLiteral("Quick Saves (SESS)")), scroll_contents);
    group_sess->setProperty("ovRole", QStringLiteral("bento"));
    auto* sess_layout = new QVBoxLayout(group_sess);
    sess_layout->setSpacing(6);
    sess_layout->setContentsMargins(6, 8, 6, 6);

    auto* slot_row = new QHBoxLayout();
    auto* slot_lbl = new QLabel(StormLang(QStringLiteral("Слот:"), QStringLiteral("Slot:")), group_sess);
    slot_lbl->setProperty("ovRole", QStringLiteral("sidebarField"));
    slot_row->addWidget(slot_lbl);

    m_sidebar_slot_combo = new QComboBox(group_sess);
    m_sidebar_slot_combo->setCursor(Qt::PointingHandCursor);
    for (int i = 1; i <= 10; ++i) {
        m_sidebar_slot_combo->addItem(StormLang(QStringLiteral("Слот %1").arg(i), QStringLiteral("Slot %1").arg(i)), i);
    }
    slot_row->addWidget(m_sidebar_slot_combo, 1);
    sess_layout->addLayout(slot_row);

    auto* sess_btns_row = new QHBoxLayout();
    sess_btns_row->setSpacing(6);
    m_btn_sidebar_save = new QPushButton(StormLang(QStringLiteral("Сохранить (F5)"), QStringLiteral("Quick Save (F5)")), group_sess);
    m_btn_sidebar_save->setCursor(Qt::PointingHandCursor);
    connect(m_btn_sidebar_save, &QPushButton::clicked, this, &PerformanceOverlay::OnSidebarSaveClicked);
    sess_btns_row->addWidget(m_btn_sidebar_save);

    m_btn_sidebar_load = new QPushButton(StormLang(QStringLiteral("Загрузить (F7)"), QStringLiteral("Quick Load (F7)")), group_sess);
    m_btn_sidebar_load->setCursor(Qt::PointingHandCursor);
    connect(m_btn_sidebar_load, &QPushButton::clicked, this, &PerformanceOverlay::OnSidebarLoadClicked);
    sess_btns_row->addWidget(m_btn_sidebar_load);
    sess_layout->addLayout(sess_btns_row);

    m_btn_sidebar_manager = new QPushButton(StormLang(QStringLiteral("Менеджер сохранений..."), QStringLiteral("Save State Manager...")), group_sess);
    m_btn_sidebar_manager->setCursor(Qt::PointingHandCursor);
    connect(m_btn_sidebar_manager, &QPushButton::clicked, this, &PerformanceOverlay::OnSidebarSaveManagerClicked);
    sess_layout->addWidget(m_btn_sidebar_manager);

    m_sidebar_save_status = new QLabel(StormLang(QStringLiteral("Слоты 1..10 готовы"), QStringLiteral("Slots 1..10 ready")), group_sess);
    m_sidebar_save_status->setProperty("ovRole", QStringLiteral("sidebarHint"));
    sess_layout->addWidget(m_sidebar_save_status);

    blocks_layout->addWidget(group_sess);

    // -------------------------------------------------------------
    // Bento Block 2: Быстрые настройки (Графика и Производительность)
    // -------------------------------------------------------------
    auto* group_settings = new QGroupBox(StormLang(QStringLiteral("Быстрые настройки"), QStringLiteral("Quick Settings")), scroll_contents);
    group_settings->setProperty("ovRole", QStringLiteral("bento"));
    auto* set_layout = new QVBoxLayout(group_settings);
    set_layout->setSpacing(6);
    set_layout->setContentsMargins(6, 8, 6, 6);

    // Resolution Scale
    auto* res_row = new QHBoxLayout();
    auto* res_lbl = new QLabel(StormLang(QStringLiteral("Разрешение:"), QStringLiteral("Resolution:")), group_settings);
    res_lbl->setProperty("ovRole", QStringLiteral("sidebarField"));
    res_row->addWidget(res_lbl);

    m_sidebar_resolution_combo = new QComboBox(group_settings);
    m_sidebar_resolution_combo->setCursor(Qt::PointingHandCursor);
    m_sidebar_resolution_combo->addItem(QStringLiteral("0.5x (360p/540p)"), static_cast<int>(Settings::ResolutionSetup::Res1_2X));
    m_sidebar_resolution_combo->addItem(QStringLiteral("0.75x (540p/810p)"), static_cast<int>(Settings::ResolutionSetup::Res3_4X));
    m_sidebar_resolution_combo->addItem(QStringLiteral("1x (720p/1080p)"), static_cast<int>(Settings::ResolutionSetup::Res1X));
    m_sidebar_resolution_combo->addItem(QStringLiteral("1.5x (1080p/1620p)"), static_cast<int>(Settings::ResolutionSetup::Res3_2X));
    m_sidebar_resolution_combo->addItem(QStringLiteral("2x (1440p/2160p)"), static_cast<int>(Settings::ResolutionSetup::Res2X));
    const auto cur_res = Settings::values.resolution_setup.GetValue();
    const int cur_res_idx = m_sidebar_resolution_combo->findData(static_cast<int>(cur_res));
    if (cur_res_idx >= 0) {
        m_sidebar_resolution_combo->setCurrentIndex(cur_res_idx);
    }
    connect(m_sidebar_resolution_combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &PerformanceOverlay::OnSidebarResolutionChanged);
    res_row->addWidget(m_sidebar_resolution_combo, 1);
    set_layout->addLayout(res_row);

    // Scaling Filter
    auto* scale_row = new QHBoxLayout();
    auto* scale_lbl = new QLabel(StormLang(QStringLiteral("Фильтр:"), QStringLiteral("Filter:")), group_settings);
    scale_lbl->setProperty("ovRole", QStringLiteral("sidebarField"));
    scale_row->addWidget(scale_lbl);

    m_sidebar_scaling_combo = new QComboBox(group_settings);
    m_sidebar_scaling_combo->setCursor(Qt::PointingHandCursor);
    m_sidebar_scaling_combo->addItem(
        StormLang(QStringLiteral("Nearest (Ближайший)"), QStringLiteral("Nearest")),
        static_cast<int>(Settings::ScalingFilter::NearestNeighbor));
    m_sidebar_scaling_combo->addItem(
        StormLang(QStringLiteral("Bilinear (Билинейный)"), QStringLiteral("Bilinear")),
        static_cast<int>(Settings::ScalingFilter::Bilinear));
    m_sidebar_scaling_combo->addItem(
        StormLang(QStringLiteral("Bicubic (Бикубический)"), QStringLiteral("Bicubic")),
        static_cast<int>(Settings::ScalingFilter::Bicubic));
    m_sidebar_scaling_combo->addItem(
        StormLang(QStringLiteral("Gaussian (Гауссов)"), QStringLiteral("Gaussian")),
        static_cast<int>(Settings::ScalingFilter::Gaussian));
    m_sidebar_scaling_combo->addItem(QStringLiteral("ScaleForce"), static_cast<int>(Settings::ScalingFilter::ScaleForce));
    m_sidebar_scaling_combo->addItem(QStringLiteral("AMD FSR"), static_cast<int>(Settings::ScalingFilter::Fsr));
    m_sidebar_scaling_combo->addItem(QStringLiteral("AMD FSR 3"), static_cast<int>(Settings::ScalingFilter::Fsr3));
    m_sidebar_scaling_combo->addItem(QStringLiteral("AMD FSR 3.1"), static_cast<int>(Settings::ScalingFilter::Fsr31));
    const auto cur_filter = Settings::values.scaling_filter.GetValue();
    const int cur_filter_idx = m_sidebar_scaling_combo->findData(static_cast<int>(cur_filter));
    if (cur_filter_idx >= 0) {
        m_sidebar_scaling_combo->setCurrentIndex(cur_filter_idx);
    }
    connect(m_sidebar_scaling_combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &PerformanceOverlay::OnSidebarScalingChanged);
    scale_row->addWidget(m_sidebar_scaling_combo, 1);
    set_layout->addLayout(scale_row);

    // Speed Limit & VSync row
    auto* perf_btns_row = new QHBoxLayout();
    perf_btns_row->setSpacing(6);

    m_btn_sidebar_speed_limit = new QPushButton(StormLang(QStringLiteral("Лимит: 100%"), QStringLiteral("Limit: 100%")), group_settings);
    m_btn_sidebar_speed_limit->setCursor(Qt::PointingHandCursor);
    connect(m_btn_sidebar_speed_limit, &QPushButton::clicked, this, &PerformanceOverlay::OnSidebarSpeedLimitToggled);
    perf_btns_row->addWidget(m_btn_sidebar_speed_limit);

    m_btn_sidebar_vsync = new QPushButton(StormLang(QStringLiteral("VSync: Вкл"), QStringLiteral("VSync: On")), group_settings);
    m_btn_sidebar_vsync->setCursor(Qt::PointingHandCursor);
    connect(m_btn_sidebar_vsync, &QPushButton::clicked, this, &PerformanceOverlay::OnSidebarVsyncToggled);
    perf_btns_row->addWidget(m_btn_sidebar_vsync);
    set_layout->addLayout(perf_btns_row);

    // Docked mode
    m_btn_sidebar_docked = new QPushButton(StormLang(QStringLiteral("Режим: В доке"), QStringLiteral("Mode: Docked")), group_settings);
    m_btn_sidebar_docked->setCursor(Qt::PointingHandCursor);
    connect(m_btn_sidebar_docked, &QPushButton::clicked, this, &PerformanceOverlay::OnSidebarDockedToggled);
    set_layout->addWidget(m_btn_sidebar_docked);

    // GPU Accuracy & Anti-Aliasing stacked vertically to prevent clipping
    m_btn_sidebar_gpu_acc = new QPushButton(
        StormLang(QStringLiteral("Точность GPU: Обычная"), QStringLiteral("GPU Accuracy: Normal")),
        group_settings);
    m_btn_sidebar_gpu_acc->setCursor(Qt::PointingHandCursor);
    connect(m_btn_sidebar_gpu_acc, &QPushButton::clicked, this,
            &PerformanceOverlay::OnSidebarGpuAccuracyToggled);
    set_layout->addWidget(m_btn_sidebar_gpu_acc);

    m_btn_sidebar_aa = new QPushButton(
        StormLang(QStringLiteral("Сглаживание: Выключено"), QStringLiteral("Anti-Aliasing: Off")),
        group_settings);
    m_btn_sidebar_aa->setCursor(Qt::PointingHandCursor);
    connect(m_btn_sidebar_aa, &QPushButton::clicked, this, &PerformanceOverlay::OnSidebarAAToggled);
    set_layout->addWidget(m_btn_sidebar_aa);

    // Volume
    m_sidebar_volume_label = new QLabel(StormLang(QStringLiteral("Громкость: 100%"), QStringLiteral("Volume: 100%")), group_settings);
    m_sidebar_volume_label->setProperty("ovRole", QStringLiteral("sidebarField"));
    set_layout->addWidget(m_sidebar_volume_label);

    auto* vol_slider = new QSlider(Qt::Horizontal, group_settings);
    vol_slider->setRange(0, 100);
    vol_slider->setValue(static_cast<int>(Settings::values.volume.GetValue()));
    vol_slider->setCursor(Qt::PointingHandCursor);
    connect(vol_slider, &QSlider::valueChanged, this, &PerformanceOverlay::OnSidebarVolumeChanged);
    set_layout->addWidget(vol_slider);

    blocks_layout->addWidget(group_settings);

    // -------------------------------------------------------------
    // Bento Block 3: Читы и Amiibo
    // -------------------------------------------------------------
    auto* group_tools = new QGroupBox(StormLang(QStringLiteral("Читы и Amiibo"), QStringLiteral("Cheats and Amiibo")), scroll_contents);
    group_tools->setProperty("ovRole", QStringLiteral("bento"));
    auto* tools_layout = new QVBoxLayout(group_tools);
    tools_layout->setSpacing(6);
    tools_layout->setContentsMargins(6, 8, 6, 6);

    m_btn_sidebar_cheats = new QPushButton(StormLang(QStringLiteral("Управление читами..."), QStringLiteral("Cheats Manager...")), group_tools);
    m_btn_sidebar_cheats->setCursor(Qt::PointingHandCursor);
    connect(m_btn_sidebar_cheats, &QPushButton::clicked, this, &PerformanceOverlay::OnSidebarCheatsClicked);
    tools_layout->addWidget(m_btn_sidebar_cheats);

    auto* amiibo_row = new QHBoxLayout();
    amiibo_row->setSpacing(6);
    m_btn_sidebar_amiibo_browse = new QPushButton(StormLang(QStringLiteral("Amiibo база..."), QStringLiteral("Browse Amiibo...")), group_tools);
    m_btn_sidebar_amiibo_browse->setCursor(Qt::PointingHandCursor);
    connect(m_btn_sidebar_amiibo_browse, &QPushButton::clicked, this, &PerformanceOverlay::OnSidebarAmiiboBrowseClicked);
    amiibo_row->addWidget(m_btn_sidebar_amiibo_browse, 1);

    m_btn_sidebar_amiibo_eject = new QPushButton(StormLang(QStringLiteral("Извлечь"), QStringLiteral("Eject")), group_tools);
    m_btn_sidebar_amiibo_eject->setCursor(Qt::PointingHandCursor);
    connect(m_btn_sidebar_amiibo_eject, &QPushButton::clicked, this, &PerformanceOverlay::OnSidebarAmiiboEjectClicked);
    amiibo_row->addWidget(m_btn_sidebar_amiibo_eject);
    tools_layout->addLayout(amiibo_row);

    blocks_layout->addWidget(group_tools);

    // -------------------------------------------------------------
    // Bento Block 4: Сессия
    // -------------------------------------------------------------
    auto* group_session = new QGroupBox(StormLang(QStringLiteral("Управление сессией"), QStringLiteral("Session Controls")), scroll_contents);
    group_session->setProperty("ovRole", QStringLiteral("bento"));
    auto* sess_ctrl_layout = new QVBoxLayout(group_session);
    sess_ctrl_layout->setSpacing(6);
    sess_ctrl_layout->setContentsMargins(6, 8, 6, 6);

    auto* row_ctrl1 = new QHBoxLayout();
    row_ctrl1->setSpacing(6);
    m_btn_sidebar_pause = new QPushButton(StormLang(QStringLiteral("Пауза / Пуск"), QStringLiteral("Pause / Resume")), group_session);
    m_btn_sidebar_pause->setCursor(Qt::PointingHandCursor);
    connect(m_btn_sidebar_pause, &QPushButton::clicked, this, &PerformanceOverlay::OnSidebarPauseClicked);
    row_ctrl1->addWidget(m_btn_sidebar_pause);

    m_btn_sidebar_restart = new QPushButton(StormLang(QStringLiteral("Перезапуск"), QStringLiteral("Restart")), group_session);
    m_btn_sidebar_restart->setCursor(Qt::PointingHandCursor);
    connect(m_btn_sidebar_restart, &QPushButton::clicked, this, &PerformanceOverlay::OnSidebarRestartClicked);
    row_ctrl1->addWidget(m_btn_sidebar_restart);
    sess_ctrl_layout->addLayout(row_ctrl1);

    auto* row_ctrl2 = new QHBoxLayout();
    row_ctrl2->setSpacing(6);
    m_btn_sidebar_configure = new QPushButton(StormLang(QStringLiteral("Все настройки..."), QStringLiteral("All Settings...")), group_session);
    m_btn_sidebar_configure->setCursor(Qt::PointingHandCursor);
    connect(m_btn_sidebar_configure, &QPushButton::clicked, this, &PerformanceOverlay::OnSidebarConfigureClicked);
    row_ctrl2->addWidget(m_btn_sidebar_configure);

    m_btn_sidebar_stop = new QPushButton(StormLang(QStringLiteral("Стоп"), QStringLiteral("Stop")), group_session);
    m_btn_sidebar_stop->setProperty("ovRole", QStringLiteral("sidebarStop"));
    m_btn_sidebar_stop->setCursor(Qt::PointingHandCursor);
    connect(m_btn_sidebar_stop, &QPushButton::clicked, this, &PerformanceOverlay::OnSidebarStopClicked);
    row_ctrl2->addWidget(m_btn_sidebar_stop);
    sess_ctrl_layout->addLayout(row_ctrl2);

    blocks_layout->addWidget(group_session);

    blocks_layout->addStretch(1);
    scroll->setWidget(scroll_contents);
    layout->addWidget(scroll, 1);

    m_stack->addWidget(m_sidebar_widget);
}

void PerformanceOverlay::RefreshSidebarState() {
    if (m_btn_sidebar_docked) {
        const bool docked = (Settings::values.use_docked_mode.GetValue() == Settings::ConsoleMode::Docked);
        m_btn_sidebar_docked->setText(docked
            ? StormLang(QStringLiteral("Режим: В доке"), QStringLiteral("Mode: Docked"))
            : StormLang(QStringLiteral("Режим: Портативный"), QStringLiteral("Mode: Handheld")));
    }
    if (m_sidebar_resolution_combo) {
        const auto cur_res = Settings::values.resolution_setup.GetValue();
        const int idx = m_sidebar_resolution_combo->findData(static_cast<int>(cur_res));
        if (idx >= 0 && m_sidebar_resolution_combo->currentIndex() != idx) {
            const QSignalBlocker blocker(m_sidebar_resolution_combo);
            m_sidebar_resolution_combo->setCurrentIndex(idx);
        }
    }
    if (m_sidebar_scaling_combo) {
        const auto sf = Settings::values.scaling_filter.GetValue();
        const int idx = m_sidebar_scaling_combo->findData(static_cast<int>(sf));
        if (idx >= 0 && m_sidebar_scaling_combo->currentIndex() != idx) {
            const QSignalBlocker blocker(m_sidebar_scaling_combo);
            m_sidebar_scaling_combo->setCurrentIndex(idx);
        }
    }
    if (m_btn_sidebar_speed_limit) {
        const bool limit = Settings::values.use_speed_limit.GetValue();
        m_btn_sidebar_speed_limit->setText(limit
            ? StormLang(QStringLiteral("Лимит: 100%"), QStringLiteral("Limit: 100%"))
            : StormLang(QStringLiteral("Лимит: Выкл"), QStringLiteral("Limit: Off")));
    }
    if (m_btn_sidebar_vsync) {
        const auto vsync = Settings::values.vsync_mode.GetValue();
        const bool on = (vsync == Settings::VSyncMode::Fifo || vsync == Settings::VSyncMode::FifoRelaxed);
        m_btn_sidebar_vsync->setText(on
            ? StormLang(QStringLiteral("VSync: Вкл"), QStringLiteral("VSync: On"))
            : StormLang(QStringLiteral("VSync: Выкл"), QStringLiteral("VSync: Off")));
    }
    if (m_btn_sidebar_gpu_acc) {
        const auto acc = Settings::values.gpu_accuracy.GetValue();
        QString acc_str = StormLang(QStringLiteral("Обычная"), QStringLiteral("Normal"));
        if (acc == Settings::GpuAccuracy::High) {
            acc_str = StormLang(QStringLiteral("Высокая"), QStringLiteral("High"));
        } else if (acc == Settings::GpuAccuracy::Extreme) {
            acc_str = StormLang(QStringLiteral("Экстремальная"), QStringLiteral("Extreme"));
        }
        m_btn_sidebar_gpu_acc->setText(
            StormLang(QStringLiteral("Точность GPU: %1"), QStringLiteral("GPU Accuracy: %1"))
                .arg(acc_str));
    }
    if (m_btn_sidebar_aa) {
        const auto aa = Settings::values.anti_aliasing.GetValue();
        QString aa_str = StormLang(QStringLiteral("Выключено"), QStringLiteral("Off"));
        if (aa == Settings::AntiAliasing::Fxaa) {
            aa_str = QStringLiteral("FXAA");
        } else if (aa == Settings::AntiAliasing::Smaa) {
            aa_str = QStringLiteral("SMAA");
        }
        m_btn_sidebar_aa->setText(
            StormLang(QStringLiteral("Сглаживание: %1"), QStringLiteral("Anti-Aliasing: %1"))
                .arg(aa_str));
    }
    if (m_sidebar_volume_label) {
        const int vol = static_cast<int>(Settings::values.volume.GetValue());
        m_sidebar_volume_label->setText(StormLang(
            QStringLiteral("Громкость: %1%").arg(vol),
            QStringLiteral("Volume: %1%").arg(vol)));
    }
    const bool is_running = QtCommon::system && QtCommon::system->IsPoweredOn();
    if (m_sidebar_slot_combo) m_sidebar_slot_combo->setEnabled(is_running);
    if (m_btn_sidebar_save) m_btn_sidebar_save->setEnabled(is_running);
    if (m_btn_sidebar_load) m_btn_sidebar_load->setEnabled(is_running);
    if (m_btn_sidebar_cheats) m_btn_sidebar_cheats->setEnabled(is_running);
    if (m_btn_sidebar_amiibo_eject) m_btn_sidebar_amiibo_eject->setEnabled(is_running);
    if (m_btn_sidebar_pause) m_btn_sidebar_pause->setEnabled(is_running);
    if (m_btn_sidebar_restart) m_btn_sidebar_restart->setEnabled(is_running);
    if (m_btn_sidebar_stop) m_btn_sidebar_stop->setEnabled(is_running);

    if (m_sidebar_game_title) {
        if (is_running) {
            const u64 tid = QtCommon::system->GetApplicationProcessProgramID();
            if (tid != 0) {
                m_sidebar_game_title->setText(QStringLiteral("ID: %1").arg(StormFormat::FormatTitleId(tid)));
            } else {
                m_sidebar_game_title->setText(StormLang(QStringLiteral("Сессия эмулятора"), QStringLiteral("Emulation Session")));
            }
        } else {
            m_sidebar_game_title->setText(StormLang(QStringLiteral("Игра не запущена"), QStringLiteral("No Game Running")));
        }
    }
}

void PerformanceOverlay::OnSidebarSaveClicked() {
    if (!m_mainWindow) return;
    const int slot = m_sidebar_slot_combo ? (m_sidebar_slot_combo->currentIndex() + 1) : 1;
    m_mainWindow->OnSaveStateSlot(slot);
    if (m_sidebar_save_status) {
        m_sidebar_save_status->setText(StormLang(
            QStringLiteral("Слот %1 сохранен").arg(slot),
            QStringLiteral("Slot %1 saved").arg(slot)));
    }
}

void PerformanceOverlay::OnSidebarLoadClicked() {
    if (!m_mainWindow) return;
    const int slot = m_sidebar_slot_combo ? (m_sidebar_slot_combo->currentIndex() + 1) : 1;
    m_mainWindow->OnLoadStateSlot(slot);
    if (m_sidebar_save_status) {
        m_sidebar_save_status->setText(StormLang(
            QStringLiteral("Слот %1 загружен").arg(slot),
            QStringLiteral("Slot %1 loaded").arg(slot)));
    }
}

void PerformanceOverlay::OnSidebarSaveManagerClicked() {
    if (!m_mainWindow) return;
    m_mainWindow->OnSaveStateManager();
}

void PerformanceOverlay::OnSidebarResolutionChanged(int idx) {
    if (idx < 0 || !m_sidebar_resolution_combo) return;
    const auto res = static_cast<Settings::ResolutionSetup>(m_sidebar_resolution_combo->itemData(idx).toInt());
    Settings::values.resolution_setup.SetValue(res);
    if (m_mainWindow) {
        m_mainWindow->OnDynamicSettingChangedFromUI();
    }
}

void PerformanceOverlay::OnSidebarScalingChanged(int idx) {
    if (idx < 0 || !m_sidebar_scaling_combo) return;
    const auto filter = static_cast<Settings::ScalingFilter>(m_sidebar_scaling_combo->itemData(idx).toInt());
    Settings::values.scaling_filter.SetValue(filter);
    if (m_mainWindow) {
        m_mainWindow->OnDynamicSettingChangedFromUI();
    }
}

void PerformanceOverlay::OnSidebarSpeedLimitToggled() {
    const bool current = Settings::values.use_speed_limit.GetValue();
    Settings::values.use_speed_limit.SetValue(!current);
    if (m_mainWindow) {
        m_mainWindow->OnDynamicSettingChangedFromUI();
    }
    RefreshSidebarState();
}

void PerformanceOverlay::OnSidebarVsyncToggled() {
    const auto current = Settings::values.vsync_mode.GetValue();
    const auto next_mode = (current == Settings::VSyncMode::Fifo || current == Settings::VSyncMode::FifoRelaxed)
                               ? Settings::VSyncMode::Mailbox
                               : Settings::VSyncMode::Fifo;
    Settings::values.vsync_mode.SetValue(next_mode);
    if (m_mainWindow) {
        m_mainWindow->OnDynamicSettingChangedFromUI();
    }
    RefreshSidebarState();
}

void PerformanceOverlay::OnSidebarDockedToggled() {
    if (!m_mainWindow) return;
    m_mainWindow->OnToggleDockedMode();
    RefreshSidebarState();
}

void PerformanceOverlay::OnSidebarGpuAccuracyToggled() {
    const auto cur = Settings::values.gpu_accuracy.GetValue();
    Settings::GpuAccuracy next = Settings::GpuAccuracy::Normal;
    if (cur == Settings::GpuAccuracy::Normal) next = Settings::GpuAccuracy::High;
    else if (cur == Settings::GpuAccuracy::High) next = Settings::GpuAccuracy::Extreme;
    Settings::values.gpu_accuracy.SetValue(next);
    if (m_mainWindow) {
        m_mainWindow->OnDynamicSettingChangedFromUI();
    }
    RefreshSidebarState();
}

void PerformanceOverlay::OnSidebarAAToggled() {
    const auto cur = Settings::values.anti_aliasing.GetValue();
    Settings::AntiAliasing next = Settings::AntiAliasing::None;
    if (cur == Settings::AntiAliasing::None) next = Settings::AntiAliasing::Fxaa;
    else if (cur == Settings::AntiAliasing::Fxaa) next = Settings::AntiAliasing::Smaa;
    Settings::values.anti_aliasing.SetValue(next);
    if (m_mainWindow) {
        m_mainWindow->OnDynamicSettingChangedFromUI();
    }
    RefreshSidebarState();
}

void PerformanceOverlay::OnSidebarVolumeChanged(int val) {
    Settings::values.volume.SetValue(static_cast<u8>(val));
    if (m_sidebar_volume_label) {
        m_sidebar_volume_label->setText(StormLang(
            QStringLiteral("Громкость: %1%").arg(val),
            QStringLiteral("Volume: %1%").arg(val)));
    }
    if (m_mainWindow) {
        m_mainWindow->OnDynamicSettingChangedFromUI();
    }
}

void PerformanceOverlay::OnSidebarHudToggled() {
    SetMode(OverlayMode::Compact);
}

void PerformanceOverlay::OnSidebarCheatsClicked() {
    if (!m_mainWindow) return;
    m_mainWindow->OnCheatsDialog();
    if (QtCommon::system && QtCommon::system->IsPoweredOn()) {
        RefreshCheats();
    }
}

void PerformanceOverlay::OnSidebarAmiiboBrowseClicked() {
    if (!m_mainWindow) return;
    m_mainWindow->OnAmiiboOnlineDatabase();
}

void PerformanceOverlay::OnSidebarAmiiboEjectClicked() {
    if (!m_mainWindow) return;
    m_mainWindow->EjectAmiibo();
}

void PerformanceOverlay::OnSidebarPauseClicked() {
    if (!m_mainWindow) return;
    m_mainWindow->OnPauseContinueGame();
    RefreshSidebarState();
}

void PerformanceOverlay::OnSidebarRestartClicked() {
    if (!m_mainWindow) return;
    m_mainWindow->OnRestartGame();
}

void PerformanceOverlay::OnSidebarConfigureClicked() {
    if (!m_mainWindow) return;
    m_mainWindow->OnConfigure();
}

void PerformanceOverlay::OnSidebarStopClicked() {
    if (!m_mainWindow) return;
    m_mainWindow->OnStopGame();
    SetMode(OverlayMode::Compact);
    hide();
}
