// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>
#include <vector>
#include <QWidget>
#include "storm_switch/configuration/configuration_shared.h"

namespace Core {
class System;
}

namespace Ui {
class ConfigureGraphicsAdvanced;
}

class QComboBox;
class QGroupBox;
class QLabel;
class QPushButton;
class QSlider;
class QSpinBox;

namespace ConfigurationShared {
class Builder;
}

class ConfigureGraphicsAdvanced : public ConfigurationShared::Tab {
    Q_OBJECT

public:
    explicit ConfigureGraphicsAdvanced(
        const Core::System& system_, std::shared_ptr<std::vector<ConfigurationShared::Tab*>> group,
        const ConfigurationShared::Builder& builder, QWidget* parent = nullptr);
    ~ConfigureGraphicsAdvanced() override;

    void ApplyConfiguration() override;
    void SetConfiguration() override;

    void ExposeComputeOption();

private:
    void Setup(const ConfigurationShared::Builder& builder);
    void changeEvent(QEvent* event) override;
    void RetranslateUI();

    std::unique_ptr<Ui::ConfigureGraphicsAdvanced> ui;

    const Core::System& system;

    std::vector<std::function<void(bool)>> apply_funcs;

    QWidget* checkbox_enable_compute_pipelines{};
    QComboBox* frame_pacing_combobox{};
    QWidget* custom_fps_limit_widget{};
    QSlider* custom_fps_slider{};
    QSpinBox* custom_fps_spinbox{};
    QComboBox* gpu_clock_combobox{};
    QWidget* custom_gpu_clock_widget{};
    QSpinBox* custom_gpu_clock_spinbox{};
    QPushButton* flush_memory_btn{};
    QLabel* flush_memory_status_label{};
    QGroupBox* sync_card{};
    QGroupBox* memory_card{};
    void UpdateCustomFpsLimitState();
    void UpdateCustomGpuClockState();
};
