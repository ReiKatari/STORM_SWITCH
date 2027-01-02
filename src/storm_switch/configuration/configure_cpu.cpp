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
#include <QHBoxLayout>
#include <QSizePolicy>
#include <QSpinBox>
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

    m_unsafe_explanation_label = new QLabel(this);
    m_unsafe_explanation_label->setWordWrap(true);
    const auto cpu_init_pal = StormTheme::GetThemePalette();
    const QString warn_col = cpu_init_pal.is_light ? QStringLiteral("#b45309") : QStringLiteral("#fbbf24");
    m_unsafe_explanation_label->setStyleSheet(QStringLiteral(
        "color: %1; background: rgba(224, 176, 64, 0.12); padding: 8px; border-radius: 6px; border: 1px solid rgba(224, 176, 64, 0.3); font-size: 11px;").arg(warn_col));
    if (ui->unsafe_group && ui->unsafe_group->layout()) {
        ui->unsafe_group->layout()->addWidget(m_unsafe_explanation_label);
    }

    Setup(builder);

    SetConfiguration();
    UpdateGroup();

    connect(accuracy_combobox, qOverload<int>(&QComboBox::currentIndexChanged), this,
            &ConfigureCpu::UpdateGroup);

    connect(backend_combobox, qOverload<int>(&QComboBox::currentIndexChanged), this,
            &ConfigureCpu::UpdateGroup);

#ifdef HAS_NCE
    ui->backend_group->setVisible(true);
#endif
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
    UpdateCustomCpuClockState();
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
        if (setting->Id() == Settings::values.use_storm_tier2_compiler.Id()) {
            m_compiler_row = new QWidget(this);
            auto* row_layout = new QHBoxLayout(m_compiler_row);
            row_layout->setContentsMargins(0, 0, 0, 0);
            m_compiler_label = new QLabel(m_compiler_row);
            m_compiler_label->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
            m_compiler_combobox = new QComboBox(m_compiler_row);
            m_compiler_combobox->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            m_compiler_combobox->addItem(QStringLiteral("STORM COMPILER"));
            m_compiler_combobox->setCurrentIndex(0);
            row_layout->addWidget(m_compiler_label);
            row_layout->addWidget(m_compiler_combobox);
            UpdateCompilerLabels();
            general_inputs.push_back(m_compiler_row);
            apply_funcs.push_back([](bool) {
                if (Settings::IsConfiguringGlobal()) {
                    Settings::values.use_storm_tier2_compiler.SetGlobal(true);
                }
                Settings::values.use_storm_tier2_compiler.SetValue(true);
            });
            continue;
        }
        auto* widget = [&]() {
            if (setting->Id() == Settings::values.custom_cpu_clock_mhz.Id()) {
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
                   setting->Id() == Settings::values.custom_cpu_clock_mhz.Id() ||
                   setting->Id() == Settings::values.nx2_cpu_topology.Id()) {
            if (setting->Id() == Settings::values.cpu_clock.Id()) {
                cpu_clock_combobox = widget->combobox;
                if (cpu_clock_combobox) {
                    connect(cpu_clock_combobox, QOverload<int>::of(&QComboBox::currentIndexChanged),
                            this, [this](int) { UpdateCustomCpuClockState(); });
                }
            } else if (setting->Id() == Settings::values.custom_cpu_clock_mhz.Id()) {
                custom_cpu_clock_widget = widget;
                custom_cpu_clock_spinbox = widget->spinbox;
                if (custom_cpu_clock_spinbox) {
                    custom_cpu_clock_spinbox->setRange(510, 2600);
                }
            }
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
    UpdateCustomCpuClockState();
}

void ConfigureCpu::UpdateCustomCpuClockState() {
    bool is_custom = Settings::values.cpu_clock.GetValue() == Settings::CpuClock::Custom;
    if (cpu_clock_combobox && cpu_clock_combobox->currentIndex() >= 0) {
        const QVariant item_data = cpu_clock_combobox->currentData();
        const u32 val = item_data.isValid()
                            ? item_data.toUInt()
                            : static_cast<u32>(cpu_clock_combobox->currentIndex());
        is_custom = (static_cast<Settings::CpuClock>(val) == Settings::CpuClock::Custom);
    }
    if (custom_cpu_clock_widget) {
        custom_cpu_clock_widget->setEnabled(is_custom);
    }
    if (custom_cpu_clock_spinbox) {
        custom_cpu_clock_spinbox->setEnabled(is_custom);
    }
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

void ConfigureCpu::UpdateCompilerLabels() {
    if (!m_compiler_label || !m_compiler_combobox) {
        return;
    }
    m_compiler_label->setText(StormLangStorm11(
        QStringLiteral("Компилятор"),
        QStringLiteral("Compiler"),
        QStringLiteral("Compiler"),
        QStringLiteral("Compilateur"),
        QStringLiteral("编译器"),
        QStringLiteral("컴파일러"),
        QStringLiteral("コンパイラ"),
        QStringLiteral("Compilador"),
        QStringLiteral("Compilatore"),
        QStringLiteral("Compilador"),
        QStringLiteral("कंपाइलर")));
    const QString tip = StormLangStorm11(
        QStringLiteral("STORM COMPILER - оптимизирующий компилятор ARM64 без накладных расходов: объединяет горячие участки кода в суперблоки JIT, оптимизирует инструкции ARMv8.3 PAC/BTI и ускоряет чтение системных таймеров CNTVCT_EL0 для Nintendo Switch и Nintendo Switch 2."),
        QStringLiteral("STORM COMPILER - zero-overhead ARM64 optimizing compiler: merges hot code paths into JIT superblocks, canonicalizes ARMv8.3 PAC/BTI instructions, and accelerates CNTVCT_EL0 timer reads for Nintendo Switch and Nintendo Switch 2."),
        QStringLiteral("STORM COMPILER - verlustfreier ARM64-Optimierungscompiler: fasst heisse Codepfade in JIT-Superbloecke zusammen, optimiert ARMv8.3-PAC/BTI-Befehle und beschleunigt CNTVCT_EL0-Timerabfragen fuer Nintendo Switch und Nintendo Switch 2."),
        QStringLiteral("STORM COMPILER - compilateur optimiseur ARM64 sans surcout : fusionne les chemins chauds en superblocs JIT, optimise les instructions ARMv8.3 PAC/BTI et accelere les lectures du compteur CNTVCT_EL0 pour Nintendo Switch et Nintendo Switch 2."),
        QStringLiteral("STORM COMPILER - 零开销 ARM64 优化编译器：将热点代码合并为 JIT 超块，优化 ARMv8.3 PAC/BTI 指令并加速 Nintendo Switch 与 Nintendo Switch 2 的 CNTVCT_EL0 计时器读取。"),
        QStringLiteral("STORM COMPILER - 오버헤드 없는 ARM64 최적화 컴파일러: 핫 코드 경로를 JIT 슈퍼블록으로 병합하고 ARMv8.3 PAC/BTI 명령을 최적화하며 Nintendo Switch 및 Nintendo Switch 2의 CNTVCT_EL0 타이머 읽기를 가속합니다."),
        QStringLiteral("STORM COMPILER - ゼロオーバーヘッド ARM64 最適化コンパイラ: ホットコードパスを JIT スーパーブロックに統合し、ARMv8.3 PAC/BTI 命令を最適化して Nintendo Switch および Nintendo Switch 2 の CNTVCT_EL0 タイマー読み取りを高速化します。"),
        QStringLiteral("STORM COMPILER - compilador optimizador ARM64 sin sobrecarga: fusiona rutas activas en superbloques JIT, optimiza instrucciones ARMv8.3 PAC/BTI y acelera la lectura del temporizador CNTVCT_EL0 para Nintendo Switch y Nintendo Switch 2."),
        QStringLiteral("STORM COMPILER - compilatore ottimizzatore ARM64 a zero overhead: unisce i percorsi critici in superblocchi JIT, ottimizza le istruzioni ARMv8.3 PAC/BTI e accelera la lettura del timer CNTVCT_EL0 per Nintendo Switch e Nintendo Switch 2."),
        QStringLiteral("STORM COMPILER - compilador otimizador ARM64 sem sobrecarga: agrupa caminhos quentes em superblocos JIT, otimiza instrucoes ARMv8.3 PAC/BTI e acelera leituras do temporizador CNTVCT_EL0 para Nintendo Switch e Nintendo Switch 2."),
        QStringLiteral("STORM COMPILER - शून्य-ओवरहेड ARM64 ऑप्टिमाइजिंग कंपाइलर: हॉट कोड पथों को JIT सुपरब्लॉक में मर्ज करता है, ARMv8.3 PAC/BTI निर्देशों को अनुकूलित करता है और Nintendo Switch तथा Nintendo Switch 2 के लिए CNTVCT_EL0 टाइमर पठन को तेज़ करता है।"));
    if (m_compiler_row) {
        m_compiler_row->setToolTip(tip);
    }
    m_compiler_label->setToolTip(tip);
    m_compiler_combobox->setToolTip(tip);
    m_compiler_combobox->setItemData(0, tip, Qt::ToolTipRole);
}

void ConfigureCpu::RetranslateUI() {
    ui->retranslateUi(this);
    UpdateCompilerLabels();
}
