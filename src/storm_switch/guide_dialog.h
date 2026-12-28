// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>

class QLineEdit;
class QTextBrowser;

class GuideDialog final : public QDialog {
    Q_OBJECT

public:
    explicit GuideDialog(QWidget* parent = nullptr);
    ~GuideDialog() override = default;

private:
    void LoadGuideContent();
    void OnSearchTextChanged(const QString& query);

    QLineEdit* m_search_edit{};
    QTextBrowser* m_browser{};
    QString m_full_html;
};
