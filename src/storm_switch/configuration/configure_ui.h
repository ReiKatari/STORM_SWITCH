// SPDX-FileCopyrightText: 2016 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>
#include <QWidget>
#include "common/settings_enums.h"

namespace Core {
class System;
}

class QComboBox;
class QFrame;
class QLabel;
class QPushButton;

namespace Ui {
class ConfigureUi;
}

class ConfigureUi : public QWidget {
    Q_OBJECT

public:
    explicit ConfigureUi(Core::System& system_, QWidget* parent = nullptr);
    ~ConfigureUi() override;

    void ApplyConfiguration();
    void RetranslateUI();

    void UpdateScreenshotInfo(Settings::AspectRatio ratio,
                              Settings::ResolutionSetup resolution_info);

private slots:
    void OnLanguageChanged(int index);
    void OnDesignChanged(int index);
    void OnThemeChanged(int index);
    void OnAccentChanged(int index);
    void OnFontChanged(int index);
    void OnIconPackChanged(int index);

signals:
    void LanguageChanged(const QString& locale);
    void DesignChanged(const QString& design);
    void ThemeChanged(const QString& theme);
    void AccentChanged(const QString& accent);
    void FontChanged(const QString& font);

private:
    void RequestGameListUpdate();

    void SetConfiguration();

    void changeEvent(QEvent*) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

    void InitializeLanguageComboBox();
    void InitializeIconSizeComboBox();
    void InitializeRowComboBoxes();
    void PopulateAllFontsIfNeeded();

    void UpdateFirstRowComboBox(bool init = false);
    void UpdateSecondRowComboBox(bool init = false);

    void UpdateWidthText();
    void BuildAppearancePreview();
    void UpdateAppearancePreview();

    std::unique_ptr<Ui::ConfigureUi> ui;

    Settings::AspectRatio ratio;
    Settings::ResolutionSetup resolution_setting;
    Core::System& system;
    bool m_fonts_fully_populated{false};
    QFrame* m_appearance_preview{};
    QLabel* m_icon_pack_label{};
    QComboBox* m_icon_pack_combobox{};
    QLabel* m_preview_title{};
    QLabel* m_preview_meta{};
    QPushButton* m_preview_primary_btn{};
    QPushButton* m_preview_emerald_btn{};
};
