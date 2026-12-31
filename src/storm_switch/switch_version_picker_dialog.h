// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>
#include <QString>

class QCheckBox;
class QPushButton;

class SwitchVersionPickerDialog : public QDialog {
    Q_OBJECT

public:
    enum class Choice : int {
        Cancel = -1,
        Switch1 = 0,
        Switch2 = 1,
    };

    explicit SwitchVersionPickerDialog(const QString& game_title, const QString& file_path,
                                       bool recommended_switch2, QWidget* parent = nullptr);

    [[nodiscard]] Choice SelectedChoice() const noexcept {
        return m_choice;
    }
    [[nodiscard]] bool ShouldRememberChoice() const noexcept;

private:
    Choice m_choice = Choice::Cancel;
    QCheckBox* m_remember_check = nullptr;
    QPushButton* m_switch1_btn = nullptr;
    QPushButton* m_switch2_btn = nullptr;
};
