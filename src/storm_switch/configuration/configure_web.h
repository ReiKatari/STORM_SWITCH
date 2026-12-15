// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2017 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>
#include <QRandomGenerator>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace Ui {
class ConfigureWeb;
}

class ConfigureWeb : public QWidget {
    Q_OBJECT

public:
    explicit ConfigureWeb(QWidget* parent = nullptr);
    ~ConfigureWeb() override;

    void ApplyConfiguration();
    void SetWebServiceConfigEnabled(bool enabled);

private:
    void BuildAdvancedWebControls();
    void ValidateNx2OnlineRedirect();
    void ClearWebCache();
    void TestMirrorsLatency();
    void changeEvent(QEvent* event) override;
    void RetranslateUI();

    void SetConfiguration();

    std::unique_ptr<Ui::ConfigureWeb> ui;
    QRandomGenerator* m_rng;

    QLabel* m_web_api_lbl{nullptr};
    QLineEdit* m_web_api_edit{nullptr};
    QPushButton* m_web_api_reset_btn{nullptr};

    QCheckBox* m_nx2_redirect_enabled{nullptr};
    QLabel* m_nx2_validation_lbl{nullptr};

    QGroupBox* m_mirrors_group{nullptr};
    QLabel* m_mirror_lbl{nullptr};
    QComboBox* m_mirror_combo{nullptr};
    QLabel* m_timeout_lbl{nullptr};
    QSpinBox* m_timeout_spin{nullptr};
    QLabel* m_conns_lbl{nullptr};
    QSpinBox* m_conns_spin{nullptr};
    QCheckBox* m_cache_check{nullptr};
    QPushButton* m_clear_cache_btn{nullptr};
    QPushButton* m_test_mirrors_btn{nullptr};
    QLabel* m_mirrors_status_lbl{nullptr};
    bool m_probe_running{false};

private slots:
    void GenerateToken();
    void VerifyLogin();
};
