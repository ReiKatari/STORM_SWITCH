// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2014 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <atomic>
#include <memory>
#include <optional>

#include <filesystem>
#include <QFuture>
#include <QFutureWatcher>
#include <QMainWindow>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QTranslator>
#include <qaction.h>

#include "common/common_types.h"
#include "common/polyfill_thread.h"
#include "common/settings_enums.h"
#include "common/thread_worker.h"
#include "frontend_common/content_manager.h"
#include "input_common/drivers/tas_input.h"
#include "qt_common/config/qt_config.h"
#include "qt_common/qt_common.h"
#include "qt_common/util/game.h"
#include "storm_switch/hotkeys.h"
#include "storm_switch/user_data_migration.h"

#ifdef __unix__
#include <QDBusObjectPath>
#include <QSocketNotifier>
#include <QVariant>
#include <QtDBus/QDBusInterface>
#endif

#ifdef ENABLE_UPDATE_CHECKER
#include "common/net/net.h"
#endif

class QtConfig;
class EmuThread;
class GameList;
class GImageInfo;
class GRenderWindow;
class LoadingScreen;
class OverlayDialog;
class ControllerDialog;
class QLabel;
class MultiplayerState;
class QPushButton;
class QProgressDialog;
class QSlider;
class QHBoxLayout;
class WaitTreeWidget;
class PerformanceOverlay;
class QuickRadialOverlay;
class BottleneckInspectorDialog;
class RuntimeCheatMenu;
class FloatingTranslateButton;
class GameTranslator;
class InGameNotificationOverlay;
enum class GameListOpenTarget;
enum class DumpRomFSTarget;
class GameListPlaceholder;

class QtAmiiboSettingsDialog;
class QtControllerSelectorDialog;
class QtProfileSelectionDialog;
class QtSoftwareKeyboardDialog;
class QtNXWebEngineView;
class PostProcessingDialog;
#ifdef _WIN32
class QWinEventNotifier;
#endif

namespace VideoCore {
class ShaderNotify;
}
namespace Core {
enum class SystemResultStatus : u32;
} // namespace Core

namespace Core::Frontend {
struct CabinetParameters;
struct ControllerParameters;
struct InlineAppearParameters;
struct InlineTextParameters;
struct KeyboardInitializeParameters;
struct ProfileSelectParameters;
} // namespace Core::Frontend

namespace DiscordRPC {
class DiscordInterface;
}

namespace PlayTime {
class PlayTimeManager;
}

namespace FileSys {
class ContentProvider;
class ManualContentProvider;
class VfsFilesystem;
} // namespace FileSys

namespace InputCommon {
class InputSubsystem;
}

namespace Service::AM {
struct FrontendAppletParameters;
enum class AppletId : u32;
// this causes errors on debian -> enum class AppletProgramId : u64;
} // namespace Service::AM

namespace Service::AM::Frontend {
enum class SwkbdResult : u32;
enum class SwkbdTextCheckResult : u32;
enum class SwkbdReplyType : u32;
enum class WebExitReason : u32;
} // namespace Service::AM::Frontend

namespace Service::NFC {
class NfcDevice;
} // namespace Service::NFC

namespace Service::NFP {
enum class CabinetMode : u8;
} // namespace Service::NFP

namespace Ui {
class MainWindow;
}

enum class EmulatedDirectoryTarget {
    NAND,
    SDMC,
};

namespace VkDeviceInfo {
class Record;
}

class VolumeButton : public QPushButton {
    Q_OBJECT
public:
    explicit VolumeButton(QWidget* parent = nullptr) : QPushButton(parent), scroll_multiplier(1) {
        connect(&scroll_timer, &QTimer::timeout, this, &VolumeButton::ResetMultiplier);
    }

signals:
    void VolumeChanged();

protected:
    void wheelEvent(QWheelEvent* event) override;

private slots:
    void ResetMultiplier();

private:
    int scroll_multiplier;
    QTimer scroll_timer;
    constexpr static int MaxMultiplier = 8;
};

class RuntimeCheatMenu;

class MainWindow : public QMainWindow {
    Q_OBJECT
    friend class PerformanceOverlay;
    friend class RuntimeCheatMenu;

    /// Max number of recently loaded items to keep track of
    static const int max_recent_files_item = 10;

public:
    static MainWindow* GetInstance();
    void OnDynamicSettingChangedFromUI();
    void UpdateStatusButtons();
    void filterBarSetChecked(bool state);
    void UpdateUITheme();
    explicit MainWindow(bool has_broken_vulkan);
    ~MainWindow() override;

    // A-12: deterministic, idempotent teardown of emulation, shader serialization,
    // playtime, save states, config, and input/network subsystems before exit.
    void PrepareForProcessExit();

    bool DropAction(QDropEvent* event);
    void AcceptDropEvent(QDropEvent* event);

    std::filesystem::path GetShortcutPath(QtCommon::Game::ShortcutTarget target);
    QString GetGameTitleByProgramId(u64 program_id) const;

    void LoadAmiibo(const QString& filename);
    void EjectAmiibo();
    bool IsAmiiboActive() const;
    void OnToggleDockedMode();
    void OnToggleGpuAccuracy();
    void OnHealGraphicsArtifacts();


signals:

    /**
     * Signal that is emitted when a new EmuThread has been created and an emulation session is
     * about to start. At this time, the core system emulation has been initialized, and all
     * emulation handles and memory should be valid.
     */
    void EmulationStarting();

    /**
     * Signal that is emitted when emulation is about to stop. At this time, the EmuThread and core
     * system emulation handles and memory are still valid, but are about become invalid.
     */
    void EmulationStopping();

    // Signal that tells widgets to update icons to use the current theme
    void UpdateThemedIcons();

    void UpdateInstallProgress();

    void AmiiboSettingsFinished(bool is_success, const std::string& name);

    void ControllerSelectorReconfigureFinished(bool is_success);

    void ErrorDisplayFinished();

    void ProfileSelectorFinishedSelection(std::optional<Common::UUID> uuid);

    void SoftwareKeyboardSubmitNormalText(Service::AM::Frontend::SwkbdResult result,
                                          std::u16string submitted_text, bool confirmed);
    void SoftwareKeyboardSubmitInlineText(Service::AM::Frontend::SwkbdReplyType reply_type,
                                          std::u16string submitted_text, s32 cursor_position);

    void WebBrowserExtractOfflineRomFS();
    void WebBrowserClosed(Service::AM::Frontend::WebExitReason exit_reason, std::string last_url);

    void SigInterrupt();
    void sizeChanged(const QSize& size);
    void positionChanged(const QPoint& pos);
    void statsUpdated(const Core::PerfStatsResults& results,
                      const VideoCore::ShaderNotify& shaders);

public slots:
    void OnLoadComplete();
    void OnExecuteProgram(std::size_t program_index);
    void OnExit();
    void OnSaveConfig();
    void AmiiboSettingsShowDialog(const Core::Frontend::CabinetParameters& parameters,
                                  std::shared_ptr<Service::NFC::NfcDevice> nfp_device);
    void AmiiboSettingsRequestExit();
    void ControllerSelectorReconfigureControllers(
        const Core::Frontend::ControllerParameters& parameters);
    void ControllerSelectorRequestExit();
    void SoftwareKeyboardInitialize(
        bool is_inline, Core::Frontend::KeyboardInitializeParameters initialize_parameters);
    void SoftwareKeyboardShowNormal();
    void SoftwareKeyboardShowTextCheck(
        Service::AM::Frontend::SwkbdTextCheckResult text_check_result,
        std::u16string text_check_message);
    void SoftwareKeyboardShowInline(Core::Frontend::InlineAppearParameters appear_parameters);
    void SoftwareKeyboardHideInline();
    void SoftwareKeyboardInlineTextChanged(Core::Frontend::InlineTextParameters text_parameters);
    void SoftwareKeyboardExit();
    void ErrorDisplayDisplayError(QString error_code, QString error_text);
    void ErrorDisplayRequestExit();
    void ProfileSelectorSelectProfile(const Core::Frontend::ProfileSelectParameters& parameters);
    void ProfileSelectorRequestExit();
    void WebBrowserOpenWebPage(const std::string& main_url, const std::string& additional_args,
                               bool is_local);
    void WebBrowserRequestExit();
#ifdef YUZU_USE_QT_WEB_ENGINE
    void WebBrowserShowPage(u64 session_id, const std::string& main_url,
                            const std::string& additional_args, bool is_local);
    void WebBrowserPollState(u64 session_id);
    void WebBrowserFinishSession(u64 session_id, bool emit_closed = true);
#endif
    void OnAppFocusStateChanged(Qt::ApplicationState state);
    void OnTasStateChanged();
    void SetMouseCaptureState(bool active, bool show_osd = true);

private:
    /// Updates an action's shortcut and text to reflect an updated hotkey from the hotkey registry.
    void LinkActionShortcut(QAction* action, const QString& action_name,
                            const bool tas_allowed = false);

    void InitializeWidgets();
    void InitializeStatusBarControls();
    void InitializeStatusBarVolumeControl();
    void InitializeStatusBarRenderButtons();
    void InitializeStatusBarGraphicsButtons();
    void InitializeStatusBarModeButtons();
    void InitializeStatusBarGroups();
    void InitializeDebugWidgets();
    void InitializeRecentFileMenuActions();

    void SetDefaultUIGeometry();
    void RestoreUIState();

    void ConnectWidgetEvents();
    void ConnectMenuEvents();
    void EnsureHIDInitialized();
    void UpdateMenuState();
    void RefreshRuntimeCheats();
    void ClearRuntimeCheats();

    void SetupPrepareForSleep();

    void PreventOSSleep();
    void AllowOSSleep();

    bool LoadROM(const QString& filename, Service::AM::FrontendAppletParameters params);
    void BootGame(const QString& filename, Service::AM::FrontendAppletParameters params,
                  StartGameType with_config = StartGameType::Normal);
    void BootGameFromList(const QString& filename, StartGameType with_config);
    enum class GameFixDialogResult {
        ApplyAndLaunch,
        LaunchWithoutChanges,
        Cancel,
    };
    GameFixDialogResult ShowGameFixDialog(u64 title_id, const QString& game_path, bool force_show = false);
    void OnResetGameFixSuppression();
    void OnOpenSettingsProfiles();
    void OnOpenStormGamesWorld();
    void OnOpenStormSaveSync(u64 target_program_id = 0);
    void OnOpenLogViewer();
    void OnOpenPostProcessingDialog();
    void OnFlushMemoryCaches();
    void RestoreSessionSettings();
    void ShutdownGame();

    void SetDiscordEnabled(bool state);

    bool SelectAndSetCurrentUser(const Core::Frontend::ProfileSelectParameters& parameters);

    /**
     * Stores the filename in the recently loaded files list.
     * The new filename is stored at the beginning of the recently loaded files list.
     * After inserting the new entry, duplicates are removed meaning that if
     * this was inserted from \a OnMenuRecentFile(), the entry will be put on top
     * and remove from its previous position.
     *
     * Finally, this function calls \a UpdateRecentFiles() to update the UI.
     *
     * @param filename the filename to store
     */
    void StoreRecentFile(const QString& filename);

    /**
     * Updates the recent files menu.
     * Menu entries are rebuilt from the configuration file.
     * If there is no entry in the menu, the menu is greyed out.
     */
    void UpdateRecentFiles();

    /**
     * If the emulation is running,
     * asks the user if he really want to close the emulator
     *
     * @return true if the user confirmed
     */
    bool ConfirmClose();
    bool ConfirmChangeGame();
    bool ConfirmForceLockedExit();
    void RequestGameExit();
    void changeEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
#ifdef _WIN32
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
#endif
    void resizeEvent(QResizeEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void CheckFirstRunWizard();

    std::string CreateTASFramesString(
        std::array<size_t, InputCommon::TasInput::PLAYER_NUMBER> frames) const;

#ifdef __unix__
    void SetupSigInterrupts();
    static void HandleSigInterrupt(int);
    void OnSigInterruptNotifierActivated();
#endif
    void SetGamemodeEnabled(bool state);

    Service::AM::FrontendAppletParameters ApplicationAppletParameters();
    Service::AM::FrontendAppletParameters LibraryAppletParameters(u64 program_id,
                                                                  Service::AM::AppletId applet_id);

    void SaveFooterSettings();
    void LoadFooterSettings();

private slots:
    void OnStartGame();
    void OnRestartGame();
    void OnPauseGame();
    void OnPauseContinueGame();
    void OnStopGame();
    void OnPrepareForSleep(bool prepare_sleep);
    void OnMenuReportCompatibility();
    void OnOpenModsPage();
    void OnOpenQuickstartGuide();
    void OnOpenFAQ();

    /// Called whenever a user selects a game in the game list widget.
    void OnGameListLoadFile(QString game_path, u64 program_id);
    void OnGameListOpenFolder(u64 program_id, GameListOpenTarget target,
                              const std::string& game_path);
    void OnGameListRemoveInstalledEntry(u64 program_id, QtCommon::Game::InstalledEntryType type);
    void OnGameListRemoveFile(u64 program_id, QtCommon::Game::GameListRemoveTarget target,
                              const std::string& game_path);
    void OnGameListRemovePlayTimeData(u64 program_id);
    void OnGameListSetPlayTime(u64 program_id);
    void OnGameListDumpRomFS(u64 program_id, const std::string& game_path, DumpRomFSTarget target);
    void OnGameListVerifyIntegrity(const std::string& game_path);
    void OnGameListCopyTID(u64 program_id);
    void OnGameListCreateShortcut(u64 program_id, const std::string& game_path,
                                  const QtCommon::Game::ShortcutTarget target);
    void OnGameListOpenDirectory(const QString& directory);
    void OnGameListAddDirectory();
    void OnGameListShowList(bool show);
    void OnGameListOpenPerGameProperties(const std::string& file);
    void OnLinkToRyujinx(const u64& program_id);
    void OnMenuLoadFile();
    void OnMenuLoadFolder();
    void IncrementInstallProgress();
    void OnMenuInstallToNAND();
    void InstallFilesToNAND(const QStringList& filenames);
    void OnMenuRecentFile();
    void OnConfigure();
    void OnConfigureTas();
    void OnDecreaseVolume();
    void OnIncreaseVolume();
    void OnMute();
    void OnTasStartStop();
    void OnTasRecord();
    void OnTasReset();
    void OnToggleGraphicsAPI();
    void OnToggleAdaptingFilter();
    void OnConfigurePerGame();
    void OnModManagerDialog();
    void OnCheatsDialog();
    void OnNandManagerDialog();
    void StartSilentCheatsSync();
    void OnLoadAmiibo();
    void OnAmiiboOnlineDatabase();
    void OnOpenRootDataFolder();
    void OnOpenNANDFolder();
    void OnOpenSDMCFolder();
    void OnOpenModFolder();
    void OnOpenLogFolder();
    void OnVerifyInstalledContents();
    void OnInstallFirmware();
    void OnInstallFirmwareFromZIP();
    void OnInstallFirmwareOnline();
    void OnInstallDecryptionKeys();
    void OnInstallKeysFromZIP();
    void OnInstallKeysOnline();
    void ShowFirmwareContextMenu();
    void OnCheckUpdates(bool manual_check = true);
    void OnAbout();
    void OnEdenDependencies();
    void OnDataDialog();
    void OnToggleFilterBar();
    void OnToggleStatusBar();
    void OnTogglePerfOverlay();
    void OnGameListRefresh();
    void InitializeHotkeys();
    void ToggleFullscreen();
    bool UsingExclusiveFullscreen();
    void ShowFullscreen();
    void HideFullscreen();
    void ToggleWindowMode();
    void ResetWindowSize(u32 width, u32 height);
    void ResetWindowSize720();
    void ResetWindowSize900();
    void ResetWindowSize1080();

    void SetGameListMode(Settings::GameListMode mode);
    void SetGridView();
    void SetTreeView();
    void SetCarouselView();

    void CheckIconSize();
    void ToggleShowGameName();

    void LaunchFirmwareApplet(u64 program_id, std::optional<Service::NFP::CabinetMode> mode);
    void OnCreateHomeMenuDesktopShortcut();
    void OnCreateHomeMenuApplicationMenuShortcut();
    void OnCaptureScreenshot();
    void OnTranslateScreen();
    void OnOpenTranslatorSettings();
    void OnCheckFirmwareDecryption();
public slots:
    void OnQuickSave();
    void OnQuickLoad();
    void OnSaveStateSlot(int slot);
    void OnLoadStateSlot(int slot);
    void OnSaveStateManager();
    void RefreshSaveStateMenus();
    void OnToggleInGameSidebar();

private slots:
#ifdef __unix__
    void OnCheckGraphicsBackend();
#endif
    void OnLanguageChanged(const QString& locale);
    void OnMouseActivity();
    bool OnShutdownBegin();
    void OnShutdownBeginDialog();
    void OnEmulationStopped();
    void OnEmulationStopTimeExpired();

#ifdef ENABLE_UPDATE_CHECKER
    void OnEmulatorUpdateAvailable();
#endif
    void ApplyDynamicSettingChange(bool resize_framebuffer = false);

private:
    // A-05: true when optional background work (library scans, cheat downloads) may run:
    // no game is running, the window is visible and not minimized, the PC is not on battery.
    bool IsIdleBackgroundWorkAllowed() const;
    struct SaveStateSlotViewInfo {
        bool exists{false};
        double mb{0.0};
        QString dt_str;
        QString note_str;
        u32 version{0};
        u32 num_stored_pages{0};
        u32 num_threads{0};
        QPixmap preview;
    };
    static QString ResolveSaveStateGameTitle(u64 tid);
    static void CaptureMissingSaveStatePreviews(u64 active_tid, GRenderWindow* render_window);
    static SaveStateSlotViewInfo LoadSaveStateSlotViewInfo(u64 tid, int slot);
    static QString ReadSaveStateSlotNote(u64 tid, int slot);
    static void WriteSaveStateSlotNote(u64 tid, int slot, const QString& text);
    static bool CopyOrSwapSaveStateSlot(QWidget* parent, u64 tid, int src_slot, bool is_swap,
                                        int* out_dst_slot);
    static bool ExportSaveStateSlot(QWidget* parent, u64 tid, int slot);
    static bool ImportSaveStateSlot(QWidget* parent, u64 tid, int slot);
    static bool DeleteSaveStateSlot(QWidget* parent, u64 tid, int slot, bool clear_all);
    void SetupMenuIcons();
    void CreateViewFeatureActions();
    void RetranslateViewFeatureActions();
    void RemovePlayTimeData(u64 program_id);
    bool SelectRomFSDumpTarget(const FileSys::ContentProvider&, u64 program_id,
                               u64* selected_title_id, u8* selected_content_record_type);
    ContentManager::InstallResult InstallNCA(const QString& filename);
    void StartNextNANDInstallFile();
    void RecordNANDInstallResult(const QString& file, ContentManager::InstallResult result);
    void FinishNANDInstallSession();
    void CancelAndWaitNANDInstall();
    void UpdateWindowTitle(std::string_view filename = {}, std::string_view display_version = {},
                           std::string_view internal_version = {}, std::string_view gpu_vendor = {});
    void UpdateDockedButton();
    void UpdateAPIText();
    void UpdateFilterText();
    void UpdateShaderText();
    void UpdateAAText();
    void UpdateAspectText();
    void UpdateDmaText();
    void UpdateGpuFenceText();
    void UpdateVramText();
    void UpdateAnisotropyText();
    void UpdateAstcDecodeText();
    void UpdateAstcRecompressText();
    void UpdateAddonsStatusButton(u64 title_id = 0, const QString& game_name = {});
    void UpdateGameFixStatusButton();
    void UpdateResScaleText();
    void UpdateAirplaneModeButton();
    void UpdateVSyncText();
    void UpdateSpeedLimitText();
    void UpdateNvdecText();
    void UpdateCpuAccuracyText();
    void UpdateDiskCacheText();
    void UpdateRefreshButton();
    void UpdateFullscreenButton();
    void UpdateMuteButton();
    void ShowFooterCustomizeMenu();
    void ShowMenuAtWidget(QMenu& menu, QWidget* widget);
    void ShowGroupMenu(int group_index, QWidget* group_widget);
    static QString CleanDisplayString(const QString& str);
    void UpdateVolumeUI();
    void UpdateStatusBar();
    void UpdateStatusBarResponsiveVisibility();
    void ScheduleStatusBarResponsiveUpdate();
    void UpdateGPUAccuracyButton();
    void UpdateUISettings();
    void UpdateInputDrivers();
    void HideMouseCursor();
    void ShowMouseCursor();
    void OpenURL(const QUrl& url);
    void LoadTranslation();
    void OpenPerGameConfiguration(u64 title_id, const std::string& file_name);
    bool CheckFirmwarePresence();
    void SetFirmwareVersion();
    void SetFPSSuffix();
    /**
     * Open (or not) the right confirm dialog based on current setting and game exit lock
     * @returns true if the player confirmed or the settings do no require it
     */
    bool ConfirmShutdownGame();

    QString GetTasStateDescription() const;
    bool CreateShortcutMessagesGUI(QWidget* parent, int imsg, const QString& game_title);

    /**
     * Mimic the behavior of QMessageBox::question but link controller navigation to the dialog
     * The only difference is that it returns a boolean.
     *
     * @returns true if buttons contains QMessageBox::Yes and the user clicks on the "Yes" button.
     */
    bool question(QWidget* parent, const QString& title, const QString& text,
                  QMessageBox::StandardButtons buttons =
                      QMessageBox::StandardButtons(QMessageBox::Yes | QMessageBox::No),
                  QMessageBox::StandardButton defaultButton = QMessageBox::NoButton);

    std::unique_ptr<Ui::MainWindow> ui;

    std::unique_ptr<DiscordRPC::DiscordInterface> discord_rpc;
    std::unique_ptr<PlayTime::PlayTimeManager> play_time_manager;
    std::shared_ptr<InputCommon::InputSubsystem> input_subsystem;

#ifdef ENABLE_UPDATE_CHECKER
    QFuture<std::optional<Common::Net::Release>> update_future;
    QFutureWatcher<std::optional<Common::Net::Release>> update_watcher;
#endif

    MultiplayerState* multiplayer_state = nullptr;

    GRenderWindow* render_window = nullptr;
    GameList* game_list = nullptr;
    LoadingScreen* loading_screen = nullptr;
    QTimer shutdown_timer;
    OverlayDialog* shutdown_dialog{};
    PerformanceOverlay* perf_overlay = nullptr;
    QuickRadialOverlay* quick_radial_overlay = nullptr;
    QAction* action_quick_radial_overlay = nullptr;
    QAction* action_bottleneck_inspector = nullptr;
    QAction* action_toggle_gameplay_recording = nullptr;
    QAction* action_toggle_instant_replay_buffer = nullptr;
    QAction* action_save_instant_replay = nullptr;
    QAction* action_offline_ai_translator = nullptr;
    QShortcut* shortcut_tesla_ctrl_f1 = nullptr;
    QShortcut* shortcut_sidebar_f3 = nullptr;
    bool hotkeys_view_shortcuts_bound = false;

    GameListPlaceholder* game_list_placeholder = nullptr;

    std::vector<VkDeviceInfo::Record> vk_device_records;

    struct StormSessionBackup {
        bool is_active{false};
        std::pair<Settings::ResolutionSetup, bool> resolution_setup;
        std::pair<Settings::GpuAccuracy, bool> gpu_accuracy;
        std::pair<Settings::AstcRecompression, bool> astc_recompression;
        std::pair<Settings::AstcDecodeMode, bool> accelerate_astc;
        std::pair<bool, bool> use_asynchronous_shaders;
        std::pair<bool, bool> async_presentation;
        std::pair<bool, bool> use_reactive_flushing;
        std::pair<bool, bool> sync_memory_operations;
        std::pair<Settings::GpuClock, bool> gpu_clock;
        std::pair<u16, bool> custom_gpu_clock_mhz;
        std::pair<Settings::BcnPatchingMode, bool> bcn_patching_mode;
        std::pair<bool, bool> eco_frame_pacing;
        std::pair<Settings::AnisotropyMode, bool> max_anisotropy;
        std::pair<Settings::AntiAliasing, bool> anti_aliasing;
        std::pair<Settings::ScalingFilter, bool> scaling_filter;
        std::pair<int, bool> fsr_sharpening_slider;
        std::pair<Settings::Fsr2QualityMode, bool> fsr2_quality_mode;
        std::pair<Settings::NvdecEmulation, bool> nvdec_emulation;
        std::pair<Settings::DmaAccuracy, bool> dma_accuracy;
        std::pair<Settings::CpuAccuracy, bool> cpu_accuracy;
        std::pair<bool, bool> cpuopt_fastmem;
        std::pair<bool, bool> cpuopt_ignore_memory_aborts;
        std::pair<bool, bool> cpuopt_recompile_exclusives;
        std::pair<bool, bool> cpuopt_fastmem_exclusives;
        std::pair<bool, bool> airplane_mode;
        std::pair<Settings::MemoryLayout, bool> memory_layout_mode;
        std::pair<Settings::ConsoleMode, bool> use_docked_mode;
        std::pair<bool, bool> enable_gpu_buffer_readback;
        std::pair<bool, bool> early_release_fences;
        std::pair<Settings::GpuFenceBehavior, bool> gpu_fence_behavior;
        std::pair<bool, bool> barrier_feedback_loops;
        std::pair<bool, bool> smart_shader_throttle;
        std::pair<bool, bool> vram_garbage_collection;
        std::pair<bool, bool> drs_resolution_lock;
        std::pair<bool, bool> rescale_hack;
        std::pair<bool, bool> fix_bloom_effects;
        std::pair<Settings::AspectRatio, bool> aspect_ratio;
        std::pair<Settings::VramUsageMode, bool> vram_usage_mode;
        std::pair<bool, bool> enable_frame_skipping;
        std::pair<bool, bool> frame_gen;
        std::pair<bool, bool> vram_budget_governor;
        std::pair<bool, bool> storm_lowend_turbo;
        std::pair<bool, bool> storm_thermal_governor;
        std::pair<bool, bool> renderer_force_max_clock;
        std::pair<bool, bool> skip_cpu_inner_invalidation;
        std::pair<Settings::CpuClock, bool> cpu_clock;
        std::pair<u16, bool> custom_cpu_clock_mhz;
        std::pair<bool, bool> use_custom_cpu_ticks;
        std::pair<u32, bool> cpu_ticks;
        std::pair<Settings::CpuBackend, bool> cpu_backend;
        std::pair<Settings::FramePacingMode, bool> frame_pacing_mode;
        std::pair<bool, bool> dynamic_performance_scaler;
        std::pair<bool, bool> use_fast_gpu_time;
        std::pair<Settings::ExtendedDynamicState, bool> dyna_state;
        std::pair<bool, bool> emulate_bgr565;
        std::pair<bool, bool> use_video_framerate;
        std::pair<bool, bool> use_vulkan_driver_pipeline_cache;
        std::pair<bool, bool> use_disk_shader_cache;
        std::pair<bool, bool> enable_compute_pipelines;
        std::pair<bool, bool> vertex_input_dynamic_state;
        std::pair<bool, bool> disable_macro_hle;
        std::pair<bool, bool> sync_core_speed;
        std::pair<Settings::Language, bool> language_index;
        std::pair<Settings::Region, bool> region_index;
        bool disable_macro_jit{false};
        bool use_auto_stub{false};
        bool disable_web_applet{true};
        std::vector<std::tuple<Settings::BasicSetting*, std::string, bool>> generic_entries;

        void Capture();
        bool Restore(bool update_rescaling = true);
    };

    StormSessionBackup m_session_backup;

    // Status bar elements
    QLabel* message_label = nullptr;
    QLabel* shader_building_label = nullptr;
    QLabel* res_scale_label = nullptr;
    QLabel* emu_speed_label = nullptr;
    QLabel* game_fps_label = nullptr;
    QLabel* emu_frametime_label = nullptr;
    QLabel* emu_ram_label = nullptr;
    QLabel* tas_label = nullptr;
    QPushButton* firmware_label = nullptr;
    QPushButton* gpu_accuracy_button = nullptr;
    QPushButton* renderer_status_button = nullptr;
    QPushButton* refresh_button = nullptr;
    QPushButton* dock_status_button = nullptr;
    QPushButton* filter_status_button = nullptr;
    QPushButton* aa_status_button = nullptr;
    VolumeButton* volume_button = nullptr;
    QWidget* volume_popup = nullptr;
    QSlider* volume_slider = nullptr;
    QLabel* volume_val_label = nullptr;
    QPushButton* aspect_ratio_button = nullptr;
    QPushButton* dma_accuracy_button = nullptr;
    QPushButton* gpu_fence_button = nullptr;
    QPushButton* vram_mode_button = nullptr;
    QPushButton* anisotropy_button = nullptr;
    QPushButton* astc_decode_button = nullptr;
    QPushButton* astc_recompress_button = nullptr;
    QPushButton* addons_status_button = nullptr;
    QPushButton* gamefix_status_button = nullptr;
    QPushButton* res_scale_button = nullptr;
    QPushButton* airplane_mode_button = nullptr;
    QPushButton* vsync_mode_button = nullptr;
    QPushButton* speed_limit_button = nullptr;
    QPushButton* nvdec_status_button = nullptr;
    QPushButton* cpu_accuracy_button = nullptr;
    QPushButton* disk_cache_button = nullptr;
    QPushButton* fullscreen_button = nullptr;
    QPushButton* mute_button = nullptr;
    QPushButton* footer_customize_button = nullptr;
    std::vector<QWidget*> m_status_groups;
    std::vector<QPushButton*> m_status_group_headers;
    bool m_updating_statusbar_visibility = false;
    bool m_statusbar_responsive_dirty = false;
    u64 m_current_addons_title_id = 0;
    QString m_current_addons_game_name;
    std::string m_current_addons_game_path;
    std::unordered_map<u64, std::pair<int, int>> m_addons_dlc_cache;
    std::mutex m_addons_cache_mutex;
    void ShowDLCDialog(u64 title_id, const QString& game_name);
    QTimer status_bar_update_timer;

    // Stores what suffix to add to the FPS counter, e.g. Unlocked.
    QString m_fpsSuffix{};

    UserDataMigrator user_data_migrator;
    std::unique_ptr<QtConfig> config;

    // Whether emulation is currently running in yuzu.
    bool emulation_running = false;
    bool m_is_stopping_emulation = false;
    // The path to the game currently running
    QString current_game_path;
    // Whether a user was set on the command line (skips UserSelector if it's forced to show up)
    bool user_flag_cmd_line = false;
    bool m_is_cmd_line_launch = false;

    bool auto_paused = false;
    bool auto_muted = false;
    QTimer mouse_hide_timer;
    QTimer update_input_timer;

    QString startup_icon_theme;

    QActionGroup* game_size_actions;
    std::unique_ptr<RuntimeCheatMenu> runtime_cheat_menu;

    // Debugger panes
    ControllerDialog* controller_dialog = nullptr;

    QAction* actions_recent_files[max_recent_files_item];

    // stores default icon theme search paths for the platform
    QStringList default_theme_paths;

    HotkeyRegistry hotkey_registry;

    QTranslator translator;

    struct NandInstallSession {
        QStringList files;
        qsizetype current_index{0};
        QStringList new_files;
        QStringList overwritten_files;
        QStringList failed_files;
        bool detected_base_install{false};
        std::shared_ptr<std::atomic<bool>> canceled{std::make_shared<std::atomic<bool>>(false)};
    };

    // Install progress dialog
    QPointer<QProgressDialog> install_progress;
    std::unique_ptr<NandInstallSession> m_nand_install_session;
    QFuture<ContentManager::InstallResult> m_nand_install_future;
    QFutureWatcher<ContentManager::InstallResult>* m_nand_install_watcher = nullptr;

    // Last game booted, used for multi-process apps
    QString last_filename_booted;

    // Applets
    QtAmiiboSettingsDialog* cabinet_applet = nullptr;
    QtControllerSelectorDialog* controller_applet = nullptr;
    QtProfileSelectionDialog* profile_select_applet = nullptr;
    QDialog* error_applet = nullptr;
    QtSoftwareKeyboardDialog* software_keyboard = nullptr;
    QtNXWebEngineView* web_applet = nullptr;
#ifdef YUZU_USE_QT_WEB_ENGINE
    QFuture<void> web_applet_extract_future;
    QFutureWatcher<void>* web_applet_extract_watcher = nullptr;
    QProgressDialog* web_applet_progress = nullptr;
    QTimer* web_applet_poll_timer = nullptr;
    QAction* web_applet_exit_action = nullptr;
    u64 web_applet_session_id = 0;
    bool web_applet_js_in_flight = false;
#endif

    // True if amiibo file select is visible
    bool is_amiibo_file_select_active{};

    // True if load file select is visible
    bool is_load_file_select_active{};

    // True if TAS recording dialog is visible
    bool is_tas_recording_dialog_active{};
    bool m_is_closing_window{false};
    bool m_process_exit_prepared{false};

#ifdef __unix__
    QSocketNotifier* sig_interrupt_notifier;
    static std::array<int, 3> sig_interrupt_fds;
#endif

    std::filesystem::path GetEdenCommand();

    void CreateShortcut(const std::string& game_path, const u64 program_id,
                        const std::string& game_title, QtCommon::Game::ShortcutTarget target,
                        std::string arguments, const bool needs_title);

    FloatingTranslateButton* floating_translate_button{nullptr};
    GameTranslator* m_game_translator{nullptr};
    InGameNotificationOverlay* in_game_notification{nullptr};
    QAction* storm_games_world_action{nullptr};
    QAction* storm_save_sync_action{nullptr};
    QAction* log_viewer_action{nullptr};
    QAction* reset_gamefix_action{nullptr};
    QAction* user_profiles_action{nullptr};
    QAction* settings_profiles_action{nullptr};
    QAction* auto_opt_action{nullptr};
    QAction* clear_shader_cache_action{nullptr};
    QAction* post_processing_action{nullptr};
    QAction* flush_memory_action{nullptr};
    PostProcessingDialog* m_post_processing_dialog{nullptr};
    QAction* quick_save_action{nullptr};
    QAction* quick_load_action{nullptr};
    QAction* save_state_manager_action{nullptr};
    QMenu* save_state_slots_menu{nullptr};
    QMenu* load_state_slots_menu{nullptr};
    std::array<QAction*, 10> save_slot_actions{};
    std::array<QAction*, 10> load_slot_actions{};
#ifdef _WIN32
    QWinEventNotifier* m_restore_notifier{nullptr};
    unsigned int m_wm_restore{0};
#endif
    void InitializeSingleInstanceListener();
    void ShutdownSingleInstanceListener();
    void RestoreAndActivateWindow();

    void SetupTrayIcon() {
        InitializeSystemTray();
    }
    void UpdateVolumePopupStyle();
    QString m_last_status_style_key;
    void InitializeSystemTray();
    void UpdateSystemTrayStrings();
    class QSystemTrayIcon* m_tray_icon{nullptr};
    QMenu* m_tray_menu{nullptr};
    QAction* m_tray_header_action{nullptr};
    QAction* m_tray_restore_action{nullptr};
    QAction* m_tray_pause_action{nullptr};
    QAction* m_tray_settings_action{nullptr};
    QAction* m_tray_about_action{nullptr};
    QAction* m_tray_exit_action{nullptr};
    QPushButton* shader_status_button = nullptr;
    std::atomic<u64> m_addons_scan_gen{0};
    std::atomic<bool> m_addons_stop{false};
    std::unique_ptr<Common::ThreadWorker> m_addons_worker;
    std::jthread m_audio_warmup_thread;
    std::optional<std::string> m_loaded_language;
    bool m_hid_initialized{false};

protected:
    void dropEvent(QDropEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
};
