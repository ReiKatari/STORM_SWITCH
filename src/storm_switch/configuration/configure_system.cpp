// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2016 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <chrono>
#include <optional>
#include <vector>

#include <QCheckBox>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QFileDialog>
#include <QGraphicsItem>
#include <QLineEdit>
#include <QMessageBox>
#include <QSpinBox>

#include "common/settings.h"
#include "core/core.h"
#include "qt_common/qt_compat.h"
#include "ui_configure_system.h"
#include "storm_switch/configuration/configuration_shared.h"
#include "storm_switch/configuration/configure_system.h"
#include "storm_switch/configuration/shared_widget.h"

#include <QLocale>
#include "qt_common/config/uisettings.h"

// 20-bit blocklist covering all Settings::Language values (0..19, including Thai=19).
// Allows Russian (bit 8) and European languages on both Americas and Europe so existing configs
// do not show false warnings.
constexpr std::array<u32, 7> LOCALE_BLOCKLIST{
    0b00100011100001100000, // Japan
    0b00000001100001100100, // Americas
    0b00100110100001000010, // Europe
    0b00100110100001000010, // Australia
    0b00000000000000000000, // China
    0b00100111100001000000, // Korea
    0b00100111100001000000, // Taiwan
};

static bool IsValidLocale(u32 region_index, u32 language_index) {
    if (region_index >= LOCALE_BLOCKLIST.size() || language_index >= 20) {
        return false;
    }
    return ((LOCALE_BLOCKLIST.at(region_index) >> language_index) & 1) == 0;
}

ConfigureSystem::ConfigureSystem(Core::System& system_,
                                 std::shared_ptr<std::vector<ConfigurationShared::Tab*>> group_,
                                 const ConfigurationShared::Builder& builder, QWidget* parent)
    : Tab(group_, parent), ui{std::make_unique<Ui::ConfigureSystem>()}, system{system_} {
    ui->setupUi(this);

    const auto posix_time = std::chrono::system_clock::now().time_since_epoch();
    const auto current_time_s =
        std::chrono::duration_cast<std::chrono::seconds>(posix_time).count();
    previous_time = current_time_s + Settings::values.custom_rtc_offset.GetValue();

    Setup(builder);

    const auto locale_check = [this]() { UpdateLocaleWarning(); };

    const auto update_date_offset = [this]() {
        if (!checkbox_rtc->isChecked()) {
            return;
        }
        auto offset = date_rtc_offset->value();
        offset += date_rtc->dateTime().toSecsSinceEpoch() - previous_time;
        previous_time = date_rtc->dateTime().toSecsSinceEpoch();
        date_rtc_offset->setValue(offset);
    };
    const auto update_rtc_date = [this](int _) { UpdateRtcTime(); };

    connect(combo_language, qOverload<int>(&QComboBox::currentIndexChanged), this, locale_check);
    connect(combo_region, qOverload<int>(&QComboBox::currentIndexChanged), this, locale_check);
    connect(checkbox_rtc, qOverload<CHECKSTATE_TYPE>(&QCheckBox::STATE_CHANGED), this,
            update_rtc_date);
    connect(date_rtc_offset, qOverload<int>(&QSpinBox::valueChanged), this, update_rtc_date);
    connect(date_rtc, &QDateTimeEdit::dateTimeChanged, this, update_date_offset);

    ui->label_warn_invalid_locale->setVisible(false);
    locale_check();

    SetConfiguration();
    UpdateRtcTime();
}

ConfigureSystem::~ConfigureSystem() = default;

void ConfigureSystem::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

void ConfigureSystem::UpdateLocaleWarning() {
    if (!combo_region || !combo_language || !ui->label_warn_invalid_locale) {
        return;
    }
    const auto region_index = combo_region->currentIndex();
    const auto language_index = combo_language->currentIndex();
    const bool valid_locale = IsValidLocale(region_index, language_index);
    ui->label_warn_invalid_locale->setVisible(!valid_locale);
    if (!valid_locale) {
        std::string lang = UISettings::values.language.GetValue();
        if (lang.empty()) {
            lang = QLocale::system().name().toStdString();
        }
        QString fmt_str = tr("Warning: \"%1\" is not a valid language for region \"%2\"");
        if (lang.rfind("ru", 0) == 0) {
            fmt_str = QStringLiteral("Внимание: язык «%1» не является стандартным для региона «%2»");
        } else if (lang.rfind("de", 0) == 0) {
            fmt_str = QStringLiteral("Warnung: „%1“ ist keine gültige Sprache für die Region „%2“");
        } else if (lang.rfind("fr", 0) == 0) {
            fmt_str = QStringLiteral("Attention : « %1 » n'est pas une langue valide pour la région « %2 »");
        } else if (lang.rfind("es", 0) == 0) {
            fmt_str = QStringLiteral("Advertencia: \"%1\" no es un idioma válido para la región \"%2\"");
        } else if (lang.rfind("it", 0) == 0) {
            fmt_str = QStringLiteral("Attenzione: \"%1\" non è una lingua valida per la regione \"%2\"");
        } else if (lang.rfind("pt", 0) == 0) {
            fmt_str = QStringLiteral("Aviso: \"%1\" não é um idioma válido para a região \"%2\"");
        } else if (lang.rfind("zh", 0) == 0) {
            fmt_str = QStringLiteral("警告：“%1”不是区域“%2”的有效语言");
        } else if (lang.rfind("ja", 0) == 0) {
            fmt_str = QStringLiteral("警告: 「%1」はリージョン「%2」の有効な言語ではありません");
        } else if (lang.rfind("ko", 0) == 0) {
            fmt_str = QStringLiteral("경고: \"%1\"은(는) \"%2\" 지역에 유효한 언어가 아닙니다");
        } else if (lang.rfind("ar", 0) == 0) {
            fmt_str = QStringLiteral("تحذير: \"%1\" ليست لغة صالحة للمنطقة \"%2\"");
        }
        ui->label_warn_invalid_locale->setText(
            fmt_str.arg(combo_language->currentText()).arg(combo_region->currentText()));
    }
}

void ConfigureSystem::RetranslateUI() {
    ui->retranslateUi(this);
    UpdateLocaleWarning();
}

void ConfigureSystem::Setup(const ConfigurationShared::Builder& builder) {
    auto& core_layout = *ui->core_widget->layout();
    auto& system_layout = *ui->system_widget->layout();

    std::map<u32, QWidget*> core_hold{};
    std::map<u32, QWidget*> system_hold{};

    std::vector<Settings::BasicSetting*> settings;
    auto push = [&settings](auto& list) {
        for (auto setting : list) {
            settings.push_back(setting);
        }
    };

    push(Settings::values.linkage.by_category[Settings::Category::Core]);
    push(Settings::values.linkage.by_category[Settings::Category::System]);

    for (auto setting : settings) {
        if (!Settings::IsConfiguringGlobal() && !setting->Switchable()) {
            continue;
        }

        // Item 17: use_docked_mode shown under Система in both global and per-game

        if (setting->Id() == Settings::values.current_program_id.Id() ||
            setting->GetLabel() == "current_program_id") {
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

        // Keep track of the region_index (and language_index) combobox to validate the selected
        // settings
        if (setting->Id() == Settings::values.region_index.Id()) {
            combo_region = widget->combobox;
        }

        if (setting->Id() == Settings::values.language_index.Id()) {
            combo_language = widget->combobox;
        }

        if (setting->Id() == Settings::values.custom_rtc.Id()) {
            checkbox_rtc = widget->checkbox;
        }

        if (setting->Id() == Settings::values.custom_rtc.Id()) {
            date_rtc = widget->date_time_edit;
        }

        if (setting->Id() == Settings::values.custom_rtc_offset.Id()) {
            date_rtc_offset = widget->spinbox;
            widget->hide();
            continue;
        }

        switch (setting->GetCategory()) {
        case Settings::Category::Core:
            core_hold.emplace(setting->Id(), widget);
            break;
        case Settings::Category::System:
            system_hold.emplace(setting->Id(), widget);
            break;
        default:
            widget->deleteLater();
        }
    }
    for (const auto& [label, widget] : core_hold) {
        auto* w = qobject_cast<ConfigurationShared::Widget*>(widget);
        if (w && w->IsInputOrSelectionControl()) {
            core_layout.addWidget(widget);
        }
    }
    for (const auto& [label, widget] : core_hold) {
        auto* w = qobject_cast<ConfigurationShared::Widget*>(widget);
        if (!w || !w->IsInputOrSelectionControl()) {
            core_layout.addWidget(widget);
        }
    }
    for (const auto& [id, widget] : system_hold) {
        auto* w = qobject_cast<ConfigurationShared::Widget*>(widget);
        if (w && w->IsInputOrSelectionControl()) {
            system_layout.addWidget(widget);
        }
    }
    for (const auto& [id, widget] : system_hold) {
        auto* w = qobject_cast<ConfigurationShared::Widget*>(widget);
        if (!w || !w->IsInputOrSelectionControl()) {
            system_layout.addWidget(widget);
        }
    }
}

void ConfigureSystem::UpdateRtcTime() {
    if (!date_rtc || !date_rtc_offset || !checkbox_rtc) {
        return;
    }
    const auto posix_time = std::chrono::system_clock::now().time_since_epoch();
    previous_time = std::chrono::duration_cast<std::chrono::seconds>(posix_time).count();
    date_rtc_offset->setEnabled(checkbox_rtc->isChecked());

    if (checkbox_rtc->isChecked()) {
        previous_time += date_rtc_offset->value();
    }

    const auto date = QDateTime::fromSecsSinceEpoch(previous_time);
    [[maybe_unused]] const QSignalBlocker blocker(date_rtc);
    date_rtc->setDateTime(date);
}

void ConfigureSystem::SetConfiguration() {
    UpdateRtcTime();
}

void ConfigureSystem::ApplyConfiguration() {
    const bool powered_on = system.IsPoweredOn();
    for (const auto& func : apply_funcs) {
        func(powered_on);
    }
    UpdateRtcTime();
}
