// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>
#include <QStringList>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QRadioButton;
class QTimer;

class LogViewerDialog : public QDialog {
    Q_OBJECT

public:
    explicit LogViewerDialog(QWidget* parent = nullptr);
    ~LogViewerDialog() override;

private slots:
    void OnFilterChanged(int id);
    void OnComponentChanged(int index);
    void OnSearchTextChanged(const QString& text);
    void OnSearchPrev();
    void OnSearchNext();
    void OnToggleWrap(bool checked);
    void OnToggleAutoTail(bool checked);
    void OnAutoTailTick();
    void OnJumpTop();
    void OnJumpBottom();
    void OnRefreshLog();
    void OnCopyLog();
    void OnExportLog();
    void OnExportBugBundle();
    void OnOpenLogFolder();

private:
    enum FilterType {
        FilterAll = 0,
        FilterErrors = 1,
        FilterWarnings = 2,
        FilterInfo = 3,
    };

    void SetupUI();
    void ApplyStormStyles();
    void LoadLogFile(bool preserve_scroll = false);
    void RebuildComponentList();
    void ApplyFilterAndSearch(bool preserve_scroll = false);
    void StepSearchMatch(bool forward);
    QString FindActiveLogPath() const;
    static QString ExtractComponentName(const QString& line);

    QLabel* title_label{nullptr};
    QLabel* stats_label{nullptr};
    QLabel* match_label{nullptr};
    QLineEdit* search_edit{nullptr};
    QPushButton* search_prev_btn{nullptr};
    QPushButton* search_next_btn{nullptr};
    QComboBox* component_combo{nullptr};
    QCheckBox* auto_tail_check{nullptr};
    QPushButton* wrap_btn{nullptr};
    QPushButton* top_btn{nullptr};
    QPushButton* bottom_btn{nullptr};
    QTimer* auto_tail_timer{nullptr};

    QRadioButton* radio_all{nullptr};
    QRadioButton* radio_errors{nullptr};
    QRadioButton* radio_warnings{nullptr};
    QRadioButton* radio_info{nullptr};
    QButtonGroup* filter_group{nullptr};

    QPlainTextEdit* log_view{nullptr};

    QPushButton* refresh_btn{nullptr};
    QPushButton* copy_btn{nullptr};
    QPushButton* export_btn{nullptr};
    QPushButton* bug_bundle_btn{nullptr};
    QPushButton* open_folder_btn{nullptr};
    QPushButton* close_btn{nullptr};

    QString active_log_path;
    QStringList raw_lines;
    qint64 last_file_size{-1};
    FilterType current_filter{FilterAll};
    int current_match_count{0};
};
