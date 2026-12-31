// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <vector>

#include <QDialog>

#include "common/common_types.h"
#include "core/perf_bottleneck.h"

class QLabel;
class QPushButton;
class QTimer;
class QWidget;

class BottleneckGraphCanvas final : public QWidget {
    Q_OBJECT
public:
    explicit BottleneckGraphCanvas(QWidget* parent = nullptr);
    void SetSamples(std::vector<Core::BottleneckSample> samples);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    std::vector<Core::BottleneckSample> m_samples;
};

class BottleneckInspectorDialog final : public QDialog {
    Q_OBJECT
public:
    explicit BottleneckInspectorDialog(QWidget* parent = nullptr, u64 title_id = 0,
                                       const QString& game_version = {});
    ~BottleneckInspectorDialog() override;

    static void ExportCleanBundleInteractive(QWidget* parent, u64 title_id,
                                             const QString& game_version);

private slots:
    void RefreshMetrics();

private:
    u64 m_title_id{0};
    QString m_game_version;
    BottleneckGraphCanvas* m_canvas{nullptr};
    QLabel* m_summary_label{nullptr};
    QPushButton* m_export_btn{nullptr};
    QTimer* m_timer{nullptr};
};
