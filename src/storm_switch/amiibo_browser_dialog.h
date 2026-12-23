// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>
#include <vector>
#include <QDialog>
#include <QList>
#include <QMap>
#include <QSet>
#include <QStringList>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPixmap>
#include <QPointer>
#include <QString>
#include <QTimer>

namespace Core {
class System;
}

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QTextEdit;
class QProgressBar;

struct AmiiboEntry {
    QString character;
    QString name;
    QString game_series;
    QString amiibo_series;
    QString type;
    QString head;
    QString tail;
    QString image_url;
    QString release_na;
    QString release_jp;
    QString release_eu;
    QList<QString> switch_games;
};

struct AmiiboRewardInfo {
    QString category;
    QString icon_emoji;
    QString item_name;
    QString description;
};

class AmiiboBrowserDialog : public QDialog {
    Q_OBJECT

public:
    explicit AmiiboBrowserDialog(QWidget* parent, Core::System& system, const QString& initial_game_hint = {});
    ~AmiiboBrowserDialog() override;

    static AmiiboRewardInfo GetRewardForGame(const AmiiboEntry& entry, const QString& game_name);

signals:
    void AmiiboSelectedForLoading(const QString& file_path);
    void AmiiboRemoveRequested();

private slots:
    void OnListLoaded();
    void OnSearchFilterChanged();
    void OnTargetGameChanged(int index);
    void OnItemSelected(QListWidgetItem* current, QListWidgetItem* previous);
    void OnSaveAmiiboClicked();
    void OnLoadAmiiboClicked();
    void OnDisconnectAmiiboClicked();
    void OnOpenAmiiboFolderClicked();
    void OnRefreshClicked();

private:
    void SetupUi();
    void FetchAmiiboDatabase(bool force_refresh = false);
    void ParseDatabaseJson(const QByteArray& json_data);
    void PopulateSeriesFilter();
    void ApplyFilters();
    void DisplayAmiiboDetails(const AmiiboEntry& entry);
    void UpdateRewardCard(const AmiiboEntry& entry);
    void FetchImage(const QString& image_url, QLabel* target_label);
    QString GenerateAndSaveAmiiboBin(const AmiiboEntry& entry);

    Core::System& m_system;
    QNetworkAccessManager* m_network_mgr{nullptr};
    QPointer<QNetworkReply> m_active_db_reply;
    QTimer* m_db_watchdog{nullptr};
    int m_db_request_gen{0};
    bool m_is_closing{false};
    std::vector<AmiiboEntry> m_all_amiibos;
    std::vector<int> m_filtered_indices;
    QMap<QString, QPixmap> m_image_cache;
    QString m_initial_game_hint;

    // UI elements
    QLineEdit* m_search_edit{nullptr};
    QComboBox* m_series_combo{nullptr};
    QPushButton* m_fav_filter_btn{nullptr};
    QPushButton* m_recent_filter_btn{nullptr};
    QPushButton* m_toggle_fav_btn{nullptr};
    QSet<QString> m_favorites;
    QStringList m_recent_ids;
    QComboBox* m_type_combo{nullptr};
    QComboBox* m_target_game_combo{nullptr};
    QListWidget* m_amiibo_list{nullptr};
    QLabel* m_status_label{nullptr};
    QProgressBar* m_progress_bar{nullptr};

    // Inspector
    QLabel* m_image_label{nullptr};
    QLabel* m_name_label{nullptr};
    QLabel* m_series_label{nullptr};
    QLabel* m_game_series_label{nullptr};
    QLabel* m_type_label{nullptr};
    QLabel* m_id_label{nullptr};
    QLabel* m_status_badge{nullptr};

    // Game Specific Reward Card
    QWidget* m_reward_card{nullptr};
    QLabel* m_reward_category_badge{nullptr};
    QLabel* m_reward_name_label{nullptr};
    QLabel* m_reward_desc_label{nullptr};

    QTextEdit* m_games_text{nullptr};
    QPushButton* m_save_btn{nullptr};
    QPushButton* m_load_btn{nullptr};
    QPushButton* m_disconnect_btn{nullptr};
    QPushButton* m_open_folder_btn{nullptr};
    QPushButton* m_refresh_btn{nullptr};
};
