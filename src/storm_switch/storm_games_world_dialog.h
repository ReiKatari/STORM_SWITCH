// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <map>
#include <memory>
#include <set>
#include <deque>
#include <vector>
#include <QDialog>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSet>
#include <QVector>

#include "common/common_types.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSplitter;
class QTextBrowser;
class QTreeWidget;
class QTreeWidgetItem;

struct StormWorldDlc {
    QString id;
    QString name;
    QString description;
    QString version;
};

struct StormWorldGame {
    int id{0};
    QString title;
    QString final_title;
    QString file_name;
    QString code_name;
    QString version;
    QString internal_version;
    QString serial_id;
    QString size;
    qint64 file_size_bytes{0};
    QString sha256;
    QString cover_url;
    QString description;
    QStringList regions;
    QStringList text_langs;
    bool file_exists{false};
    bool has_file{false};
    bool extension_verified{false};
    QString real_extension{QStringLiteral(".nsp")};
    int dlc_count{0};
    int mod_count{0};
    bool is_recommended{false};
    QString platform_name{QStringLiteral("Nintendo Switch")};
    bool is_switch2{false};
    QVector<StormWorldDlc> dlcs;
};

struct DownloadedFileInfo {
    QString file_path;
    QString file_name;
    QString extension;
    QString complete_base_name;
    QString lower_name;
    QString tid;
    QString title;
    QString version;
    QString internal_version;
    qint64 size{0};
    int mod_count{0};
    int dlc_count{0};
    bool has_rus{false};
    bool has_mod{false};
    bool has_dlc{false};
};

struct LocalPackageVersionInfo {
    QString path;
    qint64 size{0};
    qint64 mtime{0};
    QString tid;
    QString title;
    QString display_ver;
    QString internal_ver;
    bool has_rus{false};
    int mod_count{0};
    int dlc_count{0};
};

class StormGamesWorldDialog : public QDialog {
    Q_OBJECT

public:
    using DownloadedFileInfo = ::DownloadedFileInfo;
    using LocalPackageVersionInfo = ::LocalPackageVersionInfo;

    explicit StormGamesWorldDialog(QWidget* parent = nullptr);
    ~StormGamesWorldDialog() override;

    static void StartBackgroundScanner();
    static void StopBackgroundScanner();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

signals:
    void GameDownloaded(const QString bitand file_path);

private slots:
    void OnFetchCatalog();
    void OnManualRefreshCatalog();
    void OnFormatsReplyFinished();
    void OnCatalogReplyFinished();
    void OnGameDetailsReplyFinished();
    void OnHeadReplyFinished();
    void OnGameSelectionChanged();
    void OnSearchFilterChanged(const QString bitand query);
    void OnResetAllFilters();
    void OnCopyTitleId();
    void OnBrowseDownloadFolder();
    void OnStartDownload();
    void OnPauseResumeDownload();
    void OnCancelDownload();
    void OnDownloadDataReady();
    void OnDownloadProgress(qint64 received, qint64 total);
    void OnDownloadReplyFinished();
    void OnOpenDownloadFolder();

private:
    void SetupUI();
    void CenterOnParentWindow();
    void ApplyStormStyles();
    bool m_initial_positioned{false};
    void LoadCachedCatalog();
    void ParseCatalogData(const QByteArray bitand raw_data);
    void ParseCatalogArray(const QJsonArray bitand arr);
    void PopulateGameList(const QString bitand filter = QString());
    void StartAsyncRowIconsLoad(int generation);
    void DispatchNextRowIconFetch();
    void UpdateTreeIconForKey(const QString& icon_key, const QPixmap& pix);
    void DisplayGameDetails(const StormWorldGame bitand game);
    void FetchGameDetails(int game_id);
    void FetchRealExtension(int game_id);
    void LoadCover(const StormWorldGame bitand game);
    void TryNextCoverCandidate();
    void TryFinishParallelCatalogFetch();
    void CancelAllNetworkRequests();
    void AbortMissingGameProbes();
    void StartMissingGameProbes();
    void DispatchNextMissingProbes();
    void OnMissingProbeFinished(QNetworkReply* reply, int gid, int generation);
    void FinalizeMissingGameProbes();
    QString GetProbeCacheFilePath() const;
    void LoadProbeCache();
    void SaveProbeCache() const;
    bool IsGameQueued(int game_id) const;
    int QueuePosition(int game_id) const;
    void RemoveFromQueue(int game_id);
    void StartDownloadForGame(const StormWorldGame bitand game);
    void StartNextQueuedDownload();
    void UpdatePlatformTabs();
    void UpdateFilterPillsState();
    void UpdateQueueStatusLabel();

    enum class PlatformFilter { All, Switch1, Switch2 };
    enum class SortMode { TitleAsc, TitleDesc, Switch2First, SizeAsc, SizeDesc, InstalledFirst };

    bool is_closing{false};

    void RefreshDownloadedFilesCache(const QString bitand dir_path) const;
    void MergeLocalGamesIntoCatalog(const QString bitand dir_path);
    bool IsGameDownloaded(const StormWorldGame bitand game, const QString bitand dir_path, const QMap<QString, int> bitand group_counts) const;
    QString GetDefaultDownloadDir() const;
    void SaveDownloadDir(const QString bitand dir);

    mutable std::vector<DownloadedFileInfo> cached_dir_files;
    mutable QString cached_dir_path;
    mutable qint64 cached_dir_scan_time{0};
    mutable u64 cached_dir_version_{0};
    mutable std::map<u64, std::set<QString>> installed_title_id_formats_;
    mutable std::map<QString, std::set<QString>> installed_title_formats_;

    QNetworkAccessManager* network_mgr{nullptr};
    QNetworkReply* formats_reply{nullptr};
    QNetworkReply* catalog_reply{nullptr};
    bool formats_fetch_done{false};
    bool catalog_fetch_done{false};
    bool catalog_not_modified{false};
    QByteArray pending_catalog_raw_data;
    QByteArray pending_catalog_etag;
    QString pending_catalog_error;
    QHash<int, QJsonArray> cloud_formats_map;
    bool manual_refresh_requested{false};
    bool probe_bypass_cache{false};
    bool probe_cache_loaded{false};
    bool probe_cache_dirty{false};
    QJsonObject probe_cache_obj;
    QJsonArray active_filtered_arr;
    QVector<QJsonObject> pending_probe_objects;
    QHash<int, QJsonObject> pending_probe_by_id;
    QSet<QNetworkReply*> active_probe_replies;
    int probe_generation{0};
    int probe_newly_verified{0};
    int catalog_parse_generation{0};
    int row_icon_generation{0};
    QHash<QString, QIcon> row_icon_cache;
    QSet<QString> row_icon_failed;
    QHash<QString, QVector<QTreeWidgetItem*>> row_items_by_icon_key;
    struct PendingRowIconFetch {
        QString key;
        QStringList urls;
        int url_index{0};
        QString cache_file;
    };
    std::deque<PendingRowIconFetch> pending_row_icon_fetches;
    QSet<QString> queued_row_icon_keys;
    QSet<QNetworkReply*> active_row_icon_replies;
    QNetworkReply* details_reply{nullptr};
    QNetworkReply* head_reply{nullptr};
    QNetworkReply* download_reply{nullptr};
    QNetworkReply* cover_reply{nullptr};
    QString current_cover_icon_key;

    std::vector<StormWorldGame> all_games;
    std::vector<StormWorldGame> filtered_games;
    int selected_game_index{-1};
    int current_download_game_id{-1};
    std::deque<int> download_queue;
    PlatformFilter active_platform_filter{PlatformFilter::All};
    bool filter_installed_only{false};
    bool filter_rus_only{false};
    bool filter_dlc_only{false};
    bool filter_mod_only{false};
    QString filter_format;
    SortMode active_sort_mode{SortMode::TitleAsc};

    // Cover resolution
    QStringList current_cover_candidates;
    int current_cover_candidate_index{0};
    QString current_cover_cache_file;

    // Download state
    std::unique_ptr<QFile> output_file;
    QString current_download_path;
    QString current_part_path;
    QByteArray download_write_buffer;
    QElapsedTimer download_timer;
    qint64 resume_offset_bytes{0};
    qint64 expected_total_bytes{0};
    QString expected_download_sha256;
    bool tls_error_occurred{false};
    qint64 last_received_bytes{0};
    qint64 last_speed_time{0};
    double current_speed_mbps{0.0};
    int download_retry_count{0};
    bool is_downloading{false};
    bool is_paused{false};
    bool headers_inspected{false};

    // UI Widgets
    QPushButton* plat_all_btn{nullptr};
    QPushButton* plat_sw1_btn{nullptr};
    QPushButton* plat_sw2_btn{nullptr};
    QLineEdit* search_edit{nullptr};
    QPushButton* refresh_btn{nullptr};
    QPushButton* pill_all_btn{nullptr};
    QPushButton* pill_installed_btn{nullptr};
    QPushButton* pill_rus_btn{nullptr};
    QPushButton* pill_dlc_btn{nullptr};
    QPushButton* pill_mod_btn{nullptr};
    QComboBox* format_filter_combo{nullptr};
    QComboBox* sort_combo{nullptr};
    QPushButton* clear_filters_btn{nullptr};
    QLabel* filtered_count_label{nullptr};
    QTreeWidget* games_tree{nullptr};
    QLabel* status_label{nullptr};

    // Directory Selector
    QLineEdit* download_dir_edit{nullptr};
    QPushButton* browse_dir_btn{nullptr};

    // Details Panel
    QLabel* cover_label{nullptr};
    QLabel* title_label{nullptr};
    QLabel* tid_label{nullptr};
    QPushButton* copy_tid_btn{nullptr};
    QLabel* platform_badge{nullptr};
    QLabel* version_badge{nullptr};
    QLabel* internal_version_badge{nullptr};
    QLabel* format_badge{nullptr};
    QLabel* size_badge{nullptr};
    QLabel* dlc_badge{nullptr};
    QLabel* mod_badge{nullptr};
    QLabel* lang_badge{nullptr};
    QComboBox* version_combo{nullptr};
    QTextBrowser* description_browser{nullptr};

    void ShowDlcListForCurrentGame();

    // Download Controls
    QProgressBar* progress_bar{nullptr};
    QLabel* download_status_label{nullptr};
    QLabel* queue_status_label{nullptr};
    QPushButton* download_btn{nullptr};
    QPushButton* pause_btn{nullptr};
    QPushButton* cancel_btn{nullptr};
    QPushButton* open_folder_btn{nullptr};
};
