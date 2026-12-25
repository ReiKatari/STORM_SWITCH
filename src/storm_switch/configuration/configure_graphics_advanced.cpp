#include <QGroupBox>
#include <QVBoxLayout>
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <vector>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <qnamespace.h>
#include "common/settings.h"
#include "common/settings_enums.h"
#include "core/core.h"
#include "qt_common/config/shared_translation.h"
#include "ui_configure_graphics_advanced.h"
#include "storm_switch/common/storm_design_engine.h"
#include "storm_switch/configuration/configuration_shared.h"
#include "storm_switch/configuration/configure_graphics_advanced.h"
#include "storm_switch/configuration/shared_widget.h"
#include "storm_switch/common/storm_lang.h"
#include "video_core/gpu.h"
#include "video_core/renderer_base.h"

ConfigureGraphicsAdvanced::ConfigureGraphicsAdvanced(
    const Core::System& system_, std::shared_ptr<std::vector<ConfigurationShared::Tab*>> group_,
    const ConfigurationShared::Builder& builder, QWidget* parent)
    : Tab(group_, parent), ui{std::make_unique<Ui::ConfigureGraphicsAdvanced>()}, system{system_} {

    ui->setupUi(this);

    Setup(builder);

    SetConfiguration();

    if (checkbox_enable_compute_pipelines) {
        checkbox_enable_compute_pipelines->setVisible(false);
    }
}

ConfigureGraphicsAdvanced::~ConfigureGraphicsAdvanced() = default;

void ConfigureGraphicsAdvanced::SetConfiguration() {
    UpdateCustomFpsLimitState();
    UpdateCustomGpuClockState();
    if (flush_memory_btn) {
        flush_memory_btn->setEnabled(system.IsPoweredOn());
    }
}

void ConfigureGraphicsAdvanced::UpdateCustomGpuClockState() {
    bool is_custom = Settings::values.gpu_clock.GetValue() == Settings::GpuClock::Custom;
    if (gpu_clock_combobox && gpu_clock_combobox->currentIndex() >= 0) {
        const QVariant item_data = gpu_clock_combobox->currentData();
        const u32 val = item_data.isValid()
                            ? item_data.toUInt()
                            : static_cast<u32>(gpu_clock_combobox->currentIndex());
        is_custom = (static_cast<Settings::GpuClock>(val) == Settings::GpuClock::Custom);
    }
    if (custom_gpu_clock_widget) {
        custom_gpu_clock_widget->setEnabled(is_custom);
    }
    if (custom_gpu_clock_spinbox) {
        custom_gpu_clock_spinbox->setEnabled(is_custom);
    }
}

void ConfigureGraphicsAdvanced::UpdateCustomFpsLimitState() {
    bool is_custom = Settings::values.frame_pacing_mode.GetValue() ==
                     Settings::FramePacingMode::Target_Custom;
    if (frame_pacing_combobox && frame_pacing_combobox->currentIndex() >= 0) {
        const QVariant item_data = frame_pacing_combobox->currentData();
        const u32 val = item_data.isValid()
                            ? item_data.toUInt()
                            : static_cast<u32>(frame_pacing_combobox->currentIndex());
        is_custom = (static_cast<Settings::FramePacingMode>(val) ==
                     Settings::FramePacingMode::Target_Custom);
    }
    if (custom_fps_limit_widget) {
        custom_fps_limit_widget->setEnabled(is_custom);
    }
    if (custom_fps_slider) {
        custom_fps_slider->setEnabled(is_custom);
    }
    if (custom_fps_spinbox) {
        custom_fps_spinbox->setEnabled(is_custom);
    }
}

void ConfigureGraphicsAdvanced::Setup(const ConfigurationShared::Builder& builder) {
    auto& normal_layout = *ui->normal_target->layout();

    // A map will sort the data for us
    std::map<u32, QWidget*> normal_hold{};

    for (auto setting :
         Settings::values.linkage.by_category[Settings::Category::RendererAdvanced]) {
        // Hide duplicate setting (controlled via Graphics -> Frame Generation)
        if (setting->Id() == Settings::values.enable_frame_interpolation.Id()) {
            continue;
        }

        ConfigurationShared::Widget* widget = [&]() {
            if (setting->Id() == Settings::values.custom_fps_limit.Id()) {
                return builder.BuildWidget(setting, apply_funcs,
                                           ConfigurationShared::RequestType::SpinBox, false, 1.0f,
                                           nullptr, tr(" FPS"));
            }
            if (setting->Id() == Settings::values.custom_gpu_clock_mhz.Id()) {
                return builder.BuildWidget(setting, apply_funcs,
                                           ConfigurationShared::RequestType::SpinBox, false, 1.0f,
                                           nullptr, tr(" MHz"));
            }
            return builder.BuildWidget(setting, apply_funcs);
        }();

        if (widget == nullptr) {
            continue;
        }
        if (!widget->Valid()) {
            widget->deleteLater();
            continue;
        }

        if (setting->Id() == Settings::values.early_release_fences.Id()) {
            widget->setToolTip(StormLang(
                QStringLiteral("Раннее освобождение барьеров GPU (в Ryujinx: Fast Draw Synchronization).\nДосрочно снимает блокировку кадра для снижения задержки ввода. Отключите при мерцании геометрии."),
                QStringLiteral("Early Release Fences (Ryujinx equivalent: Fast Draw Synchronization).\nReleases command fences early to reduce input latency and frame pacing jitter. Disable if vertex/geometry flickering occurs.")));
        } else if (setting->Id() == Settings::values.frame_pacing_mode.Id()) {
            frame_pacing_combobox = widget->combobox;
            if (frame_pacing_combobox) {
                connect(frame_pacing_combobox, QOverload<int>::of(&QComboBox::currentIndexChanged),
                        this, [this](int) { UpdateCustomFpsLimitState(); });
            }
        } else if (setting->Id() == Settings::values.gpu_clock.Id()) {
            gpu_clock_combobox = widget->combobox;
            if (gpu_clock_combobox) {
                connect(gpu_clock_combobox, QOverload<int>::of(&QComboBox::currentIndexChanged),
                        this, [this](int) { UpdateCustomGpuClockState(); });
            }
        } else if (setting->Id() == Settings::values.custom_gpu_clock_mhz.Id()) {
            custom_gpu_clock_widget = widget;
            custom_gpu_clock_spinbox = widget->spinbox;
            if (custom_gpu_clock_spinbox) {
                custom_gpu_clock_spinbox->setRange(153, 1600);
            }
        } else if (setting->Id() == Settings::values.custom_fps_limit.Id()) {
            custom_fps_limit_widget = widget;
            custom_fps_spinbox = widget->spinbox;
            if (custom_fps_spinbox) {
                custom_fps_spinbox->setRange(30, 300);
                custom_fps_slider = new QSlider(Qt::Horizontal, widget);
                custom_fps_slider->setObjectName(QStringLiteral("customFpsLimitSlider"));
                custom_fps_slider->setRange(30, 300);
                custom_fps_slider->setSingleStep(1);
                custom_fps_slider->setPageStep(10);
                custom_fps_slider->setMinimumWidth(120);
                custom_fps_slider->setValue(custom_fps_spinbox->value());
                connect(custom_fps_slider, &QSlider::valueChanged, this, [this](int v) {
                    if (custom_fps_spinbox && custom_fps_spinbox->value() != v) {
                        const QSignalBlocker blocker(custom_fps_spinbox);
                        custom_fps_spinbox->setValue(v);
                    }
                });
                connect(custom_fps_spinbox, QOverload<int>::of(&QSpinBox::valueChanged), this,
                        [this](int v) {
                            if (custom_fps_slider && custom_fps_slider->value() != v) {
                                const QSignalBlocker blocker(custom_fps_slider);
                                custom_fps_slider->setValue(v);
                            }
                        });
                if (auto* hbox = qobject_cast<QHBoxLayout*>(widget->layout())) {
                    const int idx = hbox->indexOf(custom_fps_spinbox);
                    hbox->insertWidget(idx >= 0 ? idx : hbox->count(), custom_fps_slider, 1);
                } else if (widget->layout()) {
                    widget->layout()->addWidget(custom_fps_slider);
                }
            }
        }

        const auto id = setting->Id();

        normal_hold.emplace(id, widget);

        // Keep track of enable_compute_pipelines so we can display it when needed
        if (setting->Id() == Settings::values.enable_compute_pipelines.Id()) {
            checkbox_enable_compute_pipelines = widget;
        }
    }

    sync_card = new QGroupBox(StormLang(
        QStringLiteral("Синхронизация и точность GPU"),
        QStringLiteral("GPU Synchronization and Accuracy")), this);
    auto* sync_lay = new QVBoxLayout(sync_card);
    sync_lay->setContentsMargins(10, 12, 10, 8);
    sync_lay->setSpacing(6);

    memory_card = new QGroupBox(StormLang(
        QStringLiteral("Видеопамять и конвейеры"),
        QStringLiteral("VRAM and Pipeline Management")), this);
    auto* mem_lay = new QVBoxLayout(memory_card);
    mem_lay->setContentsMargins(10, 12, 10, 8);
    mem_lay->setSpacing(6);

    for (const auto& [id, widget] : normal_hold) {
        if (id == Settings::values.vram_usage_mode.Id() ||
            id == Settings::values.enable_compute_pipelines.Id() ||
            id == Settings::values.use_lru_cache.Id() ||
            id == Settings::values.enable_flush_memory.Id() ||
            id == Settings::values.bcn_patching_mode.Id()) {
            mem_lay->addWidget(widget);
        } else {
            sync_lay->addWidget(widget);
        }
    }

    // Live Flush Memory action row (Issue #115)
    auto* flush_row = new QWidget(memory_card);
    auto* flush_row_layout = new QHBoxLayout(flush_row);
    flush_row_layout->setContentsMargins(2, 4, 2, 2);
    flush_row_layout->setSpacing(8);

    flush_memory_btn = new QPushButton(tr("Flush Memory Now"), flush_row);
    flush_memory_btn->setObjectName(QStringLiteral("flushMemoryNowBtn"));
    flush_memory_btn->setCursor(Qt::PointingHandCursor);
    flush_memory_btn->setEnabled(system.IsPoweredOn());
    flush_memory_btn->setToolTip(
        tr("Requests immediate VRAM, texture cache, and buffer cache cleanup at the end of the current frame."));
    StormDesign::ApplyDynamicProperty(flush_memory_btn, "stormVariant",
                                      QStringLiteral("secondary"));

    flush_memory_status_label = new QLabel(flush_row);
    flush_memory_status_label->setObjectName(QStringLiteral("flushMemoryStatusLabel"));
    StormDesign::ApplyDynamicProperty(flush_memory_status_label, "stormTone",
                                      QStringLiteral("accent"));

    connect(flush_memory_btn, &QPushButton::clicked, this, [this]() {
        if (!system.IsPoweredOn()) {
            return;
        }
        const_cast<VideoCore::RendererBase&>(system.GPU().Renderer()).RequestMemoryFlush();
        if (flush_memory_status_label) {
            flush_memory_status_label->setText(tr("Memory flush requested."));
            StormDesign::ApplyDynamicProperty(flush_memory_status_label, "stormTone",
                                              QStringLiteral("success"));
        }
    });

    flush_row_layout->addWidget(flush_memory_btn);
    flush_row_layout->addWidget(flush_memory_status_label, 1);
    mem_lay->addWidget(flush_row);

    normal_layout.addWidget(sync_card);
    if (mem_lay->count() > 0) {
        normal_layout.addWidget(memory_card);
    }
    normal_layout.setSpacing(10);
    if (ui->scrollArea) {
        ui->scrollArea->setWidgetResizable(true);
        ui->scrollArea->setFrameShape(QFrame::NoFrame);
        ui->scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        ui->scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        ui->scrollArea->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
        ui->scrollArea->setMinimumSize(240, 180);
    }
}

void ConfigureGraphicsAdvanced::ApplyConfiguration() {
    const bool is_powered_on = system.IsPoweredOn();
    for (const auto& func : apply_funcs) {
        func(is_powered_on);
    }
}

void ConfigureGraphicsAdvanced::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

void ConfigureGraphicsAdvanced::RetranslateUI() {
    ui->retranslateUi(this);
    if (sync_card) {
        sync_card->setTitle(StormLang(
            QStringLiteral("Синхронизация и точность GPU"),
            QStringLiteral("GPU Synchronization and Accuracy")));
    }
    if (memory_card) {
        memory_card->setTitle(StormLang(
            QStringLiteral("Видеопамять и конвейеры"),
            QStringLiteral("VRAM and Pipeline Management")));
    }
    if (flush_memory_btn) {
        flush_memory_btn->setText(tr("Flush Memory Now"));
        flush_memory_btn->setToolTip(
            tr("Requests immediate VRAM, texture cache, and buffer cache cleanup at the end of the current frame."));
    }
}

void ConfigureGraphicsAdvanced::ExposeComputeOption() {
    if (checkbox_enable_compute_pipelines) {
        checkbox_enable_compute_pipelines->setVisible(true);
    }
}
