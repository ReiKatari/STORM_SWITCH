#include <QGroupBox>
#include <QVBoxLayout>
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <vector>
#include <QLabel>
#include <qnamespace.h>
#include "common/settings.h"
#include "core/core.h"
#include "qt_common/config/shared_translation.h"
#include "ui_configure_graphics_advanced.h"
#include "storm_switch/configuration/configuration_shared.h"
#include "storm_switch/configuration/configure_graphics_advanced.h"
#include "storm_switch/configuration/shared_widget.h"
#include "storm_switch/common/storm_lang.h"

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

void ConfigureGraphicsAdvanced::SetConfiguration() {}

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

        ConfigurationShared::Widget* widget = builder.BuildWidget(setting, apply_funcs);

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
            id == Settings::values.enable_compute_pipelines.Id()) {
            mem_lay->addWidget(widget);
        } else {
            sync_lay->addWidget(widget);
        }
    }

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
}

void ConfigureGraphicsAdvanced::ExposeComputeOption() {
    if (checkbox_enable_compute_pipelines) {
        checkbox_enable_compute_pipelines->setVisible(true);
    }
}
