#include "storm_switch/common/storm_theme.h"
#include <QLabel>
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <memory>
#include <typeinfo>
#include <vector>
#include <QComboBox>
#include "common/common_types.h"
#include "common/settings.h"
#include "common/settings_enums.h"
#include "configuration/shared_widget.h"
#include "core/core.h"
#include "ui_configure_cpu.h"
#include "storm_switch/configuration/configuration_shared.h"
#include "storm_switch/configuration/configure_cpu.h"
#include "storm_switch/common/storm_lang.h"

ConfigureCpu::ConfigureCpu(const Core::System& system_,
                           std::shared_ptr<std::vector<ConfigurationShared::Tab*>> group_,
                           const ConfigurationShared::Builder& builder, QWidget* parent)
    : Tab(group_, parent), ui{std::make_unique<Ui::ConfigureCpu>()}, system{system_},
      combobox_translations(builder.ComboboxTranslations()) {
    ui->setupUi(this);

    Setup(builder);

    SetConfiguration();

    connect(accuracy_combobox, qOverload<int>(&QComboBox::currentIndexChanged), this,
            &ConfigureCpu::UpdateGroup);

    connect(backend_combobox, qOverload<int>(&QComboBox::currentIndexChanged), this,
            &ConfigureCpu::UpdateGroup);

#ifdef HAS_NCE
    ui->backend_group->setVisible(true);
#endif

    m_unsafe_explanation_label = new QLabel(this);
    m_unsafe_explanation_label->setWordWrap(true);
    const auto cpu_init_pal = StormTheme::GetThemePalette();
    const QString warn_col = cpu_init_pal.is_light ? QStringLiteral("#b45309") : QStringLiteral("#fbbf24");
    m_unsafe_explanation_label->setStyleSheet(QStringLiteral(
        "color: %1; background: rgba(224, 176, 64, 0.12); padding: 8px; border-radius: 6px; border: 1px solid rgba(224, 176, 64, 0.3); font-size: 11px;").arg(warn_col));
    if (ui->unsafe_group && ui->unsafe_group->layout()) {
        ui->unsafe_group->layout()->addWidget(m_unsafe_explanation_label);
    }
}

ConfigureCpu::~ConfigureCpu() = default;

void ConfigureCpu::SetConfiguration() {
    if (accuracy_combobox) {
        const auto val = static_cast<int>(Settings::values.cpu_accuracy.GetValue());
        if (val >= 0 && val < accuracy_combobox->count()) {
            const bool blocked = accuracy_combobox->blockSignals(true);
            accuracy_combobox->setCurrentIndex(val);
            accuracy_combobox->blockSignals(blocked);
        }
    }
    UpdateGroup();
}
void ConfigureCpu::Setup(const ConfigurationShared::Builder& builder) {
    auto* accuracy_layout = ui->widget_accuracy->layout();
    auto* backend_layout = ui->widget_backend->layout();
    auto* unsafe_layout = ui->unsafe_widget->layout();
    std::map<u32, QWidget*> unsafe_hold{};
    std::vector<QWidget*> general_inputs{};
    std::vector<QWidget*> general_checkboxes{};

    std::vector<Settings::BasicSetting*> settings;
    const auto push = [&](Settings::Category category) {
        for (const auto setting : Settings::values.linkage.by_category[category]) {
            settings.push_back(setting);
        }
    };

    push(Settings::Category::Cpu);
    push(Settings::Category::CpuUnsafe);

    for (const auto setting : settings) {
        auto* widget = builder.BuildWidget(setting, apply_funcs);

        if (widget == nullptr) {
            continue;
        }
        if (!widget->Valid()) {
            widget->deleteLater();
            continue;
        }

        if (setting->Id() == Settings::values.cpu_accuracy.Id()) {
            // Keep track of cpu_accuracy combobox to display/hide the unsafe settings
            accuracy_layout->addWidget(widget);
            accuracy_combobox = widget->combobox;
            widget->setToolTip(StormLang(
                QStringLiteral("Точность эмуляции процессора и модель памяти (в Ryujinx: Safe Memory Manager).\n«Авто/Точно» - строгая эмуляция MMU с защитой страниц памяти.\n«Небезопасно» - прямой доступ JIT без проверок для максимальной скорости."),
                QStringLiteral("CPU Emulation Accuracy and Memory Model (Ryujinx equivalent: Safe Memory Manager).\n'Auto/Accurate' enforces strict hardware MMU page tables.\n'Unsafe' enables direct JIT memory access for maximum performance.")));
        } else if (setting->Id() == Settings::values.cpu_backend.Id()) {
            backend_layout->addWidget(widget);
            backend_combobox = widget->combobox;
        } else if (setting->Id() == Settings::values.cpu_ticks.Id() ||
                   setting->Id() == Settings::values.cpu_affinity_pinning.Id() ||
                   setting->Id() == Settings::values.use_storm_tier2_compiler.Id() ||
                   setting->Id() == Settings::values.cpu_clock.Id() ||
                   setting->Id() == Settings::values.nx2_cpu_topology.Id()) {
            if (widget->IsInputOrSelectionControl()) {
                general_inputs.push_back(widget);
            } else {
                general_checkboxes.push_back(widget);
            }
        } else {
            // Presently, all other settings here are unsafe checkboxes
            unsafe_hold.insert({setting->Id(), widget});
        }
    }

    for (auto* widget : general_inputs) {
        ui->general_layout->addWidget(widget);
    }
    for (auto* widget : general_checkboxes) {
        ui->general_layout->addWidget(widget);
    }

    for (const auto& [label, widget] : unsafe_hold) {
        auto* w = qobject_cast<ConfigurationShared::Widget*>(widget);
        if (w && w->IsInputOrSelectionControl()) {
            unsafe_layout->addWidget(widget);
        }
    }
    for (const auto& [label, widget] : unsafe_hold) {
        auto* w = qobject_cast<ConfigurationShared::Widget*>(widget);
        if (!w || !w->IsInputOrSelectionControl()) {
            unsafe_layout->addWidget(widget);
        }
    }

    UpdateGroup();
}

void ConfigureCpu::UpdateGroup() {
    if (!accuracy_combobox || !backend_combobox) {
        return;
    }
    const int accuracy = accuracy_combobox->currentIndex();
    const int backend = backend_combobox->currentIndex();
    const bool is_unsafe = (accuracy == static_cast<int>(Settings::CpuAccuracy::Unsafe) &&
                            backend == static_cast<int>(Settings::CpuBackend::Dynarmic));

    ui->unsafe_group->setVisible(true);
    ui->unsafe_widget->setEnabled(is_unsafe);
    const auto cpu_pal = StormTheme::GetThemePalette();
    ui->unsafe_widget->setStyleSheet(is_unsafe ? QString{} : QStringLiteral(
        "QCheckBox { color: %1; } "
        "QCheckBox::indicator:checked { background-color: %2; border: 1px solid %3; } "
        "QCheckBox::indicator:unchecked { background-color: %4; border: 1px solid %3; }")
        .arg(cpu_pal.textSecondary, cpu_pal.cardAlt, cpu_pal.border, cpu_pal.card));

    if (m_unsafe_explanation_label) {
        if (is_unsafe) {
            const QString ok_col = cpu_pal.is_light ? QStringLiteral("#15803d") : QStringLiteral("#34d399");
            m_unsafe_explanation_label->setStyleSheet(QStringLiteral(
                "color: %1; background: rgba(52, 211, 153, 0.12); padding: 8px; border-radius: 6px; border: 1px solid rgba(52, 211, 153, 0.3); font-size: 11px;").arg(ok_col));
            m_unsafe_explanation_label->setText(StormLang(
                QStringLiteral("Режим «Небезопасно» активен: выбранные оптимизации процессора задействованы."),
                QStringLiteral("Unsafe mode is active: selected CPU optimizations are enabled.")));
        } else {
            const QString warn_col2 = cpu_pal.is_light ? QStringLiteral("#b45309") : QStringLiteral("#fbbf24");
            m_unsafe_explanation_label->setStyleSheet(QStringLiteral(
                "color: %1; background: rgba(224, 176, 64, 0.12); padding: 8px; border-radius: 6px; border: 1px solid rgba(224, 176, 64, 0.3); font-size: 11px;").arg(warn_col2));
            m_unsafe_explanation_label->setText(StormLang(
                QStringLiteral("Параметры этого раздела не задействованы, так как выбрана точность процессора «Автоматически» или «Точно». Чтобы активировать их, выберите точность «Небезопасно»."),
                QStringLiteral("Options in this section are inactive because CPU accuracy is set to Auto or Accurate. Select 'Unsafe' accuracy to enable them.")));
        }
    }
}

void ConfigureCpu::ApplyConfiguration() {
    const bool is_powered_on = system.IsPoweredOn();
    for (const auto& apply_func : apply_funcs) {
        apply_func(is_powered_on);
    }
    if (Settings::IsConfiguringGlobal() && accuracy_combobox) {
        const int idx = accuracy_combobox->currentIndex();
        if (idx >= 0 && idx <= 4) {
            Settings::values.cpu_accuracy.SetGlobal(true);
            Settings::values.cpu_accuracy.SetValue(static_cast<Settings::CpuAccuracy>(idx));
        }
    }
}

void ConfigureCpu::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

void ConfigureCpu::RetranslateUI() {
    ui->retranslateUi(this);
}
