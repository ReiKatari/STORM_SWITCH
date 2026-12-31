// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

// A-09: internal header shared by the translation units that implement MainWindow
// (main_window.cpp and main_window_*.cpp). It repeats the include set of main_window.cpp so the
// split-out member functions compile in exactly the same environment, and declares the few
// helpers that are defined once in main_window.cpp. Do not include it from other files.

#pragma once

#include "storm_switch/common/storm_design_engine.h"
#include <filesystem>
#include <system_error>
#include <QFutureWatcher>
#include <QDirIterator>
#include <QSessionManager>
#include <QProcess>
#include <QJsonArray>
#include <QOperatingSystemVersion>
#if defined(QT_STATICPLUGIN) && !defined(__APPLE__)
#undef VMA_IMPLEMENTATION
#endif
#include <fstream>
#include <QRegularExpression>
#include <boost/algorithm/string/split.hpp>
#include "common/cityhash.h"
#include "common/compat_registry.h"
#include "storm_switch/common/storm_network_manager.h"
#include "storm_switch/storm_catalog_cache.h"
#include "common/fs/path_util.h"
#include "common/settings.h"
#include "common/settings_enums.h"
#include "frontend_common/settings_generator.h"
#include "render/performance_overlay.h"
#include "render/quick_radial_overlay.h"
#include "render/bottleneck_inspector_widget.h"
#include "render/capture_controls_helper.h"
#include "translator/offline_translator_helper.h"
#include "core/save_state.h"
#include "core/save_state_whitelist.h"
#include "updater/update_dialog.h"
#include "storm_switch/game/game_cache.h"
#include "storm_switch/util/runtime_cheat_menu.h"
#include "video_core/renderer_vulkan/nxspack.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include "storm_switch/single_instance_win.h"
#endif
#include <QDesktopServices>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QTextEdit>
#include <QPlainTextEdit>
#include "common/fs/ryujinx_compat.h"
#include "main_window.h"
#include "network/network.h"
#include <thread>
#include "audio_core/sink/sink_details.h"
#include "qt_common/discord/discord.h"
#include "qt_common/titledb.h"
#include "qt_common/game_list/game_list_p.h"
#include "qt_common/config/shared_translation.h"
#include "storm_switch/common/storm_lang.h"
#include <QMouseEvent>
#include <QFontDatabase>
#include <QSignalBlocker>
#include <QStyle>
#include "core/memory/dmnt_cheat_types.h"
#include "ui_main.h"
#include "debugger/console.h"
#include "debugger/controller.h"
#include "about_dialog.h"
#include "amiibo_browser_dialog.h"
#include "cheats_dialog.h"
#include "mod_manager_dialog.h"
#include "crash_report_dialog.h"
#include "nand_manager_dialog.h"
#include "first_run_wizard.h"
#include "game_fix_dialog.h"
#include "storm_switch/settings_profiles_dialog.h"
#include "data_dialog.h"
#include "deps_dialog.h"
#include "install_dialog.h"
#include "storm_switch/storm_games_world_dialog.h"
#include "storm_switch/configuration/retroarch_shader_catalog.h"
#include "storm_switch/storm_save_sync_dialog.h"
#include "storm_switch/log_viewer_dialog.h"
#include "translator/floating_translate_button.h"
#include "translator/game_translator.h"
#include "in_game_notification.h"
#include "online_tools_dialog.h"
#include "bootmanager.h"
#include "loading_screen.h"
#include "qt_common/util/vk.h"
#include "ryujinx_dialog.h"
#include "set_play_time_dialog.h"
#include "util/util.h"
#include "storm_switch/game/game_list.h"
#include "applets/qt_amiibo_settings.h"
#include "applets/qt_controller.h"
#include "applets/qt_error.h"
#include "applets/qt_profile_select.h"
#include "applets/qt_software_keyboard.h"
#include "applets/qt_web_browser.h"
#include "configuration/configure_dialog.h"
#include "configuration/shared_widget.h"
#include "configuration/configure_input.h"
#include "configuration/configure_per_game.h"
#include "configuration/configure_profile_manager.h"
#include "configuration/configure_tas.h"
#include "util/clickable_label.h"
#include "util/controller_navigation.h"
#include "util/overlay_dialog.h"
#include "multiplayer/state.h"
#include "core/hle/service/game_fix_database.h"
#define QT_NO_OPENGL
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
#include <QStyleHints>
#endif
#include <QAbstractScrollArea>
#include <QActionGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QInputDialog>
#include <QMimeData>
#include <QPalette>
#include <QProgressDialog>
#include <QScreen>
#include <QScrollArea>
#include <QShortcut>
#include <QStatusBar>
#include <QSystemTrayIcon>
#include <QTableWidget>
#include <QListWidget>
#include <QHeaderView>
#include <QtConcurrentRun>
#include "qt_common/config/shared_translation.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/abstract/frontend.h"
#include "qt_common/qt_common.h"
#include "qt_common/qt_string_lookup.h"
#include "qt_common/util/content.h"
#include "qt_common/util/fs.h"
#include "qt_common/util/meta.h"
#include "qt_common/util/mod.h"
#include "qt_common/util/path.h"
#include "qt_common/render/emu_thread.h"
#include "frontend_common/play_time_manager.h"
#ifdef ENABLE_UPDATE_CHECKER
#include "frontend_common/update_checker.h"
#endif
#include "common/fs/fs.h"
#include "common/logging.h"
#include "common/memory_detect.h"
#include "common/scm_rev.h"
#include "core/storm_core_info.h"
#include <array>
#include <vector>
#include "common/scope_exit.h"
#include "common/string_util.h"
#ifdef ARCHITECTURE_x86_64
#include "common/cpu_features.h"
#endif
#include "core/frontend/applets/general.h"
#include "core/frontend/applets/mii_edit.h"
#include "core/frontend/applets/software_keyboard.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/service/acc/profile_manager.h"
#include "core/hle/service/am/applet_manager.h"
#include "core/hle/service/am/frontend/applet_web_browser_types.h"
#include "core/file_sys/card_image.h"
#include "core/file_sys/romfs.h"
#include "core/file_sys/savedata_factory.h"
#include "core/tools/renderdoc.h"
#include "core/perf_stats.h"
#include "core/crypto/key_manager.h"
#include "hid_core/frontend/emulated_controller.h"
#include "hid_core/hid_core.h"
#include "input_common/drivers/virtual_amiibo.h"
#include "video_core/gpu.h"
#include "video_core/renderer_base.h"
#include "video_core/shader_notify.h"
#include <SDL3/SDL.h>
#include <boost/container/flat_set.hpp>
#include <boost/container/flat_set.hpp>
#ifdef __APPLE__
#include <unistd.h> // for chdir
#endif
#ifdef __unix__
#include <csignal>
#include <QSocketNotifier>
#include <sys/socket.h>
#include "qt_common/gui_settings.h"
#endif
#include "qt_common/gamemode.h"
#ifdef _WIN32
#include "common/windows/timer_resolution.h"
#include "core/core_timing.h"
#include <QPlatformSurfaceEvent>
#include <QSettings>
#include <dwmapi.h>
#include <windows.h>
#ifdef _MSC_VER
#pragma comment(lib, "Dwmapi.lib")
#endif
#include <QFontMetrics>
#include <QGroupBox>
#include <QDialogButtonBox>
#include <QPushButton>
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"
#include "storm_switch/configuration/storm_ui_structure_helper.h"
#endif
#ifdef YUZU_CRASH_DUMPS
#include "storm_switch/breakpad.h"
#endif
#include "qt_common/discord/discord.h"
#ifdef USE_DISCORD_PRESENCE
#include "qt_common/discord/discord_impl.h"
#endif
#ifdef QT_STATICPLUGIN
#include <QtPlugin>
#endif
#ifdef _WIN32
#include <windows.h>
#endif

using namespace Common::Literals;

namespace MainWindowInternal {

// Game icon size menu entries: size in pixels and untranslated label. Defined in main_window.cpp.
extern const std::array<std::pair<u32, const char*>, 5> default_game_icon_sizes;
QString GetTranslatedGameIconSize(size_t index);

inline constexpr size_t CopyBufferSize = 1_MiB;

enum class CalloutFlag : uint32_t {
    DRDDeprecation = 0x2,
};

void EnsureVkDeviceRecordsPopulated(std::vector<VkDeviceInfo::Record>& records, QWindow* window_handle);
QIcon CreateVectorMenuIcon(const QString& icon_type, const QColor& accent_color);
#ifdef _WIN32
void ApplyGlobalDarkTitlebar(bool is_dark);
void RemoveTitlebarFilter();
#endif

struct ExtraStormSessionBackup {
    std::pair<int, bool> post_processing_shader{0, true};
    std::pair<bool, bool> enable_hdr10{false, true};
    std::pair<bool, bool> auto_aspect_ratio_patch{false, true};
    std::pair<bool, bool> auto_60fps_unlock{false, true};
    std::pair<bool, bool> use_storm_tier2_compiler{true, true};
    std::pair<Settings::RendererBackend, bool> renderer_backend{Settings::RendererBackend::Vulkan, true};
    bool cpuopt_unsafe_unfuse_fma{true};
    bool cpuopt_unsafe_host_mmu{true};
    bool cpuopt_unsafe_reduce_fp_error{true};
    bool cpuopt_unsafe_ignore_standard_fpcr{true};
    std::vector<std::pair<Settings::BasicSetting*, std::string>> all_global_settings;
};
extern ExtraStormSessionBackup s_extra_session_backup;

struct AutoFixSnapshot {
    bool is_captured{false};
    Settings::MemoryLayout memory_layout_mode{Settings::MemoryLayout::Memory_4Gb};
    bool memory_layout_mode_global{true};
    struct SettingEntry {
        Settings::BasicSetting* setting{nullptr};
        bool using_global{true};
        std::string val_str;
    };
    std::vector<SettingEntry> saved_settings;

    void Snapshot() {
        if (is_captured) {
            return;
        }
        memory_layout_mode = Settings::values.memory_layout_mode.GetValue(true);
        memory_layout_mode_global = Settings::values.memory_layout_mode.UsingGlobal();
        saved_settings.clear();
        for (const auto& [category, settings_list] : Settings::values.linkage.by_category) {
            (void)category;
            for (auto* setting : settings_list) {
                if (setting) {
                    const bool is_global = setting->UsingGlobal();
                    saved_settings.push_back({
                        setting,
                        is_global,
                        is_global ? setting->ToStringGlobal() : setting->ToString(),
                    });
                }
            }
        }
        is_captured = true;
    }

    void Restore() {
        if (!is_captured) {
            return;
        }
        Settings::values.memory_layout_mode.SetGlobal(true);
        Settings::values.memory_layout_mode.SetValue(memory_layout_mode);
        Settings::values.memory_layout_mode.SetGlobal(memory_layout_mode_global);
        for (const auto& entry : saved_settings) {
            if (entry.setting) {
                entry.setting->SetGlobal(entry.using_global);
#ifdef LoadString
#undef LoadString
#endif
                entry.setting->LoadString(entry.val_str);
            }
        }
        is_captured = false;
    }
};
extern AutoFixSnapshot s_autofix_snapshot;



// Settings enum option lists used by the status bar and context menus.
template <typename EnumT>
std::vector<std::pair<EnumT, QString>> GetSettingsEnumOptions(QObject* parent) {
    std::vector<std::pair<EnumT, QString>> out;
    const auto map = ConfigurationShared::ComboboxEnumeration(parent);
    const auto it = map->find(Settings::EnumMetadata<EnumT>::Index());
    if (it != map->end()) {
        out.reserve(it->second.size());
        for (const auto& [raw_val, label] : it->second) {
            out.emplace_back(static_cast<EnumT>(raw_val), label);
        }
    }
    return out;
}

template <typename EnumT>
QString GetSettingsEnumLabel(QObject* parent, EnumT value) {
    for (const auto& [opt_val, label] : GetSettingsEnumOptions<EnumT>(parent)) {
        if (opt_val == value) {
            return label;
        }
    }
    return {};
}

inline std::vector<std::pair<Settings::VSyncMode, QString>> GetSettingsVSyncOptions() {
    const auto backend = Settings::values.renderer_backend.GetValue();
    const bool is_ogl = (backend == Settings::RendererBackend::OpenGL_GLSL ||
                         backend == Settings::RendererBackend::OpenGL_GLASM ||
                         backend == Settings::RendererBackend::OpenGL_SPIRV);
    if (is_ogl) {
        return {
            {Settings::VSyncMode::Immediate, StormLang(QStringLiteral("Выключено"), QStringLiteral("Off"), QStringLiteral("Aus"), QStringLiteral("Désactivé"), QStringLiteral("关闭"), QStringLiteral("オフ"), QStringLiteral("إيقاف"), QStringLiteral("Desactivado"))},
            {Settings::VSyncMode::Fifo, StormLang(QStringLiteral("Включено"), QStringLiteral("On"), QStringLiteral("Ein"), QStringLiteral("Activé"), QStringLiteral("开启"), QStringLiteral("オン"), QStringLiteral("تشغيل"), QStringLiteral("Activado"))},
        };
    }
    return {
        {Settings::VSyncMode::Immediate, StormLang(QStringLiteral("Immediate (VSync выключено)"), QStringLiteral("Immediate (VSync Off)"), QStringLiteral("Immediate (VSync Aus)"), QStringLiteral("Immediate (VSync Désactivé)"), QStringLiteral("Immediate (垂直同步关闭)"), QStringLiteral("Immediate (VSync オフ)"), QStringLiteral("Immediate (إيقاف VSync)"), QStringLiteral("Immediate (VSync Desactivado)"))},
        {Settings::VSyncMode::Mailbox, StormLang(QStringLiteral("Mailbox (Минимальная задержка)"), QStringLiteral("Mailbox (Low Latency)"), QStringLiteral("Mailbox (Geringe Latenz)"), QStringLiteral("Mailbox (Faible latence)"), QStringLiteral("Mailbox (低延迟)"), QStringLiteral("Mailbox (低遅延)"), QStringLiteral("Mailbox (زمن استجابة منخفض)"), QStringLiteral("Mailbox (Baja latencia)"))},
        {Settings::VSyncMode::Fifo, StormLang(QStringLiteral("FIFO (VSync, рекомендуется)"), QStringLiteral("FIFO (Recommended)"), QStringLiteral("FIFO (VSync, empfohlen)"), QStringLiteral("FIFO (VSync, recommandé)"), QStringLiteral("FIFO (垂直同步，推荐)"), QStringLiteral("FIFO (VSync、推奨)"), QStringLiteral("FIFO (موصى به)"), QStringLiteral("FIFO (VSync, recomendado)"))},
        {Settings::VSyncMode::FifoRelaxed, StormLang(QStringLiteral("FIFO Relaxed (Адаптивный VSync)"), QStringLiteral("FIFO Relaxed"), QStringLiteral("FIFO Relaxed (Adaptives VSync)"), QStringLiteral("FIFO Relaxed (VSync adaptatif)"), QStringLiteral("FIFO Relaxed (自适应垂直同步)"), QStringLiteral("FIFO Relaxed (適応型 VSync)"), QStringLiteral("FIFO Relaxed (مزامنة متكيفة)"), QStringLiteral("FIFO Relaxed (VSync adaptativo)"))},
    };
}

// Per-game configuration detection and status bar switchable settings helpers.
inline bool HasUserPerGameSettings(const std::filesystem::path& ini_path) {
    std::error_code ec;
    if (!std::filesystem::exists(ini_path, ec)) {
        return false;
    }
    std::ifstream f(ini_path);
    if (!f.is_open()) {
        return false;
    }
    std::string line;
    bool in_storm_section = false;
    while (std::getline(f, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
            line.pop_back();
        }
        if (line.empty() || line[0] == '#' || line[0] == ';') {
            continue;
        }
        if (line.front() == '[' && line.back() == ']') {
            in_storm_section = (line == "[StormSwitch]" || line == "[StormEden]");
            continue;
        }
        if (!in_storm_section && line.find('=') != std::string::npos) {
            return true;
        }
    }
    return false;
}

inline bool GetActivePerGameConfigName(const QString& current_game_path,
                                const QString& last_filename_booted,
                                std::string& out_config_name) {
    if (!QtCommon::system || !QtCommon::system->IsPoweredOn()) {
        return false;
    }
    const u64 title_id = QtCommon::system->GetApplicationProcessProgramID();
    if (title_id == 0) {
        return false;
    }
    const QString& game_file = !current_game_path.isEmpty() ? current_game_path : last_filename_booted;
    const std::filesystem::path custom_path =
        Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "custom";
    if (!game_file.isEmpty()) {
        const auto utf8_str = game_file.toUtf8();
        const auto file_path_hash =
            Common::CityHash64(utf8_str.constData(), static_cast<std::size_t>(utf8_str.size()));
        const auto specific_config = fmt::format("{:016X}_{:016X}", title_id, file_path_hash);
        if (HasUserPerGameSettings(custom_path / (specific_config + ".ini"))) {
            out_config_name = specific_config;
            return true;
        }
    }
    const auto legacy_config = fmt::format("{:016X}", title_id);
    if (HasUserPerGameSettings(custom_path / (legacy_config + ".ini"))) {
        out_config_name = legacy_config;
        return true;
    }
    return false;
}

template <typename SettingType, typename ValueType, typename BackupPairType>
void ApplyStatusBarSwitchableSetting(SettingType& setting, const ValueType& value,
                                     bool session_backup_active, BackupPairType& backup_pair,
                                     const QString& current_game_path = {},
                                     const QString& last_filename_booted = {}) {
    std::string per_game_config_name;
    const bool has_per_game_file =
        GetActivePerGameConfigName(current_game_path, last_filename_booted, per_game_config_name);
    if (has_per_game_file || !setting.UsingGlobal()) {
        setting.SetGlobal(false);
        setting.SetValue(value);
    } else {
        setting.SetGlobal(true);
        setting.SetValue(value);
        if (session_backup_active) {
            backup_pair = {value, true};
        }
    }
}

template <typename SettingType, typename ValueType, typename SessionBackupType, typename BackupPairType>
    requires (!std::is_same_v<std::decay_t<SessionBackupType>, bool>)
void ApplyStatusBarSwitchableSetting(SettingType& setting, const ValueType& value,
                                     const SessionBackupType& session_backup, BackupPairType& backup_pair,
                                     const QString& current_game_path = {},
                                     const QString& last_filename_booted = {}) {
    ApplyStatusBarSwitchableSetting(setting, value, session_backup.is_active, backup_pair,
                                    current_game_path, last_filename_booted);
}

template <typename SettingType, typename ValueType>
void ApplyStatusBarSwitchableSettingNoBackup(SettingType& setting, const ValueType& value,
                                             const QString& current_game_path = {},
                                             const QString& last_filename_booted = {}) {
    std::string per_game_config_name;
    const bool has_per_game_file =
        GetActivePerGameConfigName(current_game_path, last_filename_booted, per_game_config_name);
    if (has_per_game_file || !setting.UsingGlobal()) {
        setting.SetGlobal(false);
        setting.SetValue(value);
    } else {
        setting.SetGlobal(true);
        setting.SetValue(value);
    }
}

} // namespace MainWindowInternal

using namespace MainWindowInternal;
