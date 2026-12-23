// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <functional>
#include <QDialog>
#include <QString>

class QCheckBox;
class QLabel;
class QPushButton;
class QSlider;
class QWidget;

class PostProcessingDialog : public QDialog {
    Q_OBJECT

public:
    explicit PostProcessingDialog(QWidget* parent = nullptr, bool per_game_mode = false);
    ~PostProcessingDialog() override = default;

    /// Returns how many of the 12 stackable post-processing effects differ from their neutral default.
    static int CountActiveEffects();

    /// Returns the name of the matching built-in preset, or empty string if customized.
    static QString DetectActivePresetKey();

signals:
    void SettingsChanged();

protected:
    void changeEvent(QEvent* event) override;

private:
    struct EffectRow {
        QCheckBox* toggle{nullptr};
        QSlider* slider{nullptr};
        QLabel* value_label{nullptr};
        QLabel* title_label{nullptr};
        QLabel* desc_label{nullptr};
        int last_active_value{0};
    };

    void BuildUi();
    void ApplyThemeStylesheet();
    void SyncFromSettings();
    void UpdatePresetChipStates();
    void UpdateSummaryLabel();
    void UpdateEffectControlsEnabled();
    void ApplyPreset(int preset_index);
    void ResetAllEffects();
    void WriteEffectValue(int effect_index, int value);
    int ReadEffectValue(int effect_index) const;
    QString FormatEffectValue(int effect_index, int value) const;

    bool m_per_game_mode{false};
    bool m_updating_ui{false};

    QCheckBox* m_master_toggle{nullptr};
    QLabel* m_summary_label{nullptr};
    QPushButton* m_reset_btn{nullptr};
    QPushButton* m_close_btn{nullptr};
    std::array<QPushButton*, 5> m_preset_buttons{};
    std::array<EffectRow, 12> m_effects{};
};
