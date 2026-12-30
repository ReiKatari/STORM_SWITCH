// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "storm_switch/common/storm_icons.h"
#include "storm_switch/configuration/shared_widget.h"

#include "core/hle/service/game_fix_database.h"
#include "qt_common/config/setting_impact_table.h"
#include "qt_common/config/uisettings.h"

#include <algorithm>
#include <functional>
#include <limits>
#include <typeindex>
#include <typeinfo>
#include <unordered_map>
#include <utility>
#include <vector>

#include <QAbstractButton>
#include <QAbstractSlider>
#include <QBoxLayout>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QIcon>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QLocale>
#include <QObject>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QSizePolicy>
#include <QSlider>
#include <QSpinBox>
#include <QValidator>
#include <QVariant>
#include <QtCore/qglobal.h>
#include <QtCore/qobjectdefs.h>
#include <fmt/core.h>
#include <qglobal.h>
#include <qnamespace.h>

#include "common/assert.h"
#include "common/common_types.h"
#include "common/logging.h"
#include "common/settings.h"
#include "common/settings_common.h"
#include "qt_common/config/shared_translation.h"
#include "qt_common/qt_compat.h"

namespace ConfigurationShared {

static SettingChangeCallback s_setting_change_cb = nullptr;
static std::unordered_map<uintptr_t, SettingChangeCallback> s_setting_change_listeners;
static std::vector<Widget*> s_active_widgets;
static std::unordered_map<uintptr_t, std::function<void()>> s_reload_callbacks;

void SetGlobalSettingChangeCallback(SettingChangeCallback cb) {
    s_setting_change_cb = std::move(cb);
}

void RegisterGlobalSettingChangeCallback(uintptr_t id, SettingChangeCallback cb) {
    s_setting_change_listeners[id] = std::move(cb);
}

void UnregisterGlobalSettingChangeCallback(uintptr_t id) {
    s_setting_change_listeners.erase(id);
}

void NotifyGlobalSettingChanged() {
    if (s_setting_change_cb) {
        s_setting_change_cb();
    }
    auto listeners = s_setting_change_listeners;
    for (auto& [id, cb] : listeners) {
        if (cb && s_setting_change_listeners.contains(id)) {
            cb();
        }
    }
}

void RegisterReloadCallback(uintptr_t id, std::function<void()> cb) {
    s_reload_callbacks[id] = std::move(cb);
}

void UnregisterReloadCallback(uintptr_t id) {
    s_reload_callbacks.erase(id);
}

void ReloadAllActiveWidgets() {
    static bool s_is_reloading = false;
    if (s_is_reloading) {
        return;
    }
    s_is_reloading = true;
    auto active_copy = s_active_widgets;
    for (auto* w : active_copy) {
        if (w) {
            w->ReloadFromSetting();
        }
    }
    auto callbacks_copy = s_reload_callbacks;
    for (const auto& [id, cb] : callbacks_copy) {
        if (cb) {
            cb();
        }
    }
    s_is_reloading = false;
}

void RetranslateAllActiveWidgets() {
    auto active_copy = s_active_widgets;
    for (auto* w : active_copy) {
        if (w) {
            w->RetranslateUI();
        }
    }
}

static u64 s_current_per_game_title_id = 0;
void SetCurrentPerGameTitleId(u64 id) {
    s_current_per_game_title_id = id;
}
u64 GetCurrentPerGameTitleId() {
    return s_current_per_game_title_id;
}

static int restore_button_count = 0;

static std::string RelevantDefault(const Settings::BasicSetting& setting) {
    return Settings::IsConfiguringGlobal() ? setting.DefaultToString() : setting.ToStringGlobal();
}

static std::string RelevantCurrentValue(const Settings::BasicSetting& setting) {
    return (Settings::IsConfiguringGlobal() && setting.Switchable())
               ? setting.ToStringGlobal()
               : setting.ToString();
}

static QString DefaultSuffix(QWidget* parent, Settings::BasicSetting& setting) {
    const auto tr = [parent](const char* text, const char* context) {
        return parent->tr(text, context);
    };

    if ((setting.Specialization() & Settings::SpecializationAttributeMask) ==
        Settings::Specialization::Percentage) {
        std::string context{fmt::format("{} percentage (e.g. 50%)", setting.GetLabel())};
        return tr("%", context.c_str());
    }

    return default_suffix;
}

QPushButton* Widget::CreateRestoreGlobalButton(bool using_global, QWidget* parent) {
    restore_button_count++;

    const QIcon icon = StormIcons::Get(StormIcons::IconId::Refresh, 14);
    QPushButton* restore_button = new QPushButton(icon, QString(), parent);
    restore_button->setIconSize(QSize(14, 14));
    restore_button->setObjectName(QStringLiteral("RestoreButton%1").arg(restore_button_count));
    restore_button->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);

    // Workaround for dark theme causing min-width to be much larger than 0
    restore_button->setStyleSheet(
        QStringLiteral("QAbstractButton#%1 { min-width: 0px }").arg(restore_button->objectName()));

    QSizePolicy sp_retain = restore_button->sizePolicy();
    sp_retain.setRetainSizeWhenHidden(true);
    restore_button->setSizePolicy(sp_retain);

    restore_button->setEnabled(!using_global);
    restore_button->setVisible(!using_global);

    return restore_button;
}

QLabel* Widget::CreateLabel(const QString& text) {
    QLabel* qt_label = new QLabel(text, this->parent);
    qt_label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    qt_label->setMinimumWidth(0);
    qt_label->setMinimumHeight(24);
    qt_label->setAttribute(Qt::WA_TranslucentBackground, true);
    qt_label->setProperty("hvFieldLabel", true);
    QFont lf = qt_label->font();
    lf.setBold(true);
    qt_label->setFont(lf);
    return qt_label;
}

QWidget* Widget::CreateCheckBox(Settings::BasicSetting* bool_setting, const QString& label,
                                std::function<std::string()>& serializer,
                                std::function<void()>& restore_func,
                                const std::function<void()>& touch) {
    checkbox = new QCheckBox(label, this);
    checkbox->setMinimumHeight(22);
    checkbox->setAttribute(Qt::WA_TranslucentBackground, true);
    checkbox->setCheckState(RelevantCurrentValue(*bool_setting) == "true" ? Qt::CheckState::Checked
                                                               : Qt::CheckState::Unchecked);
    checkbox->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    if (!bool_setting->Save() && !Settings::IsConfiguringGlobal() && runtime_lock) {
        checkbox->setEnabled(false);
    }

    serializer = [this]() {
        return checkbox->checkState() == Qt::CheckState::Checked ? "true" : "false";
    };

    restore_func = [this, bool_setting]() {
        checkbox->setCheckState(RelevantDefault(*bool_setting) == "true" ? Qt::Checked
                                                                         : Qt::Unchecked);
    };

    reload_func = [this, bool_setting]() {
        const bool blocked = checkbox->blockSignals(true);
        checkbox->setCheckState(RelevantCurrentValue(*bool_setting) == "true" ? Qt::Checked : Qt::Unchecked);
        checkbox->blockSignals(blocked);
    };

    checkbox->connect(checkbox, &QCheckBox::stateChanged, [bool_setting](int state) {
        if (Settings::IsConfiguringGlobal()) {
            bool_setting->SetGlobal(true);
            bool_setting->LoadString(state == Qt::Checked ? "true" : "false");
            NotifyGlobalSettingChanged();
        }
    });

    if (!Settings::IsConfiguringGlobal()) {
        checkbox->connect(checkbox, &QCheckBox::clicked, [touch]() { touch(); });
    }

    return checkbox;
}

QWidget* Widget::CreateCombobox(std::function<std::string()>& serializer,
                                std::function<void()>& restore_func,
                                const std::function<void()>& touch) {
    const auto type = setting.EnumIndex();

    combobox = new QComboBox(this);
    combobox->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    combobox->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combobox->setMinimumContentsLength(8);
    combobox->setMinimumWidth(0);
    combobox->setMinimumHeight(26);

    if (combobox_enumerations.contains(type)) {
        const auto& enumeration = combobox_enumerations.at(type);
        for (const auto& [id, name] : enumeration) {
            combobox->addItem(name, static_cast<uint>(id));
        }
    } else {
        return combobox;
    }

    const auto find_index = [this](u32 value) -> int {
        int idx = combobox->findData(static_cast<uint>(value));
        if (idx >= 0) {
            return idx;
        }
        if (value < static_cast<u32>(combobox->count())) {
            return static_cast<int>(value);
        }
        return combobox->count() > 0 ? 0 : -1;
    };

    const u32 setting_value = std::strtoul(RelevantCurrentValue(setting).c_str(), nullptr, 0);
    combobox->setCurrentIndex(find_index(setting_value));

    serializer = [this]() {
        int current = combobox->currentIndex();
        if (current >= 0) {
            QVariant data = combobox->itemData(current);
            if (data.isValid()) {
                return std::to_string(data.toUInt());
            }
            return std::to_string(current);
        }
        return std::string{};
    };

    restore_func = [this, find_index]() {
        const u32 global_value = std::strtoul(RelevantDefault(setting).c_str(), nullptr, 0);
        combobox->setCurrentIndex(find_index(global_value));
    };

    reload_func = [this, find_index]() {
        const u32 current_setting_value = std::strtoul(RelevantCurrentValue(setting).c_str(), nullptr, 0);
        const bool blocked = combobox->blockSignals(true);
        combobox->setCurrentIndex(find_index(current_setting_value));
        combobox->blockSignals(blocked);
    };

    combobox->connect(combobox, QOverload<int>::of(&QComboBox::currentIndexChanged), [this](int current) {
        if (current >= 0 && Settings::IsConfiguringGlobal()) {
            setting.SetGlobal(true);
            QVariant data = combobox->itemData(current);
            if (data.isValid()) {
                setting.LoadString(std::to_string(data.toUInt()));
            } else {
                setting.LoadString(std::to_string(current));
            }
            NotifyGlobalSettingChanged();
        }
    });

    if (!Settings::IsConfiguringGlobal()) {
        combobox->connect(combobox, QOverload<int>::of(&QComboBox::activated),
                          [touch]() { touch(); });
    }

    return combobox;
}

QWidget* Widget::CreateRadioGroup(std::function<std::string()>& serializer,
                                  std::function<void()>& restore_func,
                                  const std::function<void()>& touch) {
    const auto type = setting.EnumIndex();

    QWidget* group = new QWidget(this);
    QHBoxLayout* layout = new QHBoxLayout(group);
    layout->setContentsMargins(0, 0, 0, 0);
    group->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    const ComboboxTranslations* enumeration{nullptr};
    if (combobox_enumerations.contains(type)) {
        enumeration = &combobox_enumerations.at(type);
        for (const auto& [id, name] : *enumeration) {
            QRadioButton* radio_button = new QRadioButton(name, group);
            layout->addWidget(radio_button);
            radio_buttons.push_back({id, radio_button});
        }
    } else {
        return group;
    }

    const auto get_selected = [this]() -> int {
        for (const auto& [id, button] : radio_buttons) {
            if (button->isChecked()) {
                return id;
            }
        }
        return -1;
    };

    const auto set_index = [this](u32 value) {
        for (const auto& [id, button] : radio_buttons) {
            button->setChecked(id == value);
        }
    };

    const u32 setting_value = std::strtoul(RelevantCurrentValue(setting).c_str(), nullptr, 0);
    set_index(setting_value);

    serializer = [get_selected]() {
        int current = get_selected();
        return std::to_string(current);
    };

    restore_func = [this, set_index]() {
        const u32 global_value = std::strtoul(RelevantDefault(setting).c_str(), nullptr, 0);
        set_index(global_value);
    };

    reload_func = [this, set_index]() {
        const u32 val = std::strtoul(RelevantCurrentValue(setting).c_str(), nullptr, 0);
        set_index(val);
    };

    for (const auto& [id, button] : radio_buttons) {
        button->connect(button, &QRadioButton::toggled, [this, serializer](bool checked) {
            if (checked && Settings::IsConfiguringGlobal()) {
                setting.SetGlobal(true);
                setting.LoadString(serializer());
                NotifyGlobalSettingChanged();
            }
        });
    }

    if (!Settings::IsConfiguringGlobal()) {
        for (const auto& [id, button] : radio_buttons)
            button->connect(button, &QAbstractButton::clicked, [touch]() { touch(); });
    }

    return group;
}

QWidget* Widget::CreateLineEdit(std::function<std::string()>& serializer,
                                std::function<void()>& restore_func,
                                const std::function<void()>& touch, bool managed) {
    const QString text = QString::fromStdString(RelevantCurrentValue(setting));
    line_edit = new QLineEdit(this);
    line_edit->setText(text);
    line_edit->setMinimumHeight(26);
    line_edit->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    serializer = [this]() { return line_edit->text().toStdString(); };

    if (!managed) {
        return line_edit;
    }

    restore_func = [this]() {
        line_edit->setText(QString::fromStdString(RelevantDefault(setting)));
    };

    reload_func = [this]() {
        const bool blocked = line_edit->blockSignals(true);
        line_edit->setText(QString::fromStdString(RelevantCurrentValue(setting)));
        line_edit->blockSignals(blocked);
    };

    line_edit->connect(line_edit, &QLineEdit::editingFinished, [this, serializer]() {
        if (Settings::IsConfiguringGlobal()) {
            setting.SetGlobal(true);
            setting.LoadString(serializer());
            NotifyGlobalSettingChanged();
        }
    });

    if (!Settings::IsConfiguringGlobal()) {
        line_edit->connect(line_edit, &QLineEdit::textChanged, [touch]() { touch(); });
    }

    return line_edit;
}

static void CreateIntSlider(Settings::BasicSetting& setting, bool reversed, float multiplier,
                            QLabel* feedback, const QString& use_format, QSlider* slider,
                            std::function<std::string()>& serializer,
                            std::function<void()>& restore_func,
                            std::function<void()>& reload_func) {
    const int max_val = std::strtol(setting.MaxVal().c_str(), nullptr, 0);
    const bool is_fsr = (setting.GetLabel() == "fsr_sharpening_slider");
    const bool eff_reversed = is_fsr ? false : reversed;
    const float eff_mult = is_fsr ? ((max_val > 100) ? 0.5f : 1.0f) : multiplier;

    const auto update_feedback = [=](int value) {
        int present = (eff_reversed ? max_val - value : value) * eff_mult + 0.5f;
        feedback->setText(use_format.arg(QVariant::fromValue(present).value<QString>()));
    };

    slider->connect(slider, &QAbstractSlider::valueChanged, update_feedback);
    update_feedback(std::strtol(RelevantCurrentValue(setting).c_str(), nullptr, 0));

    slider->setMinimum(std::strtol(setting.MinVal().c_str(), nullptr, 0));
    slider->setMaximum(max_val);
    slider->setValue(std::strtol(RelevantCurrentValue(setting).c_str(), nullptr, 0));

    serializer = [slider]() { return std::to_string(slider->value()); };
    restore_func = [slider, &setting]() {
        slider->setValue(std::strtol(RelevantDefault(setting).c_str(), nullptr, 0));
    };
    reload_func = [slider, &setting]() {
        const bool blocked = slider->blockSignals(true);
        slider->setValue(std::strtol(RelevantCurrentValue(setting).c_str(), nullptr, 0));
        slider->blockSignals(blocked);
    };

    slider->connect(slider, &QAbstractSlider::valueChanged, [&setting, serializer](int) {
        if (Settings::IsConfiguringGlobal()) {
            setting.SetGlobal(true);
            setting.LoadString(serializer());
            NotifyGlobalSettingChanged();
        }
    });
}

static void CreateFloatSlider(Settings::BasicSetting& setting, bool reversed, float multiplier,
                              QLabel* feedback, const QString& use_format, QSlider* slider,
                              std::function<std::string()>& serializer,
                              std::function<void()>& restore_func,
                              std::function<void()>& reload_func) {
    const float max_val = std::strtof(setting.MaxVal().c_str(), nullptr);
    const float min_val = std::strtof(setting.MinVal().c_str(), nullptr);
    const float use_multiplier =
        multiplier == default_multiplier ? default_float_multiplier : multiplier;

    const auto update_feedback = [=](float value) {
        int present = (reversed ? max_val - value : value) + 0.5f;
        feedback->setText(use_format.arg(QVariant::fromValue(present).value<QString>()));
    };

    slider->connect(slider, &QAbstractSlider::valueChanged, update_feedback);
    update_feedback(std::strtof(RelevantCurrentValue(setting).c_str(), nullptr));

    slider->setMinimum(min_val * use_multiplier);
    slider->setMaximum(max_val * use_multiplier);
    slider->setValue(std::strtof(RelevantCurrentValue(setting).c_str(), nullptr) * use_multiplier);

    serializer = [slider, use_multiplier]() {
        return std::to_string(slider->value() / use_multiplier);
    };
    restore_func = [slider, &setting, use_multiplier]() {
        slider->setValue(std::strtof(RelevantDefault(setting).c_str(), nullptr) * use_multiplier);
    };
    reload_func = [slider, &setting, use_multiplier]() {
        const bool blocked = slider->blockSignals(true);
        slider->setValue(std::strtof(RelevantCurrentValue(setting).c_str(), nullptr) * use_multiplier);
        slider->blockSignals(blocked);
    };

    slider->connect(slider, &QAbstractSlider::valueChanged, [&setting, serializer](int) {
        if (Settings::IsConfiguringGlobal()) {
            setting.SetGlobal(true);
            setting.LoadString(serializer());
            NotifyGlobalSettingChanged();
        }
    });
}

QWidget* Widget::CreateSlider(bool reversed, float multiplier, const QString& given_suffix,
                              std::function<std::string()>& serializer,
                              std::function<void()>& restore_func,
                              const std::function<void()>& touch) {
    if (!setting.Ranged()) {
        LOG_ERROR(Frontend, "\"{}\" is not a ranged setting, but a slider was requested.",
                  setting.GetLabel());
        return nullptr;
    }

    QWidget* container = new QWidget(this);
    QHBoxLayout* layout = new QHBoxLayout(container);

    slider = new QSlider(Qt::Horizontal, this);
    QLabel* feedback = new QLabel(this);

    container->setObjectName(QStringLiteral("StormSliderContainer"));
    container->setAttribute(Qt::WA_TranslucentBackground, true);
    const bool eff_reversed =
        (setting.GetLabel() == "fsr_sharpening_slider") ? false : reversed;
    slider->setProperty("stormReversed", eff_reversed);
    feedback->setMinimumWidth(44);
    feedback->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    feedback->setAttribute(Qt::WA_TranslucentBackground, true);
    layout->setSpacing(10);
    layout->addWidget(slider, 1);
    layout->addWidget(feedback, 0);

    container->setMinimumHeight(28);
    container->setMinimumWidth(0);
    container->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);

    layout->setContentsMargins(0, 0, 4, 0);

    QString suffix = given_suffix == default_suffix ? DefaultSuffix(this, setting) : given_suffix;

    const QString use_format = QStringLiteral("%1").append(suffix);

    if (setting.IsIntegral()) {
        CreateIntSlider(setting, reversed, multiplier, feedback, use_format, slider, serializer,
                        restore_func, reload_func);
    } else {
        CreateFloatSlider(setting, reversed, multiplier, feedback, use_format, slider, serializer,
                          restore_func, reload_func);
    }

    slider->setInvertedAppearance(eff_reversed);

    if (!Settings::IsConfiguringGlobal()) {
        slider->connect(slider, &QAbstractSlider::actionTriggered, [touch]() { touch(); });
    }

    return container;
}

class StormSpinBox : public QSpinBox {
public:
    using QSpinBox::QSpinBox;

    QString textFromValue(int val) const override {
        QString s = QString::number(val);
        int pos = s.length() - 3;
        const int min_pos = (val < 0) ? 2 : 1;
        while (pos >= min_pos) {
            s.insert(pos, QLatin1Char(' '));
            pos -= 3;
        }
        return s;
    }

    int valueFromText(const QString& text) const override {
        QString clean = text;
        clean.remove(QLatin1Char(' '));
        clean.remove(QChar(ushort(0x00A0)));
        clean.remove(QChar(ushort(0x202F)));
        if (!prefix().isEmpty() && clean.startsWith(prefix())) {
            clean.remove(0, prefix().length());
        }
        if (!suffix().isEmpty() && clean.endsWith(suffix())) {
            clean.chop(suffix().length());
        }
        return clean.trimmed().toInt();
    }

    QValidator::State validate(QString& input, int& pos) const override {
        QString clean = input;
        clean.remove(QLatin1Char(' '));
        clean.remove(QChar(ushort(0x00A0)));
        clean.remove(QChar(ushort(0x202F)));
        if (!prefix().isEmpty() && clean.startsWith(prefix())) {
            clean.remove(0, prefix().length());
        }
        if (!suffix().isEmpty() && clean.endsWith(suffix())) {
            clean.chop(suffix().length());
        }
        clean = clean.trimmed();
        if (clean.isEmpty() || clean == QStringLiteral("-") || clean == QStringLiteral("+")) {
            return QValidator::Intermediate;
        }
        bool ok = false;
        int val = clean.toInt(&ok);
        if (!ok) {
            return QValidator::Invalid;
        }
        if (val >= minimum() && val <= maximum()) {
            return QValidator::Acceptable;
        }
        return QValidator::Intermediate;
    }

    void fixup(QString& input) const override {
        QString clean = input;
        clean.remove(QLatin1Char(' '));
        clean.remove(QChar(ushort(0x00A0)));
        clean.remove(QChar(ushort(0x202F)));
        if (!prefix().isEmpty() && clean.startsWith(prefix())) {
            clean.remove(0, prefix().length());
        }
        if (!suffix().isEmpty() && clean.endsWith(suffix())) {
            clean.chop(suffix().length());
        }
        clean = clean.trimmed();
        bool ok = false;
        int val = clean.toInt(&ok);
        if (ok) {
            val = std::clamp(val, minimum(), maximum());
            input = prefix() + textFromValue(val) + suffix();
        }
    }
};

QWidget* Widget::CreateSpinBox(const QString& given_suffix,
                               std::function<std::string()>& serializer,
                               std::function<void()>& restore_func,
                               const std::function<void()>& touch) {
    const auto min_val = std::strtol(setting.MinVal().c_str(), nullptr, 0);
    const auto max_val = std::strtol(setting.MaxVal().c_str(), nullptr, 0);
    const auto default_val = std::strtol(RelevantCurrentValue(setting).c_str(), nullptr, 0);

    QString suffix = given_suffix == default_suffix ? DefaultSuffix(this, setting) : given_suffix;

    spinbox = new StormSpinBox(this);
    spinbox->setRange(min_val, max_val);
    spinbox->setValue(default_val);
    spinbox->setSuffix(suffix);
    spinbox->setMinimumHeight(26);
    spinbox->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    serializer = [this]() { return std::to_string(spinbox->value()); };

    restore_func = [this]() {
        auto value{std::strtol(RelevantDefault(setting).c_str(), nullptr, 0)};
        spinbox->setValue(value);
    };

    reload_func = [this]() {
        const bool blocked = spinbox->blockSignals(true);
        spinbox->setValue(std::strtol(RelevantCurrentValue(setting).c_str(), nullptr, 0));
        spinbox->blockSignals(blocked);
    };

    spinbox->connect(spinbox, QOverload<int>::of(&QSpinBox::valueChanged), [this, serializer](int) {
        if (Settings::IsConfiguringGlobal()) {
            setting.SetGlobal(true);
            setting.LoadString(serializer());
            NotifyGlobalSettingChanged();
        }
    });

    if (!Settings::IsConfiguringGlobal()) {
        spinbox->connect(spinbox, QOverload<int>::of(&QSpinBox::valueChanged), [this, touch]() {
            if (spinbox->value() != std::strtol(setting.ToStringGlobal().c_str(), nullptr, 0)) {
                touch();
            }
        });
    }

    return spinbox;
}

QWidget* Widget::CreateDoubleSpinBox(const QString& given_suffix,
                                     std::function<std::string()>& serializer,
                                     std::function<void()>& restore_func,
                                     const std::function<void()>& touch) {
    const auto min_val = std::strtod(setting.MinVal().c_str(), nullptr);
    const auto max_val = std::strtod(setting.MaxVal().c_str(), nullptr);
    const auto default_val = std::strtod(RelevantCurrentValue(setting).c_str(), nullptr);

    QString suffix = given_suffix == default_suffix ? DefaultSuffix(this, setting) : given_suffix;

    double_spinbox = new QDoubleSpinBox(this);
    double_spinbox->setRange(min_val, max_val);
    double_spinbox->setValue(default_val);
    double_spinbox->setSuffix(suffix);
    double_spinbox->setMinimumHeight(26);
    double_spinbox->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    serializer = [this]() { return fmt::format("{:f}", double_spinbox->value()); };

    restore_func = [this]() {
        auto value{std::strtod(RelevantDefault(setting).c_str(), nullptr)};
        double_spinbox->setValue(value);
    };

    reload_func = [this]() {
        const bool blocked = double_spinbox->blockSignals(true);
        double_spinbox->setValue(std::strtod(RelevantCurrentValue(setting).c_str(), nullptr));
        double_spinbox->blockSignals(blocked);
    };

    double_spinbox->connect(
        double_spinbox, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [this, serializer](double) {
            if (Settings::IsConfiguringGlobal()) {
                setting.SetGlobal(true);
                setting.LoadString(serializer());
                NotifyGlobalSettingChanged();
            }
        });

    if (!Settings::IsConfiguringGlobal()) {
        double_spinbox->connect(
            double_spinbox, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [this, touch]() {
                if (double_spinbox->value() !=
                    std::strtod(setting.ToStringGlobal().c_str(), nullptr)) {
                    touch();
                }
            });
    }

    return double_spinbox;
}

QWidget* Widget::CreateHexEdit(std::function<std::string()>& serializer,
                               std::function<void()>& restore_func,
                               const std::function<void()>& touch) {
    auto* data_component = CreateLineEdit(serializer, restore_func, touch, false);
    if (data_component == nullptr) {
        return nullptr;
    }

    auto to_hex = [=](const std::string& input) {
        return QString::fromStdString(
            fmt::format("{:08x}", std::strtoul(input.c_str(), nullptr, 0)));
    };

    QRegularExpressionValidator* regex = new QRegularExpressionValidator(
        QRegularExpression{QStringLiteral("^[0-9a-fA-F]{0,8}$")}, line_edit);

    const QString default_val = to_hex(RelevantCurrentValue(setting));

    line_edit->setText(default_val);
    line_edit->setMaxLength(8);
    line_edit->setValidator(regex);

    auto hex_to_dec = [this]() -> std::string {
        return std::to_string(std::strtoul(line_edit->text().toStdString().c_str(), nullptr, 16));
    };

    serializer = [hex_to_dec]() { return hex_to_dec(); };

    restore_func = [this, to_hex]() { line_edit->setText(to_hex(RelevantDefault(setting))); };

    reload_func = [this, to_hex]() {
        const bool blocked = line_edit->blockSignals(true);
        line_edit->setText(to_hex(RelevantCurrentValue(setting)));
        line_edit->blockSignals(blocked);
    };

    line_edit->connect(line_edit, &QLineEdit::editingFinished, [this, serializer]() {
        if (Settings::IsConfiguringGlobal()) {
            setting.SetGlobal(true);
            setting.LoadString(serializer());
            NotifyGlobalSettingChanged();
        }
    });

    if (!Settings::IsConfiguringGlobal()) {
        line_edit->connect(line_edit, &QLineEdit::textChanged, [touch]() { touch(); });
    }

    return line_edit;
}

QWidget* Widget::CreateDateTimeEdit(bool disabled, bool restrict,
                                    std::function<std::string()>& serializer,
                                    std::function<void()>& restore_func,
                                    const std::function<void()>& touch) {
    const long long current_time = QDateTime::currentSecsSinceEpoch();
    const s64 the_time =
        disabled ? current_time : std::strtoll(RelevantCurrentValue(setting).c_str(), nullptr, 0);
    const auto default_val = QDateTime::fromSecsSinceEpoch(the_time);

    date_time_edit = new QDateTimeEdit(this);
    date_time_edit->setDateTime(default_val);
    date_time_edit->setMinimumDateTime(QDateTime::fromSecsSinceEpoch(0));
    date_time_edit->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    date_time_edit->setMinimumHeight(32);

    serializer = [this]() { return std::to_string(date_time_edit->dateTime().toSecsSinceEpoch()); };

    auto get_clear_val = [this, restrict, current_time]() {
        return QDateTime::fromSecsSinceEpoch([this, restrict, current_time]() {
            if (restrict && checkbox != nullptr && checkbox->checkState() == Qt::Checked) {
                return std::strtoll(RelevantDefault(setting).c_str(), nullptr, 0);
            }
            return current_time;
        }());
    };

    restore_func = [this, get_clear_val]() { date_time_edit->setDateTime(get_clear_val()); };

    reload_func = [this, disabled]() {
        const long long cur_time = QDateTime::currentSecsSinceEpoch();
        const s64 t = disabled ? cur_time : std::strtoll(RelevantCurrentValue(setting).c_str(), nullptr, 0);
        const bool blocked = date_time_edit->blockSignals(true);
        date_time_edit->setDateTime(QDateTime::fromSecsSinceEpoch(t));
        date_time_edit->blockSignals(blocked);
    };

    date_time_edit->connect(
        date_time_edit, &QDateTimeEdit::dateTimeChanged, [this, serializer](const QDateTime&) {
            if (Settings::IsConfiguringGlobal()) {
                setting.SetGlobal(true);
                setting.LoadString(serializer());
                NotifyGlobalSettingChanged();
            }
        });

    if (!Settings::IsConfiguringGlobal()) {
        date_time_edit->connect(date_time_edit, &QDateTimeEdit::editingFinished,
                                [this, get_clear_val, touch]() {
                                    if (date_time_edit->dateTime() != get_clear_val()) {
                                        touch();
                                    }
                                });
    }

    return date_time_edit;
}

void Widget::SetupComponent(const QString& label, std::function<void()>& load_func, bool managed,
                            RequestType request, float multiplier,
                            Settings::BasicSetting* other_setting, const QString& suffix) {
    created = true;
    const auto type_id = setting.TypeId();

    setMinimumHeight(38);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);

    QHBoxLayout* layout = new QHBoxLayout(this);
    layout->setContentsMargins(2, 3, 4, 3);

    if (other_setting == nullptr && setting.PairedSetting() != nullptr &&
        (setting.PairedSetting()->Specialization() & Settings::SpecializationTypeMask) ==
            Settings::Specialization::Paired) {
        other_setting = setting.PairedSetting();
    }

    const bool require_checkbox = other_setting != nullptr && other_setting->TypeId() == "bool";
    if (other_setting != nullptr && other_setting->TypeId() != "bool") {
        LOG_WARNING(
            Frontend,
            "Extra setting \"{}\" specified but is not bool, refusing to create checkbox for it.",
            other_setting->GetLabel());
    }

    std::function<std::string()> checkbox_serializer = []() -> std::string { return {}; };
    std::function<void()> checkbox_restore_func = []() {};

    std::function<void()> touch = []() {};
    std::function<std::string()> serializer = []() -> std::string { return {}; };
    std::function<void()> restore_func = []() {};

    QWidget* data_component{nullptr};

    request = [&]() {
        if (request != RequestType::Default) {
            return request;
        }
        switch (setting.Specialization() & Settings::SpecializationTypeMask) {
        case Settings::Specialization::Default:
            return RequestType::Default;
        case Settings::Specialization::Time:
            return RequestType::DateTimeEdit;
        case Settings::Specialization::Hex:
            return RequestType::HexEdit;
        case Settings::Specialization::RuntimeList:
            managed = false;
            [[fallthrough]];
        case Settings::Specialization::List:
            return RequestType::ComboBox;
        case Settings::Specialization::Scalar:
            return RequestType::Slider;
        case Settings::Specialization::Countable:
            return RequestType::SpinBox;
        case Settings::Specialization::Radio:
            return RequestType::RadioGroup;
        default:
            break;
        }
        return request;
    }();

    if (!Settings::IsConfiguringGlobal() && managed) {
        restore_button = CreateRestoreGlobalButton(setting.UsingGlobal(), this);

        touch = [this]() {
            LOG_DEBUG(Frontend, "Enabling custom setting for \"{}\"", setting.GetLabel());
            restore_button->setEnabled(true);
            restore_button->setVisible(true);
        };
    }

    paired_other_setting = other_setting;
    std::function<void()> lhs_reload_func = nullptr;

    const auto lang_val = UISettings::values.language.GetValue();
    const bool is_ru = lang_val.empty()
                           ? QLocale::system().name().startsWith(QStringLiteral("ru"))
                           : lang_val.rfind("ru", 0) == 0;
    const auto* impact = ConfigurationShared::GetSettingImpact(setting.GetLabel());
    const QString impact_tip = impact ? ConfigurationShared::FormatImpactTooltip(*impact, is_ru) : QString();

    bool is_profile_override = false;
    if (s_current_per_game_title_id != 0 && !Settings::IsConfiguringGlobal()) {
        const auto* profile = Core::GameFixDatabase::GetProfile(s_current_per_game_title_id);
        if (profile && profile->ini_settings.find(setting.GetLabel()) != profile->ini_settings.end()) {
            is_profile_override = true;
        }
    }

    QString final_tooltip = impact_tip;
    if (is_profile_override) {
        const QString override_tip = is_ru ?
            QStringLiteral("<b>Задано профилем игры</b>") :
            QStringLiteral("<b>Configured by Game Fix Profile</b>");
        if (final_tooltip.isEmpty()) {
            final_tooltip = override_tip;
        } else {
            final_tooltip = override_tip + QStringLiteral("<br><br>") + final_tooltip;
        }
    }

    QString display_label = label;
    if (!final_tooltip.isEmpty()) {
        setToolTip(final_tooltip);
    }
    if (is_profile_override && restore_button) {
        restore_button->setEnabled(true);
        restore_button->setVisible(true);
        restore_button->setToolTip(is_ru ?
            QStringLiteral("Сбросить индивидуальное переопределение профиля игры") :
            QStringLiteral("Revert game fix profile override to global"));
    }
    if (require_checkbox) {
        QString check_label = label;
        if (check_label.trimmed().isEmpty() && other_setting && translations.contains(other_setting->Id())) {
            check_label = translations.at(other_setting->Id()).first;
        }
        if (check_label.trimmed().isEmpty() && translations.contains(setting.Id())) {
            check_label = translations.at(setting.Id()).first;
        }
        if (check_label.trimmed().isEmpty()) {
            std::string fallback = other_setting ? other_setting->GetLabel() : setting.GetLabel();
            check_label = QString::fromStdString(fallback);
        }
        check_label = check_label.trimmed();
        if (check_label.endsWith(QLatin1Char(':'))) {
            check_label.chop(1);
            check_label = check_label.trimmed();
        }
        QWidget* lhs =
            CreateCheckBox(other_setting, check_label, checkbox_serializer, checkbox_restore_func, touch);
        lhs_checkbox = qobject_cast<QCheckBox*>(lhs);
        layout->addWidget(lhs, 1);
        lhs_reload_func = reload_func;
        reload_func = nullptr;
    } else if (type_id != "bool") {
        label_widget = CreateLabel(display_label);
        layout->addWidget(label_widget, 1);
    }

    if (type_id == "bool") {
        if (!require_checkbox) {
            setProperty("stormBoolCard", true);
            setAttribute(Qt::WA_StyledBackground, true);
            layout->setContentsMargins(10, 4, 10, 4);
        }
        data_component = CreateCheckBox(&setting, display_label, serializer, restore_func, touch);
    } else if (type_id == "string") {
        switch (request) {
        case RequestType::Default:
        case RequestType::LineEdit:
            data_component = CreateLineEdit(serializer, restore_func, touch);
            break;
        case RequestType::ComboBox:
            data_component = CreateCombobox(serializer, restore_func, touch);
            break;
        default:
            data_component = nullptr;
            break;
        }
    } else if (setting.IsEnum()) {
        if (request == RequestType::RadioGroup) {
            data_component = CreateRadioGroup(serializer, restore_func, touch);
        } else {
            data_component = CreateCombobox(serializer, restore_func, touch);
        }
    } else if (setting.IsIntegral()) {
        switch (request) {
        case RequestType::Slider:
        case RequestType::ReverseSlider: {
            const bool rev = (request == RequestType::ReverseSlider) &&
                             (setting.Id() != Settings::values.fsr_sharpening_slider.Id());
            data_component = CreateSlider(rev, multiplier, suffix,
                                          serializer, restore_func, touch);
            break;
        }
        case RequestType::Default:
        case RequestType::LineEdit:
            data_component = CreateLineEdit(serializer, restore_func, touch);
            break;
        case RequestType::DateTimeEdit:
            data_component = CreateDateTimeEdit(other_setting->ToString() != "true", true,
                                                serializer, restore_func, touch);
            break;
        case RequestType::SpinBox:
            data_component = CreateSpinBox(suffix, serializer, restore_func, touch);
            break;
        case RequestType::HexEdit:
            data_component = CreateHexEdit(serializer, restore_func, touch);
            break;
        case RequestType::ComboBox:
            data_component = CreateCombobox(serializer, restore_func, touch);
            break;
        default:
            data_component = nullptr;
            break;
        }
    } else if (setting.IsFloatingPoint()) {
        switch (request) {
        case RequestType::Default:
        case RequestType::SpinBox:
            data_component = CreateDoubleSpinBox(suffix, serializer, restore_func, touch);
            break;
        case RequestType::Slider:
        case RequestType::ReverseSlider: {
            const bool rev = (request == RequestType::ReverseSlider) &&
                             (setting.Id() != Settings::values.fsr_sharpening_slider.Id());
            data_component = CreateSlider(rev, multiplier, suffix,
                                          serializer, restore_func, touch);
            break;
        }
        default:
            data_component = nullptr;
            break;
        }
    }

    if (data_component == nullptr) {
        LOG_ERROR(Frontend, "Failed to create widget for \"{}\"", setting.GetLabel());
        created = false;
        return;
    }

    if (lhs_reload_func) {
        auto rhs_reload = reload_func;
        reload_func = [lhs_reload_func, rhs_reload]() {
            if (lhs_reload_func) {
                lhs_reload_func();
            }
            if (rhs_reload) {
                rhs_reload();
            }
        };
    }

    layout->addWidget(data_component, 1);

    retranslate_func = [this]() {
        const int id = setting.Id();
        if (label_widget && translations.contains(id)) {
            label_widget->setText(translations.at(id).first);
        }
        if (lhs_checkbox) {
            QString paired_text;
            if (paired_other_setting && translations.contains(paired_other_setting->Id())) {
                paired_text = translations.at(paired_other_setting->Id()).first.trimmed();
            }
            if (!paired_text.isEmpty()) {
                lhs_checkbox->setText(paired_text);
            } else if (translations.contains(id) && !translations.at(id).first.trimmed().isEmpty()) {
                lhs_checkbox->setText(translations.at(id).first);
            }
        }
        if (checkbox && setting.TypeId() == "bool" && translations.contains(id)) {
            checkbox->setText(translations.at(id).first);
        }
        if (combobox && setting.IsEnum()) {
            const auto type = setting.EnumIndex();
            if (combobox_enumerations.contains(type)) {
                const auto& enumeration = combobox_enumerations.at(type);
                const bool blocked = combobox->blockSignals(true);
                for (u32 i = 0; i < enumeration.size() && i < static_cast<u32>(combobox->count()); ++i) {
                    combobox->setItemText(i, enumeration.at(i).second);
                    combobox->setItemData(i, static_cast<uint>(enumeration.at(i).first));
                }
                combobox->blockSignals(blocked);
            }
        }
        if (setting.IsEnum() && !radio_buttons.empty()) {
            const auto type = setting.EnumIndex();
            if (combobox_enumerations.contains(type)) {
                const auto& enumeration = combobox_enumerations.at(type);
                for (auto& [val, rb] : radio_buttons) {
                    for (const auto& [item_id, item_name] : enumeration) {
                        if (item_id == val && rb) {
                            rb->setText(item_name);
                            break;
                        }
                    }
                }
            }
        }
        const auto cur_lang = UISettings::values.language.GetValue();
        const bool cur_ru = cur_lang.empty()
                                ? QLocale::system().name().startsWith(QStringLiteral("ru"))
                                : cur_lang.rfind("ru", 0) == 0;
        const auto* impact = ConfigurationShared::GetSettingImpact(setting.GetLabel());
        QString final_tooltip =
            impact ? ConfigurationShared::FormatImpactTooltip(*impact, cur_ru) : QString();
        if (final_tooltip.isEmpty() && translations.contains(id)) {
            final_tooltip = translations.at(id).second;
        }
        if (s_current_per_game_title_id != 0 && !Settings::IsConfiguringGlobal()) {
            const auto* profile = Core::GameFixDatabase::GetProfile(s_current_per_game_title_id);
            if (profile && profile->ini_settings.find(setting.GetLabel()) != profile->ini_settings.end()) {
                const QString override_tip =
                    cur_ru ? QStringLiteral("<b>Задано профилем игры</b>")
                           : QStringLiteral("<b>Configured by Game Fix Profile</b>");
                final_tooltip = final_tooltip.isEmpty()
                                    ? override_tip
                                    : (override_tip + QStringLiteral("<br><br>") + final_tooltip);
            }
        }
        if (!final_tooltip.isEmpty()) {
            this->setToolTip(final_tooltip);
        }
        if (restore_button && s_current_per_game_title_id != 0 && !Settings::IsConfiguringGlobal()) {
            const auto* profile = Core::GameFixDatabase::GetProfile(s_current_per_game_title_id);
            if (profile && profile->ini_settings.find(setting.GetLabel()) != profile->ini_settings.end()) {
                restore_button->setToolTip(
                    cur_ru ? QStringLiteral("Сбросить индивидуальное переопределение профиля игры")
                           : QStringLiteral("Revert game fix profile override to global"));
            }
        }
    };

    if (!managed) {
        return;
    }

    if (Settings::IsConfiguringGlobal()) {
        load_func = [this, serializer, checkbox_serializer, require_checkbox, other_setting]() {
            if (require_checkbox && other_setting != nullptr) {
                other_setting->SetGlobal(true);
                const auto check_str = checkbox_serializer();
                if (!check_str.empty()) {
                    other_setting->LoadString(check_str);
                }
            }
            setting.SetGlobal(true);
            const auto ser_str = serializer();
            if (!ser_str.empty()) {
                setting.LoadString(ser_str);
            }
        };
    } else {
        layout->addWidget(restore_button);

        restore_button->connect(restore_button, &QAbstractButton::clicked,
                                [this, restore_func, checkbox_restore_func](bool) {
                                    LOG_DEBUG(Frontend, "Restore global state for \"{}\"",
                                              setting.GetLabel());

                                    restore_button->setEnabled(false);
                                    restore_button->setVisible(false);

                                    checkbox_restore_func();
                                    restore_func();
                                });

        load_func = [this, serializer, require_checkbox, checkbox_serializer, other_setting]() {
            bool using_global = !restore_button->isEnabled();
            setting.SetGlobal(using_global);
            if (!using_global) {
                const auto ser_str = serializer();
                if (!ser_str.empty()) {
                    setting.LoadString(ser_str);
                }
            }
            if (require_checkbox) {
                other_setting->SetGlobal(using_global);
                if (!using_global) {
                    const auto check_str = checkbox_serializer();
                    if (!check_str.empty()) {
                        other_setting->LoadString(check_str);
                    }
                }
            }
        };
    }

    if (other_setting != nullptr) {
        const auto reset = [restore_func, data_component](int state) {
            data_component->setEnabled(state == Qt::Checked);
            if (state != Qt::Checked) {
                restore_func();
            }
        };
        connect(checkbox, &QCheckBox::STATE_CHANGED, reset);
        reset(checkbox->checkState());
    }
}

bool Widget::Valid() const {
    return created;
}

Widget::~Widget() {
    std::erase(s_active_widgets, this);
}

void Widget::ReloadFromSetting() {
    if (reload_func) {
        reload_func();
    }
    if (!Settings::IsConfiguringGlobal() && restore_button != nullptr) {
        const bool using_global = setting.UsingGlobal();
        restore_button->setEnabled(!using_global);
        restore_button->setVisible(!using_global);
    }
}

void Widget::RetranslateUI() {
    if (retranslate_func) {
        retranslate_func();
    }
}

Widget::Widget(Settings::BasicSetting* setting_, const TranslationMap& translations_,
               const ComboboxTranslationMap& combobox_translations_, QWidget* parent_,
               bool runtime_lock_, std::vector<std::function<void(bool)>>& apply_funcs_,
               RequestType request, bool managed, float multiplier,
               Settings::BasicSetting* other_setting, const QString& suffix)
    : QWidget(parent_), parent{parent_}, translations{translations_},
      combobox_enumerations{combobox_translations_}, setting{*setting_}, apply_funcs{apply_funcs_},
      runtime_lock{runtime_lock_} {
    setObjectName(QStringLiteral("StormSettingRow"));
    if (!Settings::IsConfiguringGlobal() && !setting.Switchable()) {
        LOG_DEBUG(Frontend, "\"{}\" is not switchable, skipping...", setting.GetLabel());
        return;
    }

    if (setting.Id() == Settings::values.current_program_id.Id() ||
        setting.GetLabel() == "current_program_id") {
        LOG_DEBUG(Frontend, "Explicitly skipping internal setting \"current_program_id\"");
        return;
    }

    const int id = setting.Id();

    const auto [label, tooltip] = [&]() {
        const auto& setting_label = setting.GetLabel();
        if (translations.contains(id)) {
            return std::pair{translations.at(id).first, translations.at(id).second};
        }
        LOG_WARNING(Frontend, "Translation table lacks entry for \"{}\"", setting_label);
        return std::pair{QString::fromStdString(setting_label), QString()};
    }();

    if (label == QString()) {
        LOG_DEBUG(Frontend, "Translation table has empty entry for \"{}\", skipping...",
                  setting.GetLabel());
        return;
    }

    std::function<void()> load_func = []() {};

    SetupComponent(label, load_func, managed, request, multiplier, other_setting, suffix);

    if (!created) {
        LOG_WARNING(Frontend, "No widget was created for \"{}\"", setting.GetLabel());
        return;
    }

    apply_funcs.push_back([load_func](bool /*powered_on*/) {
        load_func();
    });

    bool enable = runtime_lock || setting.RuntimeModifiable();
    if (setting.Switchable() && Settings::IsConfiguringGlobal() && !runtime_lock) {
        enable &= setting.UsingGlobal();
    }

    this->setEnabled(enable);

    this->setToolTip(tooltip);

    s_active_widgets.push_back(this);
}

Builder::Builder(QWidget* parent_, bool runtime_lock_)
    : translations{InitializeTranslations(parent_)},
      combobox_translations{ComboboxEnumeration(parent_)}, parent{parent_},
      runtime_lock{runtime_lock_} {}

Builder::~Builder() = default;

static bool IsAndroidOnly(const Settings::BasicSetting& setting) {
    const std::string& label = setting.GetLabel();
    return label == "emulate_bgr565" ||
           label == "enable_panvk_magenta_fix" ||
           label == "enable_panvk_gbuffer_fix" ||
           label == "enable_panvk_foliage_fix" ||
           label == "enable_flush_memory";
}

Widget* Builder::BuildWidget(Settings::BasicSetting* setting,
                             std::vector<std::function<void(bool)>>& apply_funcs,
                             RequestType request, bool managed, float multiplier,
                             Settings::BasicSetting* other_setting, const QString& suffix) const {
    if (IsAndroidOnly(*setting)) {
        return nullptr;
    }

    if (!Settings::IsConfiguringGlobal() && !setting->Switchable()) {
        return nullptr;
    }

    if (setting->Specialization() == Settings::Specialization::Paired) {
        LOG_DEBUG(Frontend, "\"{}\" has specialization Paired: ignoring", setting->GetLabel());
        return nullptr;
    }

    return new Widget(setting, *translations, *combobox_translations, parent, runtime_lock,
                      apply_funcs, request, managed, multiplier, other_setting, suffix);
}

Widget* Builder::BuildWidget(Settings::BasicSetting* setting,
                             std::vector<std::function<void(bool)>>& apply_funcs,
                             Settings::BasicSetting* other_setting, RequestType request,
                             const QString& suffix) const {
    return BuildWidget(setting, apply_funcs, request, true, 1.0f, other_setting, suffix);
}

void Builder::ReloadTranslations() {
    auto new_trans = InitializeTranslations(parent);
    if (translations && new_trans) {
        *translations = std::move(*new_trans);
    }
    auto new_enums = ComboboxEnumeration(parent);
    if (combobox_translations && new_enums) {
        *combobox_translations = std::move(*new_enums);
    }
}

const ComboboxTranslationMap& Builder::ComboboxTranslations() const {
    return *combobox_translations;
}

} // namespace ConfigurationShared
