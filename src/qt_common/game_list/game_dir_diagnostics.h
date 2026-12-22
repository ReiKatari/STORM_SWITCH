// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include <QString>
#include <QVector>

#include "qt_common/config/uisettings.h"

class QLabel;
class QVBoxLayout;
class QWidget;

struct GameDirDiagnostics {
    int configured_dirs = 0;
    int total_files = 0;
    int archive_files = 0;
    int unsupported_files = 0;
    std::vector<std::string> unsupported_exts;
    int missing_keys_files = 0;
    int update_dlc_only_files = 0;
    bool has_prod_keys = false;
};

class GameDirDiagnosticsCollector {
public:
    void Reset(int configured_dirs, bool has_prod_keys);
    void ObservePath(const std::string& path);
    void RecordMissingKeys();
    void RecordUpdateDlcOnly();
    void RecordNonBootablePath(const std::string& path);
    void RecordScanFailurePath(const std::string& path);
    GameDirDiagnostics Snapshot() const;

    static bool DetectProdKeys();
    static int CountConfiguredDirs(const QVector<UISettings::GameDir>& game_dirs);

private:
    mutable std::mutex mutex_;
    GameDirDiagnostics state_;
    std::unordered_map<std::string, int> ext_counts_;
    std::unordered_map<std::string, int> archive_ext_counts_;
};

GameDirDiagnostics InspectDirectoryForGames(const QString& path, bool has_prod_keys);
QString FormatSupportedFormatsHint();
QString FormatDirDiagnosticMessage(const GameDirDiagnostics& diag);
QString FormatGameListEmptyHtml(const GameDirDiagnostics& diag);
void UpdateGameListDiagBanner(QWidget* owner, QVBoxLayout* layout, QLabel*& banner,
                              const GameDirDiagnostics& diag, int game_count);
