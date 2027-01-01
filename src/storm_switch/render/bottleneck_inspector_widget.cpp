// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/render/bottleneck_inspector_widget.h"

#include <algorithm>

#include <QFileDialog>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include "core/bug_bundle_exporter.h"
#include "core/hardware_diagnostics.h"
#include "storm_switch/common/storm_design_engine.h"
#include "storm_switch/common/storm_icons.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"

BottleneckGraphCanvas::BottleneckGraphCanvas(QWidget* parent) : QWidget(parent) {
    setMinimumSize(520, 190);
}

void BottleneckGraphCanvas::SetSamples(std::vector<Core::BottleneckSample> samples) {
    m_samples = std::move(samples);
    update();
}

void BottleneckGraphCanvas::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const auto pal = StormTheme::GetThemePalette();
    p.fillRect(rect(), QColor(pal.inputBg));
    p.setPen(QPen(QColor(pal.border), 1));
    p.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 6, 6);

    const int w = width();
    const int h = height();
    if (m_samples.empty() || w <= 20 || h <= 20) {
        p.setPen(QColor(pal.textPrimary));
        p.drawText(rect(), Qt::AlignCenter,
                   StormLang(QStringLiteral("Ожидание данных профилировщика кадров..."),
                             QStringLiteral("Waiting for live frame telemetry..."),
                             QStringLiteral("Warte auf Live-Frametelemetrie..."),
                             QStringLiteral("En attente des données de trame..."),
                             QStringLiteral("等待实时帧性能数据..."),
                             QStringLiteral("フレーム計測データを待機中...")));
        return;
    }

    constexpr double kMaxMs = 33.3;
    const int n = static_cast<int>(m_samples.size());
    const double bar_w = (std::max)(2.0, static_cast<double>(w - 16) / 120.0);
    const int start_x = w - 8 - static_cast<int>(n * bar_w);

    for (int i = 0; i < n; ++i) {
        const auto& s = m_samples[static_cast<size_t>(i)];
        const double cpu_ms = static_cast<double>(s.cpu_us) / 1000.0;
        const double gpu_ms = static_cast<double>(s.gpu_wait_us) / 1000.0;
        const double shd_ms = static_cast<double>(s.shader_compile_us) / 1000.0;
        const double io_ms = static_cast<double>(s.io_us) / 1000.0;

        int y = h - 6;
        const int x = start_x + static_cast<int>(i * bar_w);
        const int bw = (std::max)(1, static_cast<int>(bar_w - 1.0));
        auto draw_seg = [&](double ms, const QColor& col) {
            const int seg_h = static_cast<int>((ms / kMaxMs) * (h - 28));
            if (seg_h <= 0 || y <= 6) {
                return;
            }
            const int clamped_h = (std::min)(seg_h, y - 6);
            p.fillRect(x, y - clamped_h, bw, clamped_h, col);
            y -= clamped_h;
        };
        draw_seg(cpu_ms, QColor(56, 189, 248));   // CPU: cyan
        draw_seg(gpu_ms, QColor(168, 85, 247));   // GPU Wait: violet
        draw_seg(shd_ms, QColor(245, 158, 11));   // Shader: amber
        draw_seg(io_ms, QColor(52, 211, 153));    // IO: emerald
    }

    // 16.6ms (60 FPS) reference line
    const int y60 = h - 6 - static_cast<int>((16.66 / kMaxMs) * (h - 28));
    p.setPen(QPen(QColor(248, 113, 113, 180), 1, Qt::DashLine));
    p.drawLine(8, y60, w - 8, y60);
    p.setPen(QColor(pal.textPrimary));
    p.drawText(12, 18,
               StormLang(QStringLiteral("ЦП (голубой)   ГП (фиолетовый)   Шейдеры (желтый)   Ввод-вывод (зеленый)   -- 16.6 мс"),
                         QStringLiteral("CPU (cyan)   GPU (violet)   Shaders (amber)   IO (green)   -- 16.6 ms"),
                         QStringLiteral("CPU (Cyan)   GPU (Violett)   Shader (Amber)   IO (Grün)   -- 16.6 ms"),
                         QStringLiteral("CPU (cyan)   GPU (violet)   Shaders (ambre)   E/S (vert)   -- 16.6 ms"),
                         QStringLiteral("CPU (青)   GPU (紫)   着色器 (琥珀)   IO (绿)   -- 16.6 ms"),
                         QStringLiteral("CPU (シアン)   GPU (紫)   シェーダー (琥珀)   IO (緑)   -- 16.6 ms")));
}

BottleneckInspectorDialog::BottleneckInspectorDialog(QWidget* parent, u64 title_id,
                                                     const QString& game_version)
    : QDialog(parent), m_title_id(title_id), m_game_version(game_version) {
    setWindowTitle(StormLang(QStringLiteral("STORM SWITCH - Профилировщик кадров и диагностика"),
                             QStringLiteral("STORM SWITCH - Frame Profiler and Diagnostics"),
                             QStringLiteral("STORM SWITCH - Frame-Profiler und Diagnose"),
                             QStringLiteral("STORM SWITCH - Profileur d'images et diagnostic"),
                             QStringLiteral("STORM SWITCH - 帧率分析与诊断"),
                             QStringLiteral("STORM SWITCH - フレームプロファイラと診断")));
    setWindowIcon(QIcon(QStringLiteral(":/img/storm_switch.png")));
    resize(660, 340);
    const auto pal = StormTheme::GetThemePalette();
    setStyleSheet(StormDesign::BuildDialogStylesheet(pal));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(14, 14, 14, 14);
    layout->setSpacing(10);

    m_summary_label = new QLabel(this);
    m_summary_label->setStyleSheet(QStringLiteral("font-weight: bold;"));
    m_summary_label->setWordWrap(true);
    layout->addWidget(m_summary_label);

    m_canvas = new BottleneckGraphCanvas(this);
    layout->addWidget(m_canvas, 1);

    auto* btns = new QHBoxLayout();
    btns->setSpacing(8);
    m_export_btn = new QPushButton(
        StormIcons::Get(StormIcons::IconId::ShieldCheck, 16),
        StormLang(QStringLiteral("Экспорт диагностического пакета..."),
                  QStringLiteral("Export Diagnostic Bundle..."),
                  QStringLiteral("Diagnosepaket exportieren..."),
                  QStringLiteral("Exporter le rapport de diagnostic..."),
                  QStringLiteral("导出诊断包..."),
                  QStringLiteral("診断バンドルを出力...")),
        this);
    m_export_btn->setCursor(Qt::PointingHandCursor);
    connect(m_export_btn, &QPushButton::clicked, this, [this] {
        ExportCleanBundleInteractive(this, m_title_id, m_game_version);
    });
    btns->addWidget(m_export_btn);
    btns->addStretch(1);

    auto* close_btn = new QPushButton(
        StormIcons::Get(StormIcons::IconId::ClearClose, 14),
        StormLang(QStringLiteral("Закрыть"), QStringLiteral("Close"),
                  QStringLiteral("Schließen"), QStringLiteral("Fermer"),
                  QStringLiteral("关闭"), QStringLiteral("閉じる")),
        this);
    connect(close_btn, &QPushButton::clicked, this, &QDialog::accept);
    btns->addWidget(close_btn);
    layout->addLayout(btns);

    m_timer = new QTimer(this);
    connect(m_timer, &QTimer::timeout, this, &BottleneckInspectorDialog::RefreshMetrics);
    m_timer->start(250);
    RefreshMetrics();
}

BottleneckInspectorDialog::~BottleneckInspectorDialog() = default;

void BottleneckInspectorDialog::RefreshMetrics() {
    std::vector<Core::BottleneckSample> samples;
    Core::PerfBottleneck::Instance().CopyHistory(samples);
    if (samples.empty()) {
        m_summary_label->setText(
            StormLang(QStringLiteral("Состояние: ожидание запуска игры и кадров"),
                      QStringLiteral("Status: waiting for game launch and frames"),
                      QStringLiteral("Status: Warte auf Spielstart und Frames"),
                      QStringLiteral("État : en attente du jeu et d'images"),
                      QStringLiteral("状态：等待游戏启动与帧数据"),
                      QStringLiteral("状態: ゲーム起動とフレームを待機中")));
    } else {
        const auto& last = samples.back();
        m_summary_label->setText(
            StormLang(QStringLiteral("Узкое место: %1 | ЦП: %2 мс | ГП: %3 мс | Ввод-вывод: %4 мс | Видеопамять: %5/%6 МБ"),
                      QStringLiteral("Bottleneck: %1 | CPU: %2 ms | GPU: %3 ms | IO: %4 ms | VRAM: %5/%6 MB"),
                      QStringLiteral("Engpass: %1 | CPU: %2 ms | GPU: %3 ms | IO: %4 ms | VRAM: %5/%6 MB"),
                      QStringLiteral("Goulot : %1 | CPU : %2 ms | GPU : %3 ms | E/S : %4 ms | VRAM : %5/%6 Mo"),
                      QStringLiteral("瓶颈: %1 | CPU: %2 ms | GPU: %3 ms | IO: %4 ms | 显存: %5/%6 MB"),
                      QStringLiteral("ボトルネック: %1 | CPU: %2 ms | GPU: %3 ms | IO: %4 ms | VRAM: %5/%6 MB"))
                .arg(QString::fromLatin1(Core::PerfBottleneck::KindCode(last.kind)))
                .arg(last.cpu_us / 1000.0, 0, 'f', 1)
                .arg(last.gpu_wait_us / 1000.0, 0, 'f', 1)
                .arg(last.io_us / 1000.0, 0, 'f', 1)
                .arg(last.vram_used_mb)
                .arg(last.vram_budget_mb));
    }
    m_canvas->SetSamples(std::move(samples));
}

void BottleneckInspectorDialog::ExportCleanBundleInteractive(QWidget* parent, u64 title_id,
                                                             const QString& game_version) {
    const QString out_path = QFileDialog::getSaveFileName(
        parent,
        StormLang(QStringLiteral("Сохранить диагностический пакет"),
                  QStringLiteral("Save Diagnostic Bundle"),
                  QStringLiteral("Diagnosepaket speichern"),
                  QStringLiteral("Enregistrer le rapport de diagnostic"),
                  QStringLiteral("保存诊断包"),
                  QStringLiteral("診断バンドルを保存")),
        QStringLiteral("storm_switch_diagnostics.json"),
        QStringLiteral("JSON (*.json)"));
    if (out_path.isEmpty()) {
        return;
    }
    Core::BugBundleInput input{};
    input.title_id = title_id;
    input.game_version = game_version.toStdString();
    input.hardware = Core::RunHardwareDiagnostics();
    const std::filesystem::path dst(out_path.toStdWString());
    const bool ok = Core::BugBundleExporter::ExportBugBundle(input, dst);
    QMessageBox::information(
        parent,
        StormLang(QStringLiteral("Диагностический пакет"), QStringLiteral("Diagnostic Bundle"),
                  QStringLiteral("Diagnosepaket"), QStringLiteral("Rapport de diagnostic"),
                  QStringLiteral("诊断包"), QStringLiteral("診断バンドル")),
        ok ? StormLang(QStringLiteral("Отчет сохранен без ключей и локальных путей."),
                       QStringLiteral("Clean report saved (keys and local paths redacted)."),
                       QStringLiteral("Bereinigter Bericht gespeichert (Schlüssel und Pfade entfernt)."),
                       QStringLiteral("Rapport enregistré sans clés ni chemins locaux."),
                       QStringLiteral("报告已保存（已移除密钥与本地路径）。"),
                       QStringLiteral("鍵とローカルパスを除いたレポートを保存しました。"))
           : StormLang(QStringLiteral("Не удалось сохранить отчет."),
                       QStringLiteral("Failed to export diagnostic bundle."),
                       QStringLiteral("Diagnosepaket konnte nicht exportiert werden."),
                       QStringLiteral("Échec de l'export du rapport de diagnostic."),
                       QStringLiteral("无法导出诊断包。"),
                       QStringLiteral("診断バンドルの出力に失敗しました。")));
}
