// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/post_processing_dialog.h"

#include <algorithm>
#include <array>
#include <QCheckBox>
#include <QCoreApplication>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QVBoxLayout>
#include "common/settings.h"
#include "storm_switch/common/storm_design_engine.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"
#include "storm_switch/configuration/storm_ui_structure_helper.h"

namespace {

constexpr int kEffectCount = 12;
constexpr int kPresetCount = 5;

enum class ValueFormat {
    Percent,
    SignedPercent,
    SignedInt,
    Gamma,
};

struct EffectSpec {
    const char* key;
    const char* title_ru;
    const char* title_en;
    const char* desc_ru;
    const char* desc_en;
    int min_val;
    int max_val;
    int neutral_val;
    int default_enable_val;
    ValueFormat format;
    Settings::SwitchableSetting<int, true>* (*getter)();
};

struct PresetSpec {
    const char* key;
    const char* title_ru;
    const char* title_en;
    bool enables_master;
    std::array<int, kEffectCount> values;
};

constexpr std::array<EffectSpec, kEffectCount> kEffects{{
    {
        "post_proc_sharpening",
        "Резкость (CAS)", "Sharpening (CAS)",
        "Усиливает мелкие детали текстур и контуров с помощью контрастно-адаптивной резкости.",
        "Enhances fine texture and edge detail using contrast-adaptive sharpening.",
        0, 100, 0, 35, ValueFormat::Percent,
        []() { return &Settings::values.post_proc_sharpening; },
    },
    {
        "post_proc_vibrance",
        "Сочность цветов", "Vibrance",
        "Деликатно усиливает приглушённые оттенки без перенасыщения ярких цветов.",
        "Boosts muted colors naturally without oversaturating already vivid tones.",
        -50, 100, 0, 30, ValueFormat::SignedPercent,
        []() { return &Settings::values.post_proc_vibrance; },
    },
    {
        "post_proc_saturation",
        "Насыщенность", "Saturation",
        "Регулирует общую интенсивность цвета от оттенков серого (0%) до сочной палитры (200%).",
        "Controls overall color intensity from grayscale (0%) to rich vividness (200%).",
        0, 200, 100, 125, ValueFormat::Percent,
        []() { return &Settings::values.post_proc_saturation; },
    },
    {
        "post_proc_contrast",
        "Контрастность", "Contrast",
        "Усиливает разделение теней и светов для более глубокого и выразительного кадра.",
        "Separates shadows and highlights for deeper image punch.",
        50, 150, 100, 110, ValueFormat::Percent,
        []() { return &Settings::values.post_proc_contrast; },
    },
    {
        "post_proc_brightness",
        "Яркость", "Brightness",
        "Равномерно смещает общую яркость изображения в светлую или тёмную сторону.",
        "Shifts overall luminance brighter or darker uniformly.",
        -50, 50, 0, 10, ValueFormat::SignedPercent,
        []() { return &Settings::values.post_proc_brightness; },
    },
    {
        "post_proc_gamma",
        "Гамма", "Gamma",
        "Настраивает кривую полутонов без обрезания чистого чёрного и белого.",
        "Adjusts midtone response curve without clipping pure black or white.",
        50, 200, 100, 90, ValueFormat::Gamma,
        []() { return &Settings::values.post_proc_gamma; },
    },
    {
        "post_proc_bloom",
        "Свечение (Bloom)", "Bloom and Glow",
        "Добавляет мягкий атмосферный ореол вокруг ярких источников света и бликов.",
        "Adds soft atmospheric halation around bright highlights and light sources.",
        0, 100, 0, 25, ValueFormat::Percent,
        []() { return &Settings::values.post_proc_bloom; },
    },
    {
        "post_proc_hdr_tonemap",
        "Тональная компрессия HDR", "HDR Tone Mapping",
        "Расширяет воспринимаемый динамический диапазон и смягчает засветы.",
        "Expands perceived dynamic range and compresses harsh highlight blowouts.",
        0, 100, 0, 50, ValueFormat::Percent,
        []() { return &Settings::values.post_proc_hdr_tonemap; },
    },
    {
        "post_proc_temperature",
        "Цветовая температура", "Color Temperature",
        "Смещает баланс белого в более холодные (минус) или тёплые (плюс) тона.",
        "Shifts white balance cooler (negative) or warmer (positive).",
        -50, 50, 0, 15, ValueFormat::SignedInt,
        []() { return &Settings::values.post_proc_temperature; },
    },
    {
        "post_proc_vignette",
        "Виньетирование", "Vignette",
        "Мягко затемняет углы кадра, фокусируя внимание на центре сцены.",
        "Gently darkens screen corners to emphasize focal framing.",
        0, 100, 0, 25, ValueFormat::Percent,
        []() { return &Settings::values.post_proc_vignette; },
    },
    {
        "post_proc_deband",
        "Устранение бандинга", "Debanding",
        "Сглаживает ступенчатые цветовые переходы в небе, тумане и тёмных градиентах.",
        "Smooths visible color banding artifacts in skies, fog, and dark gradients.",
        0, 100, 0, 30, ValueFormat::Percent,
        []() { return &Settings::values.post_proc_deband; },
    },
    {
        "post_proc_scanlines",
        "Линии развёртки (CRT)", "Scanlines",
        "Накладывает деликатные горизонтальные линии ЭЛТ-экрана для ретро-стилистики.",
        "Applies subtle horizontal CRT scanlines for a classic retro display look.",
        0, 100, 0, 35, ValueFormat::Percent,
        []() { return &Settings::values.post_proc_scanlines; },
    },
}};

// Order: sharp, vibrance, saturation, contrast, brightness, gamma, bloom, hdr, temp, vignette, deband, scanlines
constexpr std::array<PresetSpec, kPresetCount> kPresets{{
    {
        "default",
        "По умолчанию", "Default",
        false,
        {0, 0, 100, 100, 0, 100, 0, 0, 0, 0, 0, 0},
    },
    {
        "vivid",
        "Сочный", "Vivid",
        true,
        {15, 45, 130, 108, 4, 96, 15, 20, 5, 0, 10, 0},
    },
    {
        "crisp_hd",
        "Чёткий HD", "Crisp HD",
        true,
        {60, 15, 108, 106, 2, 98, 0, 15, 0, 0, 25, 0},
    },
    {
        "cinematic_hdr",
        "Кино HDR", "Cinematic HDR",
        true,
        {25, 20, 105, 114, -4, 94, 30, 75, 10, 25, 20, 0},
    },
    {
        "retro_crt",
        "Ретро ЭЛТ", "Retro CRT",
        true,
        {10, 10, 112, 110, 0, 106, 20, 10, 12, 35, 0, 55},
    },
}};

} // namespace

PostProcessingDialog::PostProcessingDialog(QWidget* parent, bool per_game_mode)
    : QDialog(parent), m_per_game_mode(per_game_mode) {
    setObjectName(QStringLiteral("PostProcessingDialog"));
    setWindowTitle(StormLang(QStringLiteral("Менеджер эффектов постобработки"),
                             QStringLiteral("Post-Processing Effects Manager")));
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    resize(960, 760);
    setMinimumSize(860, 600);
    StormUI::StructureEngine::InstallEscDismiss(this);

    BuildUi();
    ApplyThemeStylesheet();
    SyncFromSettings();
    int required_w = 960;
    for (auto* btn : m_preset_buttons) {
        if (btn) {
            const int tw = btn->fontMetrics().horizontalAdvance(btn->text()) + 38;
            btn->setMinimumWidth(std::max(btn->minimumWidth(), tw));
        }
    }
    if (auto* bar = findChild<QFrame*>(QStringLiteral("StormPresetBar"))) {
        required_w = std::max(required_w, bar->sizeHint().width() + 56);
    }
    setMinimumWidth(std::max(minimumWidth(), required_w - 60));
    resize(std::max(width(), required_w), height());
    StormDesign::EnsureDialogButtonsFit(this);
}

int PostProcessingDialog::CountActiveEffects() {
    int count = 0;
    for (int i = 0; i < kEffectCount; ++i) {
        const auto* setting = kEffects[static_cast<size_t>(i)].getter();
        if (setting && setting->GetValue() != kEffects[static_cast<size_t>(i)].neutral_val) {
            ++count;
        }
    }
    return count;
}

QString PostProcessingDialog::DetectActivePresetKey() {
    std::array<int, kEffectCount> current{};
    for (int i = 0; i < kEffectCount; ++i) {
        const auto* setting = kEffects[static_cast<size_t>(i)].getter();
        current[static_cast<size_t>(i)] =
            setting ? setting->GetValue() : kEffects[static_cast<size_t>(i)].neutral_val;
    }
    for (const auto& preset : kPresets) {
        if (preset.values == current) {
            return QString::fromLatin1(preset.key);
        }
    }
    return {};
}

void PostProcessingDialog::BuildUi() {
    auto* root_layout = new QVBoxLayout(this);
    root_layout->setContentsMargins(16, 16, 16, 14);
    root_layout->setSpacing(12);

    // Header card with master toggle and summary
    auto* header_card = new QFrame(this);
    header_card->setObjectName(QStringLiteral("StormHeaderCard"));
    auto* header_layout = new QVBoxLayout(header_card);
    header_layout->setContentsMargins(14, 12, 14, 12);
    header_layout->setSpacing(6);

    auto* top_row = new QHBoxLayout();
    top_row->setSpacing(10);

    auto* title_label = new QLabel(StormLang(QStringLiteral("Менеджер эффектов постобработки"),
                                             QStringLiteral("Post-Processing Effects Manager")), header_card);
    title_label->setObjectName(QStringLiteral("PostProcTitleLabel"));
    QFont title_font = title_label->font();
    title_font.setPointSize(13);
    title_font.setBold(true);
    title_label->setFont(title_font);

    m_summary_label = new QLabel(header_card);
    m_summary_label->setObjectName(QStringLiteral("PostProcSummaryLabel"));
    StormDesign::ApplyDynamicProperty(m_summary_label, "stormTone", QStringLiteral("accent"));

    top_row->addWidget(title_label, 1);
    top_row->addWidget(m_summary_label);
    header_layout->addLayout(top_row);

    auto* subtitle_label = new QLabel(
        StormLang(QStringLiteral("Комбинируйте до 12 однопроходных Vulkan-эффектов в реальном времени без пересборки пайплайнов. Все ползунки применяются мгновенно во время игры."),
                  QStringLiteral("Combine up to 12 real-time single-pass Vulkan effects with zero pipeline rebuilds. All sliders update live during gameplay.")),
        header_card);
    subtitle_label->setWordWrap(true);
    subtitle_label->setObjectName(QStringLiteral("PostProcSubtitleLabel"));
    header_layout->addWidget(subtitle_label);

    m_master_toggle = new QCheckBox(StormLang(QStringLiteral("Включить конвейер постобработки"),
                                              QStringLiteral("Enable Post-Processing Pipeline")), header_card);
    m_master_toggle->setObjectName(QStringLiteral("postProcMasterToggle"));
    QFont master_font = m_master_toggle->font();
    master_font.setBold(true);
    m_master_toggle->setFont(master_font);
    connect(m_master_toggle, &QCheckBox::toggled, this, [this](bool checked) {
        if (m_updating_ui) {
            return;
        }
        if (m_per_game_mode) {
            Settings::values.post_proc_enabled.SetGlobal(false);
        }
        Settings::values.post_proc_enabled.SetValue(checked);
        UpdateEffectControlsEnabled();
        UpdateSummaryLabel();
        emit SettingsChanged();
    });
    header_layout->addWidget(m_master_toggle);
    root_layout->addWidget(header_card);

    // Preset bar
    auto* preset_card = new QFrame(this);
    preset_card->setObjectName(QStringLiteral("StormPresetBar"));
    auto* preset_vbox = new QVBoxLayout(preset_card);
    preset_vbox->setContentsMargins(12, 10, 12, 10);
    preset_vbox->setSpacing(8);

    auto* preset_header = new QLabel(StormLang(QStringLiteral("Быстрые пресеты"), QStringLiteral("Quick Presets")), preset_card);
    QFont preset_font = preset_header->font();
    preset_font.setBold(true);
    preset_header->setFont(preset_font);
    preset_vbox->addWidget(preset_header);

    auto* preset_row = new QHBoxLayout();
    preset_row->setSpacing(8);
    int min_preset_row_w = 0;
    for (int i = 0; i < kPresetCount; ++i) {
        const auto& ps = kPresets[static_cast<size_t>(i)];
        auto* btn = new QPushButton(
            StormLang(QString::fromUtf8(ps.title_ru), QString::fromUtf8(ps.title_en)),
            preset_card);
        btn->setObjectName(QStringLiteral("postProcPreset_%1")
                               .arg(QString::fromLatin1(kPresets[static_cast<size_t>(i)].key)));
        btn->setCheckable(true);
        btn->setAutoDefault(false);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Fixed);
        StormDesign::ApplyDynamicProperty(btn, "stormVariant", QStringLiteral("chip"));
        const int text_w = btn->fontMetrics().horizontalAdvance(btn->text()) + 34;
        btn->setMinimumWidth(std::max(104, text_w));
        min_preset_row_w += btn->minimumWidth() + 8;
        connect(btn, &QPushButton::clicked, this, [this, i]() { ApplyPreset(i); });
        m_preset_buttons[static_cast<size_t>(i)] = btn;
        preset_row->addWidget(btn, 1);
    }
    preset_card->setMinimumWidth(min_preset_row_w + 32);
    preset_vbox->addLayout(preset_row);
    root_layout->addWidget(preset_card);

    // Scrollable list of 12 stackable effects
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* list_host = new QWidget(scroll);
    auto* list_layout = new QVBoxLayout(list_host);
    list_layout->setContentsMargins(2, 2, 6, 2);
    list_layout->setSpacing(8);

    for (int i = 0; i < kEffectCount; ++i) {
        const auto& spec = kEffects[static_cast<size_t>(i)];
        auto& row = m_effects[static_cast<size_t>(i)];
        row.last_active_value = spec.default_enable_val;

        auto* card = new QFrame(list_host);
        card->setObjectName(QStringLiteral("StormEffectCard"));
        auto* card_layout = new QVBoxLayout(card);
        card_layout->setContentsMargins(12, 8, 12, 8);
        card_layout->setSpacing(4);

        auto* top = new QHBoxLayout();
        top->setSpacing(8);

        row.toggle = new QCheckBox(
            StormLang(QString::fromUtf8(spec.title_ru), QString::fromUtf8(spec.title_en)), card);
        row.toggle->setObjectName(QStringLiteral("postProcToggle_%1").arg(QString::fromLatin1(spec.key)));
        QFont effect_font = row.toggle->font();
        effect_font.setBold(true);
        row.toggle->setFont(effect_font);

        row.value_label = new QLabel(card);
        row.value_label->setObjectName(QStringLiteral("postProcValue_%1").arg(QString::fromLatin1(spec.key)));
        row.value_label->setMinimumWidth(56);
        row.value_label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        QFont val_font = row.value_label->font();
        val_font.setBold(true);
        row.value_label->setFont(val_font);

        top->addWidget(row.toggle, 1);
        top->addWidget(row.value_label);
        card_layout->addLayout(top);

        row.desc_label = new QLabel(
            StormLang(QString::fromUtf8(spec.desc_ru), QString::fromUtf8(spec.desc_en)), card);
        row.desc_label->setWordWrap(true);
        row.desc_label->setObjectName(QStringLiteral("PostProcEffectDesc"));
        card_layout->addWidget(row.desc_label);

        row.slider = new QSlider(Qt::Horizontal, card);
        row.slider->setObjectName(QStringLiteral("postProcSlider_%1").arg(QString::fromLatin1(spec.key)));
        row.slider->setRange(spec.min_val, spec.max_val);
        row.slider->setSingleStep(1);
        row.slider->setPageStep(5);
        row.slider->setFocusPolicy(Qt::StrongFocus);
        card_layout->addWidget(row.slider);

        connect(row.toggle, &QCheckBox::toggled, this, [this, i](bool checked) {
            if (m_updating_ui) {
                return;
            }
            const auto& eff = kEffects[static_cast<size_t>(i)];
            auto& ui_row = m_effects[static_cast<size_t>(i)];
            int new_val = eff.neutral_val;
            if (checked) {
                new_val = (ui_row.last_active_value != eff.neutral_val)
                              ? ui_row.last_active_value
                              : eff.default_enable_val;
            } else {
                const int cur = ReadEffectValue(i);
                if (cur != eff.neutral_val) {
                    ui_row.last_active_value = cur;
                }
            }
            m_updating_ui = true;
            ui_row.slider->setValue(new_val);
            ui_row.value_label->setText(FormatEffectValue(i, new_val));
            m_updating_ui = false;
            WriteEffectValue(i, new_val);
            UpdatePresetChipStates();
            UpdateSummaryLabel();
            emit SettingsChanged();
        });

        connect(row.slider, &QSlider::valueChanged, this, [this, i](int val) {
            if (m_updating_ui) {
                return;
            }
            const auto& eff = kEffects[static_cast<size_t>(i)];
            auto& ui_row = m_effects[static_cast<size_t>(i)];
            if (val != eff.neutral_val) {
                ui_row.last_active_value = val;
            }
            m_updating_ui = true;
            ui_row.toggle->setChecked(val != eff.neutral_val);
            ui_row.value_label->setText(FormatEffectValue(i, val));
            m_updating_ui = false;
            WriteEffectValue(i, val);
            UpdatePresetChipStates();
            UpdateSummaryLabel();
            emit SettingsChanged();
        });

        list_layout->addWidget(card);
    }

    list_layout->addStretch(1);
    scroll->setWidget(list_host);
    root_layout->addWidget(scroll, 1);

    // Footer buttons
    auto* footer = new QHBoxLayout();
    footer->setSpacing(8);

    m_reset_btn = new QPushButton(StormLang(QStringLiteral("Сбросить всё"), QStringLiteral("Reset All")), this);
    m_reset_btn->setObjectName(QStringLiteral("postProcResetBtn"));
    m_reset_btn->setAutoDefault(false);
    m_reset_btn->setCursor(Qt::PointingHandCursor);
    StormDesign::ApplyDynamicProperty(m_reset_btn, "stormVariant", QStringLiteral("danger"));
    connect(m_reset_btn, &QPushButton::clicked, this, &PostProcessingDialog::ResetAllEffects);

    m_close_btn = new QPushButton(StormLang(QStringLiteral("Закрыть"), QStringLiteral("Close")), this);
    m_close_btn->setObjectName(QStringLiteral("postProcCloseBtn"));
    m_close_btn->setDefault(true);
    m_close_btn->setCursor(Qt::PointingHandCursor);
    StormDesign::ApplyDynamicProperty(m_close_btn, "stormVariant", QStringLiteral("primary"));
    connect(m_close_btn, &QPushButton::clicked, this, &QDialog::accept);

    footer->addWidget(m_reset_btn);
    footer->addStretch(1);
    footer->addWidget(m_close_btn);
    root_layout->addLayout(footer);
}

void PostProcessingDialog::ApplyThemeStylesheet() {
    const auto pal = StormTheme::GetThemePalette();
    QString qss = StormDesign::BuildDialogStylesheet(pal);
    qss += QStringLiteral(
               "QFrame#StormHeaderCard, QFrame#StormPresetBar, QFrame#StormEffectCard {"
               "  background-color: %1;"
               "  border: 1px solid %2;"
               "  border-radius: 8px;"
               "}"
               "QLabel#PostProcSubtitleLabel, QLabel#PostProcEffectDesc {"
               "  color: %3;"
               "  font-size: 11px;"
               "  background: transparent;"
               "}"
               "QLabel#PostProcTitleLabel {"
               "  color: %4;"
               "  background: transparent;"
               "}"
               "QPushButton[stormVariant=\"chip\"] {"
               "  padding: 7px 14px;"
               "  min-height: 32px;"
               "}"
               "QLabel#PostProcSummaryLabel {"
               "  background: transparent;"
               "  font-size: 11px;"
               "  font-weight: 700;"
               "}")
               .arg(pal.card, pal.border, pal.textSecondary, pal.textPrimary);
    StormDesign::SetStyleSheetIfChanged(this, qss);
}

void PostProcessingDialog::SyncFromSettings() {
    m_updating_ui = true;
    const bool master = Settings::values.post_proc_enabled.GetValue();
    if (m_master_toggle) {
        m_master_toggle->setChecked(master);
    }

    for (int i = 0; i < kEffectCount; ++i) {
        const auto& spec = kEffects[static_cast<size_t>(i)];
        auto& row = m_effects[static_cast<size_t>(i)];
        const int val = std::clamp(ReadEffectValue(i), spec.min_val, spec.max_val);
        if (val != spec.neutral_val) {
            row.last_active_value = val;
        }
        row.slider->setValue(val);
        row.toggle->setChecked(val != spec.neutral_val);
        row.value_label->setText(FormatEffectValue(i, val));
    }
    m_updating_ui = false;

    UpdateEffectControlsEnabled();
    UpdatePresetChipStates();
    UpdateSummaryLabel();
}

void PostProcessingDialog::UpdateEffectControlsEnabled() {
    const bool enabled = Settings::values.post_proc_enabled.GetValue();
    for (auto& row : m_effects) {
        if (row.toggle) {
            row.toggle->setEnabled(enabled);
        }
        if (row.slider) {
            row.slider->setEnabled(enabled);
        }
        if (row.value_label) {
            row.value_label->setEnabled(enabled);
        }
        if (row.desc_label) {
            row.desc_label->setEnabled(enabled);
        }
    }
}

void PostProcessingDialog::UpdatePresetChipStates() {
    const QString active_key = DetectActivePresetKey();
    for (int i = 0; i < kPresetCount; ++i) {
        auto* btn = m_preset_buttons[static_cast<size_t>(i)];
        if (!btn) {
            continue;
        }
        const QSignalBlocker blocker(btn);
        btn->setChecked(active_key == QString::fromLatin1(kPresets[static_cast<size_t>(i)].key));
    }
}

void PostProcessingDialog::UpdateSummaryLabel() {
    if (!m_summary_label) {
        return;
    }
    const bool master = Settings::values.post_proc_enabled.GetValue();
    const int active = CountActiveEffects();
    if (!master) {
        m_summary_label->setText(StormLang(QStringLiteral("Отключено"), QStringLiteral("Disabled")));
        StormDesign::ApplyDynamicProperty(m_summary_label, "stormTone", QStringLiteral("warning"));
    } else if (active == 0) {
        m_summary_label->setText(StormLang(QStringLiteral("Активно (0 из 12 эффектов)"), QStringLiteral("Active (0 of 12 effects)")));
        StormDesign::ApplyDynamicProperty(m_summary_label, "stormTone", QStringLiteral("accent"));
    } else {
        m_summary_label->setText(StormLang(QStringLiteral("Активно (%1 из 12 эффектов)"), QStringLiteral("Active (%1 of 12 effects)")).arg(active));
        StormDesign::ApplyDynamicProperty(m_summary_label, "stormTone", QStringLiteral("success"));
    }
}

void PostProcessingDialog::ApplyPreset(int preset_index) {
    if (preset_index < 0 || preset_index >= kPresetCount) {
        return;
    }
    const auto& preset = kPresets[static_cast<size_t>(preset_index)];
    if (m_per_game_mode) {
        Settings::values.post_proc_enabled.SetGlobal(false);
    }
    Settings::values.post_proc_enabled.SetValue(preset.enables_master);
    for (int i = 0; i < kEffectCount; ++i) {
        WriteEffectValue(i, preset.values[static_cast<size_t>(i)]);
    }
    SyncFromSettings();
    emit SettingsChanged();
}

void PostProcessingDialog::ResetAllEffects() {
    if (m_per_game_mode) {
        Settings::values.post_proc_enabled.SetGlobal(false);
    }
    Settings::values.post_proc_enabled.SetValue(false);
    for (int i = 0; i < kEffectCount; ++i) {
        WriteEffectValue(i, kEffects[static_cast<size_t>(i)].neutral_val);
    }
    SyncFromSettings();
    emit SettingsChanged();
}

void PostProcessingDialog::WriteEffectValue(int effect_index, int value) {
    if (effect_index < 0 || effect_index >= kEffectCount) {
        return;
    }
    const auto& spec = kEffects[static_cast<size_t>(effect_index)];
    auto* setting = spec.getter();
    if (!setting) {
        return;
    }
    if (m_per_game_mode) {
        setting->SetGlobal(false);
    }
    setting->SetValue(std::clamp(value, spec.min_val, spec.max_val));
}

int PostProcessingDialog::ReadEffectValue(int effect_index) const {
    if (effect_index < 0 || effect_index >= kEffectCount) {
        return 0;
    }
    const auto& spec = kEffects[static_cast<size_t>(effect_index)];
    const auto* setting = spec.getter();
    return setting ? setting->GetValue() : spec.neutral_val;
}

QString PostProcessingDialog::FormatEffectValue(int effect_index, int value) const {
    if (effect_index < 0 || effect_index >= kEffectCount) {
        return QString::number(value);
    }
    switch (kEffects[static_cast<size_t>(effect_index)].format) {
    case ValueFormat::Percent:
        return QStringLiteral("%1%").arg(value);
    case ValueFormat::SignedPercent:
        return (value > 0 ? QStringLiteral("+%1%") : QStringLiteral("%1%")).arg(value);
    case ValueFormat::SignedInt:
        return (value > 0 ? QStringLiteral("+%1") : QStringLiteral("%1")).arg(value);
    case ValueFormat::Gamma:
        return StormFormat::FloatNumber(static_cast<double>(value) / 100.0, 2);
    }
    return QString::number(value);
}

void PostProcessingDialog::changeEvent(QEvent* event) {
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) {
        ApplyThemeStylesheet();
    }
    QDialog::changeEvent(event);
}
