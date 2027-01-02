// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2014 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "storm_switch/main_window_internal.h"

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

static inline void ApplyWindowsTitleBarDarkMode(HWND hwnd, bool enabled) {
    if (!hwnd)
        return;
    BOOL val = enabled ? TRUE : FALSE;
    // 20 = Win11/21H2+
    if (SUCCEEDED(DwmSetWindowAttribute(hwnd, 20, &val, sizeof(val))))
        return;
    // 19 = pre-21H2
    DwmSetWindowAttribute(hwnd, 19, &val, sizeof(val));
}

static inline void ApplyDarkToTopLevel(QWidget* w, bool on) {
    if (!w || !w->isWindow())
        return;
    const auto wid = w->internalWinId();
    if (!wid)
        return;
    ApplyWindowsTitleBarDarkMode(reinterpret_cast<HWND>(wid), on);
}

#include <QFontMetrics>
#include <QGroupBox>
#include <QDialogButtonBox>
#include <QPushButton>
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_ecosystem_profile.h"
#include "storm_switch/common/storm_theme.h"
#include "storm_switch/configuration/storm_ui_structure_helper.h"

static inline void EnsureModalDialogScalableAndStyled(QWidget* w) {
    auto* dlg = qobject_cast<QDialog*>(w);
    if (!dlg || !dlg->isWindow()) {
        return;
    }
    if (dlg->inherits("InGameNotification") || dlg->inherits("PerformanceOverlay") ||
        dlg->inherits("FloatingTranslateButton")) {
        return;
    }

    // 1. Unified STORM MONOLITH 4.0.0 modal dialog styling via StormDesign::ApplyDialogDesign
    StormDesign::ApplyDialogDesign(dlg);

    // 2. Localize and style all Cancel buttons across all dialogs, message boxes, and progress dialogs
    // A-10: style via dynamic property [isCancelButton="true"] matched by global/dialog QSS
    // instead of attaching a duplicate per-button stylesheet on every QEvent::Show.
    auto style_cancel_btn = [](QPushButton* btn) {
        if (!btn) return;
        const QString cancel_text = StormCancelText();
        if (btn->text() != cancel_text) {
            btn->setText(cancel_text);
        }
        StormDesign::ApplyDynamicProperty(btn, "isCancelButton", true);
        btn->setCursor(Qt::PointingHandCursor);
        StormDesign::EnsureButtonTextFit(btn);
    };

    auto is_cancel_text = [](const QString& txt) {
        const QString clean = txt.trimmed().remove(QLatin1Char('&')).toLower();
        return clean == QStringLiteral("cancel") ||
               clean == QStringLiteral("отмена") ||
               clean == QStringLiteral("отменить") ||
               clean == QStringLiteral("abbrechen") ||
               clean == QStringLiteral("annuler") ||
               clean == QStringLiteral("cancelar") ||
               clean == QStringLiteral("annulla") ||
               clean == QStringLiteral("取消") ||
               clean == QStringLiteral("キャンセル") ||
               clean == QStringLiteral("취소") ||
               clean == QStringLiteral("anuluj") ||
               clean == QStringLiteral("скасувати") ||
               clean == QStringLiteral("إلغاء");
    };

    for (auto* box : dlg->findChildren<QDialogButtonBox*>()) {
        if (auto* btn = box->button(QDialogButtonBox::Cancel)) {
            style_cancel_btn(btn);
        }
        for (auto* btn : box->findChildren<QPushButton*>()) {
            if (box->buttonRole(btn) == QDialogButtonBox::RejectRole || is_cancel_text(btn->text())) {
                style_cancel_btn(btn);
            }
        }
    }

    for (auto* btn : dlg->findChildren<QPushButton*>()) {
        if (is_cancel_text(btn->text()) || btn->objectName().contains(QStringLiteral("cancel"), Qt::CaseInsensitive)) {
            style_cancel_btn(btn);
        }
    }

    QScreen* scr = dlg->screen();
    if (!scr && dlg->parentWidget()) {
        scr = dlg->parentWidget()->screen();
    }
    if (!scr) {
        scr = QGuiApplication::primaryScreen();
    }
    const QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1040);
    const int max_w = std::max(480, avail.width() - 36);
    const int max_h = std::max(360, avail.height() - 56);

    for (auto* sa : dlg->findChildren<QScrollArea*>()) {
        sa->setWidgetResizable(true);
        sa->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
    }

    // 2. Ensure QGroupBox titles are never clipped horizontally
    for (auto* gb : dlg->findChildren<QGroupBox*>()) {
        if (!gb->title().isEmpty()) {
            QFont f = gb->font();
            f.setBold(true);
            const QFontMetrics fm(f);
            const int extra = gb->isCheckable() ? 58 : 38;
            const int needed = std::min(fm.horizontalAdvance(gb->title()) + extra, std::max(200, max_w - 60));
            if (gb->minimumWidth() < needed && gb->maximumWidth() >= needed) {
                gb->setMinimumWidth(needed);
            }
        }
    }

    // 3. Clamp minimumSize, maximumSize, and current size to available screen geometry
    const bool is_fixed = (dlg->minimumSize() == dlg->maximumSize()) && (dlg->minimumWidth() > 0);
    if (!is_fixed) {
        dlg->setSizeGripEnabled(true);
        if (dlg->minimumWidth() > max_w || dlg->minimumHeight() > max_h) {
            dlg->setMinimumSize(std::min(dlg->minimumWidth(), max_w),
                                std::min(dlg->minimumHeight(), max_h));
        }
        if (dlg->maximumHeight() > max_h || dlg->maximumWidth() > max_w) {
            dlg->setMaximumSize(std::min(dlg->maximumWidth(), max_w),
                                std::min(dlg->maximumHeight(), max_h));
        }
        if (!dlg->isMaximized() && !dlg->isFullScreen()) {
            const QString obj_name = dlg->objectName();
            const bool is_exempt =
                (obj_name == QStringLiteral("UpdateDialog")) ||
                (obj_name == QStringLiteral("QtSoftwareKeyboardDialog")) ||
                (obj_name == QStringLiteral("OverlayDialog")) ||
                dlg->property("stormCompactModal").toBool();
            const bool is_major_modal =
                !is_exempt &&
                (dlg->inherits("QMessageBox") == false) &&
                (dlg->inherits("QInputDialog") == false) &&
                (dlg->inherits("QFileDialog") == false) &&
                (dlg->inherits("QColorDialog") == false) &&
                (obj_name == QStringLiteral("ConfigureDialog") ||
                 obj_name == QStringLiteral("ConfigurePerGame") ||
                 obj_name == QStringLiteral("CrashReportDialog") ||
                 obj_name == QStringLiteral("AboutDialog") ||
                 obj_name == QStringLiteral("LogViewerDialog") ||
                 obj_name == QStringLiteral("GuideDialog") ||
                 obj_name == QStringLiteral("AmiiboBrowserDialog") ||
                 obj_name == QStringLiteral("CheatsDialog") ||
                 obj_name == QStringLiteral("ModManagerDialog") ||
                 obj_name == QStringLiteral("GameFixDialog") ||
                 obj_name == QStringLiteral("SettingsProfilesDialog") ||
                 obj_name == QStringLiteral("NandManagerDialog") ||
                 obj_name == QStringLiteral("StormSaveSyncDialog") ||
                 obj_name == QStringLiteral("StormSaveConflictDialog") ||
                 obj_name == QStringLiteral("StormGamesWorldDialog") ||
                 obj_name == QStringLiteral("OnlineToolsDialog") ||
                 obj_name == QStringLiteral("PostProcessingDialog") ||
                 obj_name == QStringLiteral("GameTranslator") ||
                 obj_name == QStringLiteral("FirstRunWizard") ||
                 (dlg->width() >= 600 || dlg->height() >= 420));

            int target_w = std::min(dlg->width(), max_w);
            int target_h = std::min(dlg->height(), max_h);
            QWidget* main_win = dlg->parentWidget() ? dlg->parentWidget()->window() : nullptr;
            if (is_major_modal) {
                const QRect host_rect = (main_win && main_win->isVisible() && !main_win->isMinimized())
                                            ? QRect(main_win->x(), main_win->y(), main_win->width(), main_win->height())
                                            : avail;
                // STORM PRISM Law 80 / DEF-030: exact 90% width x 90% height of main window (-10% W, -10% H).
                target_w = std::clamp(qRound(host_rect.width() * 0.90), std::min(640, max_w), max_w);
                target_h = std::clamp(qRound(host_rect.height() * 0.90), std::min(420, max_h), max_h);
                if (dlg->minimumWidth() > target_w || dlg->minimumHeight() > target_h) {
                    dlg->setMinimumSize(std::min(dlg->minimumWidth(), target_w),
                                        std::min(dlg->minimumHeight(), target_h));
                }
            }
            if (target_w != dlg->width() || target_h != dlg->height()) {
                dlg->resize(target_w, target_h);
            }
            int nx = dlg->x();
            int ny = dlg->y();
            if (is_major_modal) {
                const QRect host_rect = (main_win && main_win->isVisible() && !main_win->isMinimized())
                                            ? QRect(main_win->x(), main_win->y(), main_win->width(), main_win->height())
                                            : avail;
                nx = host_rect.x() + (host_rect.width() - target_w) / 2;
                ny = host_rect.y() + (host_rect.height() - target_h) / 2;
            }
            const int frame_extra_h = std::max(32, dlg->frameGeometry().height() - dlg->height());
            const int frame_extra_w = std::max(8, dlg->frameGeometry().width() - dlg->width());
            if (nx + target_w + frame_extra_w > avail.right()) {
                nx = avail.right() - target_w - frame_extra_w - 4;
            }
            if (ny + target_h + frame_extra_h > avail.bottom()) {
                ny = avail.bottom() - target_h - frame_extra_h - 4;
            }
            if (nx < avail.left() + 4) {
                nx = avail.left() + 4;
            }
            if (ny < avail.top() + 4) {
                ny = avail.top() + 4;
            }
            if (nx != dlg->x() || ny != dlg->y()) {
                dlg->move(nx, ny);
            }
        }
    }
}

namespace {
struct TitlebarFilter final : QObject {
    bool dark;
    bool in_filter{false};
    explicit TitlebarFilter(bool is_dark) : QObject(qApp), dark(is_dark) {}

    void setDark(bool is_dark) {
        dark = is_dark;
    }

    void onFocusChanged(QWidget*, QWidget* now) {
        if (now && !in_filter) {
            in_filter = true;
            ApplyDarkToTopLevel(now->window(), dark);
            in_filter = false;
        }
    }

    bool eventFilter(QObject* obj, QEvent* ev) override {
        if (in_filter) {
            return QObject::eventFilter(obj, ev);
        }
        if (auto* w = qobject_cast<QWidget*>(obj)) {
            switch (ev->type()) {
            case QEvent::Show:
                in_filter = true;
                ApplyDarkToTopLevel(w, dark);
                EnsureModalDialogScalableAndStyled(w);
                if (auto* box = qobject_cast<QDialogButtonBox*>(w)) {
                    if (auto* btn = box->button(QDialogButtonBox::Cancel)) {
                        const QString cancel_text = StormCancelText();
                        if (btn->text() != cancel_text) {
                            btn->setText(cancel_text);
                        }
                        StormDesign::ApplyDynamicProperty(btn, "isCancelButton", true);
                        StormDesign::EnsureButtonTextFit(btn);
                    }
                }
                if (auto* btn = qobject_cast<QPushButton*>(w)) {
                    const QString clean = btn->text().trimmed().remove(QLatin1Char('&')).toLower();
                    if (clean == QStringLiteral("cancel") || clean == QStringLiteral("отмена") ||
                        btn->objectName().contains(QStringLiteral("cancel"), Qt::CaseInsensitive)) {
                        const QString cancel_text = StormCancelText();
                        if (btn->text() != cancel_text) {
                            btn->setText(cancel_text);
                        }
                        StormDesign::ApplyDynamicProperty(btn, "isCancelButton", true);
                    }
                    StormDesign::EnsureButtonTextFit(btn);
                }
                in_filter = false;
                break;
            case QEvent::WindowStateChange:
                in_filter = true;
                ApplyDarkToTopLevel(w, dark);
                in_filter = false;
                break;
            default:
                break;
            }
        }
        return QObject::eventFilter(obj, ev);
    }
};

static TitlebarFilter* g_filter = nullptr;
static QMetaObject::Connection g_focusConn;

} // namespace

namespace MainWindowInternal {
void ApplyGlobalDarkTitlebar(bool is_dark) {
    static bool in_apply = false;
    if (in_apply)
        return;
    in_apply = true;
    if (!g_filter) {
        g_filter = new TitlebarFilter(is_dark);
        qApp->installEventFilter(g_filter);
        g_focusConn = QObject::connect(qApp, &QApplication::focusChanged, g_filter,
                                       &TitlebarFilter::onFocusChanged);
    } else {
        g_filter->setDark(is_dark);
    }
    for (QWidget* w : QApplication::topLevelWidgets()) {
        ApplyDarkToTopLevel(w, is_dark);
    }
    in_apply = false;
}

void RemoveTitlebarFilter() {
    if (!g_filter)
        return;
    qApp->removeEventFilter(g_filter);
    QObject::disconnect(g_focusConn);
    delete g_filter;
    g_filter = nullptr;
}

} // namespace MainWindowInternal
#endif

#ifdef YUZU_CRASH_DUMPS
#include "storm_switch/breakpad.h"
#endif

using namespace Common::Literals;

#include "qt_common/discord/discord.h"

#ifdef USE_DISCORD_PRESENCE
#include "qt_common/discord/discord_impl.h"
#endif

#ifdef QT_STATICPLUGIN
#include <QtPlugin>

#if defined(_WIN32)
Q_IMPORT_PLUGIN(QWindowsIntegrationPlugin);
#elif defined(__APPLE__)
Q_IMPORT_PLUGIN(QCocoaIntegrationPlugin)
#endif

#endif

#ifdef _WIN32
#include <windows.h>
extern "C" {
// tells Nvidia and AMD drivers to use the dedicated GPU by default on laptops with switchable
// graphics
__declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

constexpr int default_mouse_hide_timeout = 2500;
constexpr int default_input_update_timeout = 16;

const int MainWindow::max_recent_files_item;

namespace MainWindowInternal {

void EnsureVkDeviceRecordsPopulated(std::vector<VkDeviceInfo::Record>& records, QWindow* window_handle) {
    if (!records.empty()) {
        return;
    }
    VkDeviceInfo::PopulateRecords(records, window_handle);
}

ExtraStormSessionBackup s_extra_session_backup;
AutoFixSnapshot s_autofix_snapshot;

extern const std::array<std::pair<u32, const char*>, 5> default_game_icon_sizes;
const std::array<std::pair<u32, const char*>, 5> default_game_icon_sizes{
    std::make_pair(0, QT_TRANSLATE_NOOP("MainWindow", "None")),
    std::make_pair(32, QT_TRANSLATE_NOOP("MainWindow", "Small (32x32)")),
    std::make_pair(64, QT_TRANSLATE_NOOP("MainWindow", "Standard (64x64)")),
    std::make_pair(128, QT_TRANSLATE_NOOP("MainWindow", "Large (128x128)")),
    std::make_pair(256, QT_TRANSLATE_NOOP("MainWindow", "Full Size (256x256)")),
};

QString GetTranslatedGameIconSize(size_t index) {
    return QCoreApplication::translate("MainWindow", default_game_icon_sizes[index].second);
}

} // namespace MainWindowInternal

#ifndef _WIN32
// TODO(crueter): carboxyl does this, is it needed in qml?
inline static bool isDarkMode() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    const auto scheme = QGuiApplication::styleHints()->colorScheme();
    return scheme == Qt::ColorScheme::Dark;
#else
    const QPalette defaultPalette;
    const auto text = defaultPalette.color(QPalette::WindowText);
    const auto window = defaultPalette.color(QPalette::Window);
    return text.lightness() > window.lightness();
#endif // QT_VERSION
}
#endif // _WIN32

static MainWindow* s_main_window_instance = nullptr;

MainWindow* MainWindow::GetInstance() {
    return s_main_window_instance;
}

QString MainWindow::GetGameTitleByProgramId(u64 program_id) const {
    if (!game_list) {
        return QString();
    }
    auto* model = game_list->GetModel();
    if (!model) {
        return QString();
    }
    auto* root = model->invisibleRootItem();
    if (!root) {
        return QString();
    }

    std::function<QString(QStandardItem*)> searchItem = [&](QStandardItem* item) -> QString {
        if (!item) return QString();
        const auto prog_id_val = item->data(GameListItemPath::ProgramIdRole);
        if (prog_id_val.isValid() && prog_id_val.toULongLong() == program_id) {
            const QString title = item->data(GameListItemPath::TitleRole).toString().trimmed();
            if (!title.isEmpty()) {
                return title;
            }
        }
        for (int r = 0; r < item->rowCount(); ++r) {
            auto* child = item->child(r, 0);
            if (child) {
                const QString found = searchItem(child);
                if (!found.isEmpty()) {
                    return found;
                }
            }
        }
        return QString();
    };

    return searchItem(root);
}

class StormEscModalFilter final : public QObject {
public:
    explicit StormEscModalFilter(QObject* parent = nullptr) : QObject(parent) {}

protected:
    bool eventFilter(QObject* obj, QEvent* event) override {
        if (event->type() == QEvent::KeyPress) {
            auto* keyEvent = static_cast<QKeyEvent*>(event);
            if (keyEvent->key() == Qt::Key_Escape) {
                if (QApplication::activePopupWidget()) {
                    return false;
                }
                if (auto* le = qobject_cast<QLineEdit*>(obj)) {
                    if (!le->text().isEmpty()) {
                        le->clear();
                        return true;
                    }
                }
                QDialog* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if (!dlg) {
                    dlg = qobject_cast<QDialog*>(QApplication::activeWindow());
                }
                if (!dlg) {
                    QWidget* w = qobject_cast<QWidget*>(obj);
                    while (w) {
                        if (auto* d = qobject_cast<QDialog*>(w)) {
                            dlg = d;
                            break;
                        }
                        w = w->parentWidget();
                    }
                }
                if (dlg) {
                    if (!dlg->property("isKeyCapturing").toBool()) {
                        dlg->reject();
                        return true;
                    }
                }
            }
        }
        return QObject::eventFilter(obj, event);
    }
};

namespace {

// A-06: configuration versioning. The stored "config_version" used to be compared with a frozen
// "15.2.0" literal, so no settings migration could ever run on upgrade.
using ConfigVersion = std::array<int, 3>;

// Parses "19.0.1", "v19.0.1" or "19.0.1-rc1" into {19, 0, 1}. Missing parts are 0.
ConfigVersion ParseConfigVersion(std::string_view text) {
    ConfigVersion version{0, 0, 0};
    size_t part = 0;
    int value = 0;
    bool in_number = false;
    for (const char c : text) {
        if (c >= '0' && c <= '9') {
            value = (std::min)(value * 10 + (c - '0'), 1000000);
            in_number = true;
        } else if (c == '.') {
            if (part < version.size()) {
                version[part] = value;
            }
            ++part;
            value = 0;
            in_number = false;
            if (part >= version.size()) {
                break;
            }
        } else if (in_number || part > 0) {
            break; // suffix such as "-rc1" or "-dirty"
        }
    }
    if (in_number && part < version.size()) {
        version[part] = value;
    }
    return version;
}

// Version written to the configuration: the real build version, with the engine version as a
// fallback for local builds without a tag.
std::string CurrentConfigVersion() {
    std::string version{Common::g_build_version};
    if (ParseConfigVersion(version) == ConfigVersion{0, 0, 0}) {
        version = Core::StormEngine::STORM_ENGINE_VERSION;
    }
    return version;
}

struct ConfigMigration {
    ConfigVersion version;   ///< First build that ships the change.
    const char* description; ///< Written to the log when the migration runs.
    void (*apply)();         ///< Changes Settings::values / UISettings::values in place.
};

// Settings migrations for configurations written by an older build. Each entry runs once, in
// order, when the stored config_version is older than `version` and the current build is at
// least `version`. Add an entry when a release changes a default that existing users must
// receive as well (fresh installs get it from the defaults directly).
const std::vector<ConfigMigration>& GetConfigMigrations() {
    static const std::vector<ConfigMigration> migrations{
        {{20, 0, 0},
         "Migrate legacy default BC1 ASTC recompression to Uncompressed (preserves smooth alpha)",
         [] {
             if (Settings::values.astc_recompression.GetValue() ==
                 Settings::AstcRecompression::Bc1) {
                 Settings::values.astc_recompression.SetValue(
                     Settings::AstcRecompression::Uncompressed);
             }
         }},
    };
    return migrations;
}
} // namespace

MainWindow::MainWindow(bool has_broken_vulkan)
    : ui{std::make_unique<Ui::MainWindow>()},
      input_subsystem{std::make_shared<InputCommon::InputSubsystem>()}, user_data_migrator{this} {
    s_main_window_instance = this;
    // A-01: startup profiling, logged once the constructor has finished its synchronous part.
    QElapsedTimer ctor_timer;
    ctor_timer.start();
    ConfigurationShared::SetGlobalSettingChangeCallback([this]() {
        this->OnDynamicSettingChangedFromUI();
    });
    QtCommon::Init(this);

    Common::FS::CreateStormPaths();
    std::error_code cfg_ec;
    const auto global_cfg_file = Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "qt-config.ini";
    const bool had_existing_config_file =
        std::filesystem::exists(global_cfg_file, cfg_ec) &&
        std::filesystem::file_size(global_cfg_file, cfg_ec) > 64;
    this->config = std::make_unique<QtConfig>();

    // A-07: a fresh install uses the defaults declared in common/settings.h, the single source of
    // truth shared with Android and the per-game configuration. The former "Zero-Regression
    // Baseline" list here repeated 27 of those defaults and silently changed two of them for new
    // desktop users only: gpu_accuracy High (settings.h: Normal, lower FPS) and
    // astc_recompression BC1 (settings.h: Uncompressed, BC1 has 1-bit alpha and breaks smooth
    // transparency). Platform-specific defaults belong in settings.h (#ifdef), not here.
    // Changes for existing configurations go through GetConfigMigrations().

    // A-06: the config version follows the real build version, and settings migrations from
    // GetConfigMigrations() are applied in order when an older configuration is loaded.
    const std::string current_config_version = CurrentConfigVersion();
    if (UISettings::values.config_version.GetValue().empty() && !had_existing_config_file) {
        LOG_INFO(Frontend, "Fresh configuration detected. Using default settings (version '{}')",
                 current_config_version);

        UISettings::values.config_version.SetValue(current_config_version);
        config->SaveAllValues();
    } else if (UISettings::values.config_version.GetValue() != current_config_version) {
        const std::string stored_version = UISettings::values.config_version.GetValue();
        const ConfigVersion from_version = ParseConfigVersion(stored_version);
        const ConfigVersion to_version = ParseConfigVersion(current_config_version);
        if (from_version > to_version) {
            LOG_WARNING(Frontend, "Configuration was written by a newer build ('{}'), running '{}'",
                        stored_version, current_config_version);
        }
        for (const ConfigMigration& migration : GetConfigMigrations()) {
            if (migration.version > from_version && migration.version <= to_version) {
                LOG_INFO(Frontend, "Applying settings migration {}.{}.{}: {}", migration.version[0],
                         migration.version[1], migration.version[2], migration.description);
                migration.apply();
            }
        }
        LOG_INFO(Frontend, "Configuration version updated: '{}' -> '{}'",
                 stored_version.empty() ? std::string{"none"} : stored_version,
                 current_config_version);
        UISettings::values.config_version.SetValue(current_config_version);
        config->SaveAllValues();
    }

    if (user_data_migrator.migrated) {
        // Sort-of hack whereby we only move the old dir if it's a subfolder of the user dir

        using namespace Common::FS;

        static constexpr const std::array<const EdenPath, 4> paths = {
            EdenPath::NANDDir, EdenPath::SDMCDir, EdenPath::DumpDir, EdenPath::LoadDir};

        for (const EdenPath& path : paths) {
            std::string str_path = Common::FS::GetEdenPathString(path);
            if (str_path.starts_with(user_data_migrator.selected_emu.get_user_dir())) {
                boost::replace_all(
                    str_path, user_data_migrator.selected_emu.lower_name().toStdString(), "storm_switch");
                Common::FS::SetEdenPath(path, str_path);
            }
        }
    }

#ifdef __unix__
    SetupSigInterrupts();
#endif

    // Multi-NAND Profile support: apply active NAND profile if configured
    const std::string active_nand_p = GetActiveNandProfileName();
    if (!active_nand_p.empty() && active_nand_p != "Default") {
        const auto custom_nand_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir) / "nand_profiles" / active_nand_p;
        if (std::filesystem::exists(custom_nand_dir)) {
            Common::FS::SetEdenPath(Common::FS::EdenPath::NANDDir, custom_nand_dir);
            LOG_INFO(Frontend, "Using custom active NAND profile: '{}' at '{}'", active_nand_p, custom_nand_dir.string());
        }
    }

    SetGamemodeEnabled(UISettings::values.enable_gamemode.GetValue());

    UISettings::RestoreWindowState(config);

    StormEcosystemProfile::LoadAndApplyIfDefault();
    const std::string initial_language = UISettings::values.language.GetValue();
    LoadTranslation();
    m_loaded_language = initial_language;
    FrontendCommon::GenerateSettings();

    setAcceptDrops(true);
    ui->setupUi(this);
    statusBar()->hide();

    startup_icon_theme = QIcon::themeName();
    // fallback can only be set once, colorful theme icons are okay on both light/dark
    QIcon::setFallbackThemeName(QStringLiteral("colorful"));
    QIcon::setFallbackSearchPaths(QStringList(QStringLiteral(":/icons")));

    default_theme_paths = QIcon::themeSearchPaths();
    StormDesign::InstallGlobalAnimator();
    UpdateUITheme();

    SetDiscordEnabled(UISettings::values.enable_discord_presence.GetValue());
    discord_rpc->Update();

    play_time_manager = std::make_unique<PlayTime::PlayTimeManager>();
    in_game_notification = new InGameNotificationOverlay(this);

    const auto initial_game_list_mode = UISettings::values.game_list_mode.GetValue();
    InitializeWidgets();
    InitializeDebugWidgets();
    InitializeRecentFileMenuActions();
    CreateViewFeatureActions();
    SetupMenuIcons();
    InitializeHotkeys();
    UpdateMenuState();

    SetDefaultUIGeometry();
    RestoreUIState();

    ConnectMenuEvents();
    ConnectWidgetEvents();

    QTimer::singleShot(0, this, &MainWindow::EnsureHIDInitialized);

    UpdateWindowTitle();

    // Law 16: Global ESC Modal Dismissal filter
    qApp->installEventFilter(new StormEscModalFilter(this));

#ifdef ENABLE_UPDATE_CHECKER
    if (UISettings::values.check_for_updates) {
        // A-05: start the update check a few seconds after launch, so the request does not
        // compete with config loading, content scanning and game list population.
        QTimer::singleShot(5000, this, [this] {
            update_future = QtConcurrent::run(
                []() -> std::optional<Common::Net::Release> { return UpdateChecker::GetUpdate(); });

            update_watcher.connect(
                &update_watcher, &QFutureWatcher<std::optional<Common::Net::Release>>::finished,
                this, &MainWindow::OnEmulatorUpdateAvailable);

            update_watcher.setFuture(update_future);
        });

    }

#endif


    const QStringList startup_args = QApplication::arguments();
    const bool has_cli_boot = [&startup_args]() {
        auto is_known_cli_opt = [](const QString& a) {
            return a == QStringLiteral("-f") || a == QStringLiteral("-u") ||
                   a == QStringLiteral("-g") || a == QStringLiteral("-input-profile") ||
                   a == QStringLiteral("-qlaunch") || a == QStringLiteral("-hlaunch") ||
                   a == QStringLiteral("-setup") || a.startsWith(QStringLiteral("--"));
        };
        for (int i = 1; i < startup_args.size(); ++i) {
            const QString& a = startup_args[i];
            if ((a == QStringLiteral("-u") || a == QStringLiteral("-input-profile")) &&
                i + 1 < startup_args.size()) {
                ++i;
                continue;
            }
            if (a == QStringLiteral("-g") || a == QStringLiteral("-qlaunch") ||
                a == QStringLiteral("-hlaunch") || a == QStringLiteral("-setup") ||
                !is_known_cli_opt(a)) {
                return true;
            }
        }
        return false;
    }();

    // Pre-load TitleDB database in background thread immediately so it runs concurrently with
    // content provider discovery instead of waiting behind RegisteredCache::Refresh().
    if (!has_cli_boot) {
        QThreadPool::globalInstance()->start([] {
            TitleDB::TitleDatabase::Instance().EnsureLoaded();
        });
    }

    // A-01: content providers (RegisteredCache scan of NAND/SDMC), orphaned profile check,
    // dev key reload and game list population. For a plain GUI launch (no command line
    // arguments) this runs from the event loop right after the window is shown, so the first
    // frame is painted without waiting for disk scans. With command line arguments it stays
    // synchronous, because the argument parser below (-u, -g, -qlaunch, -hlaunch, -setup)
    // needs content providers and profiles to be ready.
    const auto run_content_startup = [this, has_cli_boot] {
        QElapsedTimer stage_timer;
        stage_timer.start();

        // Setup content providers.
        QtCommon::SetupContentProviders();
        const qint64 providers_ms = stage_timer.restart();

        // Check for orphaned profiles and reset profile data if necessary
        QtCommon::Content::FixProfiles();
        const qint64 profiles_ms = stage_timer.restart();

        if (Settings::values.use_dev_keys.GetValue()) {
            Core::Crypto::KeyManager::Instance().ReloadKeys();
        }
        const qint64 keys_ms = stage_timer.restart();

        if (!has_cli_boot) {
            game_list->PopulateAsync(UISettings::values.game_dirs);

            // A-05: SGW library scan warmup and silent cheats sync start well after the game
            // list, and only while the window is visible, no game is running and the PC is not
            // on battery power.
            QTimer::singleShot(10000, this, [this]() {
                if (IsIdleBackgroundWorkAllowed() && !UISettings::values.game_dirs.isEmpty()) {
                    StormGamesWorldDialog::StartBackgroundScanner();
                }
            });
            QTimer::singleShot(15000, this, [this]() {
                if (IsIdleBackgroundWorkAllowed()) {
                    StartSilentCheatsSync();
                }
            });
        }

        LOG_INFO(Frontend,
                 "Startup content init: providers {} ms, profiles {} ms, keys {} ms, game list "
                 "dispatch {} ms",
                 providers_ms, profiles_ms, keys_ms, stage_timer.elapsed());
    };

    const bool defer_content_startup = startup_args.size() < 2;
    if (defer_content_startup) {
        // Queued before the 100 ms firmware decryption check below, so the order of
        // SetupContentProviders -> OnCheckFirmwareDecryption is preserved.
        QTimer::singleShot(0, this, run_content_startup);
    } else {
        run_content_startup();
    }
    // Gen keys if necessary (deferred off startup critical path)
    QTimer::singleShot(100, this, &MainWindow::OnCheckFirmwareDecryption);

#ifdef __unix__
    OnCheckGraphicsBackend();
#endif
    // A-05: the SGW dialog rescans the library itself when it is opened (and on game list
    // refresh), so the idle refresh only keeps its index reasonably fresh: every 30 minutes
    // instead of every 45 seconds, and never while a game runs, the window is hidden or
    // minimized, or the PC is on battery power.
    auto* sgw_scan_timer = new QTimer(this);
    connect(sgw_scan_timer, &QTimer::timeout, this, [this]() {
        if (IsIdleBackgroundWorkAllowed() && !UISettings::values.game_dirs.isEmpty()) {
            StormGamesWorldDialog::StartBackgroundScanner();
        }
    });
    sgw_scan_timer->start(30 * 60 * 1000);

    // Set up game list mode checkboxes; skip redundant SetGameListMode() when already matching.
    const auto requested_game_list_mode = UISettings::values.game_list_mode.GetValue();
    if (requested_game_list_mode != initial_game_list_mode) {
        SetGameListMode(requested_game_list_mode);
    } else {
        ui->action_Grid_View->setChecked(requested_game_list_mode == Settings::GameListMode::GridView);
        ui->action_Tree_View->setChecked(requested_game_list_mode == Settings::GameListMode::TreeView);
        ui->action_Carousel_View->setChecked(requested_game_list_mode == Settings::GameListMode::CarouselView);
        ui->action_Show_Game_Name->setEnabled(requested_game_list_mode != Settings::GameListMode::TreeView);
        CheckIconSize();
    }

    // make sure menubar has the arrow cursor instead of inheriting from this
    ui->menubar->setCursor(QCursor());
    statusBar()->setCursor(QCursor());

    mouse_hide_timer.setInterval(default_mouse_hide_timeout);
    connect(&mouse_hide_timer, &QTimer::timeout, this, &MainWindow::HideMouseCursor);
    connect(ui->menubar, &QMenuBar::hovered, this, &MainWindow::ShowMouseCursor);

    update_input_timer.setInterval(default_input_update_timeout);
    connect(&update_input_timer, &QTimer::timeout, this, &MainWindow::UpdateInputDrivers);
    update_input_timer.start();

    if (has_broken_vulkan) {
        UISettings::values.has_broken_vulkan = true;

        QMessageBox::warning(this, tr("Broken Vulkan Installation Detected"),
                             tr("Vulkan initialization failed during boot."));
#ifdef HAS_OPENGL
        Settings::values.renderer_backend = Settings::RendererBackend::OpenGL_GLSL;
#else
        Settings::values.renderer_backend = Settings::RendererBackend::Null;
#endif

        UpdateAPIText();
        renderer_status_button->setDisabled(true);
        renderer_status_button->setChecked(false);
    } else {
        // Defer heavy Vulkan device enumeration off startup critical path (150ms after show/game list)
        QTimer::singleShot(150, this, [this] {
            EnsureVkDeviceRecordsPopulated(vk_device_records, this->window()->windowHandle());
        });
    }

#if !defined(_WIN32)
    SDL_InitSubSystem(SDL_INIT_VIDEO);

    // Set a screensaver inhibition reason string. Currently passed to DBus by SDL and visible to
    // the user through their desktop environment.
    //: TRANSLATORS: This string is shown to the user to explain why yuzu needs to prevent the
    //: computer from sleeping
    QByteArray wakelock_reason = tr("Running a game").toUtf8();
    SDL_SetHint(SDL_HINT_SCREENSAVER_INHIBIT_ACTIVITY_NAME, wakelock_reason.data());

    // SDL disables the screen saver by default, and setting the hint
    // SDL_HINT_VIDEO_ALLOW_SCREENSAVER doesn't seem to work, so we just enable the screen saver
    // for now.
    SDL_EnableScreenSaver();
#endif

    SetupPrepareForSleep();

    // Duplicate UpdateUITheme() removed per plan item 25 to avoid extra layout recalculations
    UpdateStatusButtons();
    InitializeSystemTray();
    InitializeSingleInstanceListener();

    // M-04: Skip redundant OnLanguageChanged() if LoadTranslation() already applied target language.
    const std::string target_language = UISettings::values.language.GetValue();
    if (!m_loaded_language.has_value() || *m_loaded_language != target_language) {
        OnLanguageChanged(QString::fromStdString(target_language));
        m_loaded_language = target_language;
    }
    QTimer::singleShot(300, this, &MainWindow::CheckFirstRunWizard);
    QTimer::singleShot(1200, this, [this]() {
        if (!m_is_closing_window && !emulation_running) {
            CrashReportDialog::CheckAndShowPendingCrashReport(this);
        }
    });
    LOG_INFO(Frontend, "MainWindow synchronous construction took {} ms (content init {})",
             ctor_timer.elapsed(), defer_content_startup ? "deferred" : "synchronous");

    // M-05: Warm up audio device enumeration after first paint for both GUI and CLI launches.
    QTimer::singleShot(150, this, [this]() {
        if (m_is_closing_window || m_audio_warmup_thread.joinable()) {
            return;
        }
        // A-13: owned jthread with stop_token instead of detached audio warmup thread.
        m_audio_warmup_thread = std::jthread([](std::stop_token stoken) {
            if (stoken.stop_requested()) {
                return;
            }
            AudioCore::Sink::GetDeviceListForSink(Settings::AudioEngine::Auto, false);
            if (stoken.stop_requested()) {
                return;
            }
            AudioCore::Sink::GetDeviceListForSink(Settings::AudioEngine::Auto, true);
        });
    });

    QStringList args = QApplication::arguments();
    LOG_INFO(Frontend, "Processing command line args (count={}): {}", args.size(), args.join(QStringLiteral(" | ")).toStdString());

    if (args.size() < 2) {
        return;
    }

    QString game_path;
    bool should_launch_qlaunch = false;
    bool should_launch_hlaunch = false;
    bool should_launch_setup = false;
    bool has_gamepath = false;
    bool is_fullscreen = false;

    auto is_known_option = [](const QString& arg) {
        return arg == QStringLiteral("-f") ||
               arg == QStringLiteral("-u") ||
               arg == QStringLiteral("-g") ||
               arg == QStringLiteral("-input-profile") ||
               arg == QStringLiteral("-qlaunch") ||
               arg == QStringLiteral("-hlaunch") ||
               arg == QStringLiteral("-setup") ||
               arg.startsWith(QStringLiteral("--"));
    };

    // Preserves drag/drop functionality
    for (int i = 1; i < args.size(); ++i) {
        if (args[i] == QStringLiteral("-f")) {
            // Launch game in fullscreen mode
            is_fullscreen = true;
        } else if (args[i] == QStringLiteral("-u") && i < args.size() - 1) {
            // Launch game with a specific user
            int user_arg_idx = ++i;
            bool argument_ok;
            std::size_t selected_user = args[user_arg_idx].toUInt(&argument_ok);
            if (!argument_ok) {
                // try to look it up by username, only finds the first username that matches.
                std::string const user_arg_str = args[user_arg_idx].toStdString();
                auto const user_idx =
                    QtCommon::system->GetProfileManager().GetUserIndex(user_arg_str);
                if (user_idx != std::nullopt) {
                    selected_user = user_idx.value();
                } else {
                    LOG_ERROR(Frontend, "Invalid user argument '{}'", user_arg_str);
                    continue;
                }
            }
            if (QtCommon::system->GetProfileManager().UserExistsIndex(selected_user)) {
                Settings::values.current_user = s32(selected_user);
                user_flag_cmd_line = true;
            } else {
                LOG_ERROR(Frontend, "Selected user {} doesn't exist", selected_user);
            }
        } else if (args[i] == QStringLiteral("-g") && i < args.size() - 1) {
            // Launch game at path
            game_path = args[++i];
            while (i + 1 < args.size() && !is_known_option(args[i + 1])) {
                game_path += QStringLiteral(" ") + args[++i];
            }
            game_path.remove(QLatin1Char('\"'));
            has_gamepath = true;
        } else if (args[i] == QStringLiteral("-input-profile") && i < args.size() - 1) {
            auto& players = Settings::values.players.GetValue();
            players[0].profile_name = args[++i].toStdString();
        } else if (args[i] == QStringLiteral("-qlaunch")) {
            should_launch_qlaunch = true;
        } else if (args[i] == QStringLiteral("-hlaunch")) {
            should_launch_hlaunch = true;
        } else if (args[i] == QStringLiteral("-setup")) {
            should_launch_setup = true;
        } else if (!is_known_option(args[i])) {
            if (game_path.isEmpty()) {
                game_path = args[i];
            } else {
                game_path += QStringLiteral(" ") + args[i];
            }
            game_path.remove(QLatin1Char('\"'));
            has_gamepath = true;
        }
    }

    // Override fullscreen setting if gamepath or argument is provided
    if (has_gamepath || is_fullscreen) {
        ui->action_Fullscreen->setChecked(is_fullscreen);
    }

    const bool will_cli_boot =
        should_launch_setup || !game_path.isEmpty() || should_launch_qlaunch || should_launch_hlaunch;
    if (will_cli_boot) {
        EnsureHIDInitialized();
    }
    if (will_cli_boot && !is_fullscreen && !isVisible()) {
        show();
    }

    if (should_launch_setup) {
        LaunchFirmwareApplet(u64(Service::AM::AppletProgramId::Starter), std::nullopt);
    } else {
        if (!game_path.isEmpty()) {
            m_is_cmd_line_launch = true;
            LOG_INFO(Frontend, "Identified game path to boot: '{}'", game_path.toStdString());
            BootGame(game_path, ApplicationAppletParameters());
        } else if (should_launch_qlaunch) {
            LaunchFirmwareApplet(u64(Service::AM::AppletProgramId::QLaunch), std::nullopt);
        } else if (should_launch_hlaunch) {
            std::filesystem::path const sd_dir =
                Common::FS::GetEdenPathString(Common::FS::EdenPath::SDMCDir);
            auto const hbl_path = (sd_dir / "atmosphere" / "hbl.nsp").string();
            BootGame(
                QString::fromStdString(hbl_path),
                LibraryAppletParameters(0x010000000000100Dull, Service::AM::AppletId::QLaunch));
        }
    }
}

void MainWindow::EnsureHIDInitialized() {
    if (m_hid_initialized) {
        return;
    }
    m_hid_initialized = true;
    QtCommon::SetupHID();
    if (controller_dialog) {
        controller_dialog->refreshConfiguration();
    }
}

extern void StormDetachFallbackTranslator(QTranslator* base_translator);

MainWindow::~MainWindow() {
    m_addons_stop.store(true, std::memory_order_release);
    ++m_addons_scan_gen;
    if (m_addons_worker) {
        TitleDB::TitleDatabase::ShutdownIfCreated();
        m_addons_worker->WaitForRequests();
        m_addons_worker.reset();
    }
    if (m_audio_warmup_thread.joinable()) {
        m_audio_warmup_thread.request_stop();
        m_audio_warmup_thread.join();
    }
#ifdef YUZU_USE_QT_WEB_ENGINE
    ++web_applet_session_id;
    if (web_applet_poll_timer) {
        web_applet_poll_timer->stop();
    }
    if (web_applet_extract_watcher) {
        web_applet_extract_watcher->disconnect(this);
    }
    if (web_applet_extract_future.isRunning()) {
        web_applet_extract_future.waitForFinished();
    }
#endif
    if (game_list) {
        game_list->CancelPopulate();
    }
    StormDetachFallbackTranslator(&translator);
    ConfigurationShared::SetGlobalSettingChangeCallback(nullptr);
    if (s_main_window_instance == this) {
        s_main_window_instance = nullptr;
    }
    // will get automatically deleted otherwise
    if (render_window && render_window->parent() == nullptr) {
        delete render_window;
    }

    ShutdownSingleInstanceListener();
#ifdef _WIN32
    RemoveTitlebarFilter();
#endif
#ifdef __unix__
    ::close(sig_interrupt_fds[0]);
    ::close(sig_interrupt_fds[1]);
#endif
}

