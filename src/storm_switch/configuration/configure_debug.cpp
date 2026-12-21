#include <QHBoxLayout>
#include <QPushButton>
#include "storm_switch/common/storm_theme.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/configuration/storm_ui_structure_helper.h"
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2016 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <QCheckBox>
#include <QDesktopServices>
#include <QMessageBox>
#include <QUrl>
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/crypto/key_manager.h"
#include "qt_common/config/uisettings.h"
#include "ui_configure_debug.h"
#include "storm_switch/configuration/configure_debug.h"
#include "storm_switch/debugger/console.h"

ConfigureDebug::ConfigureDebug(const Core::System& system_, QWidget* parent)
    : QScrollArea(parent), ui{std::make_unique<Ui::ConfigureDebug>()}, system{system_} {
    ui->setupUi(this);

    storm_tier2_rewrite_checkbox = new QCheckBox(this);
    ui->gridLayout_4->removeItem(ui->verticalSpacer_4);
    ui->gridLayout_4->addWidget(storm_tier2_rewrite_checkbox, 7, 0);
    ui->gridLayout_4->addItem(ui->verticalSpacer_4, 8, 0);
    RetranslateUI();

    SetConfiguration();

    connect(ui->open_log_button, &QPushButton::clicked, []() {
        const auto path =
            QString::fromStdString(Common::FS::GetEdenPathString(Common::FS::EdenPath::LogDir));
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    });

    connect(ui->toggle_gdbstub, &QCheckBox::toggled,
            [&]() { ui->gdbport_spinbox->setEnabled(ui->toggle_gdbstub->isChecked()); });

    connect(ui->toggle_console, &QCheckBox::toggled, this, [](bool checked) {
        UISettings::values.show_console = checked;
        Debugger::ToggleConsole();
    });

    // Homebrew Arguments volumetric styling & quick pills
    StormUI::StructureEngine::StyleAsVolumetricCard(ui->groupBox_3);

    const auto pal = StormTheme::GetThemePalette();
    ui->homebrew_args_edit->setStyleSheet(QStringLiteral(
        "QLineEdit { border: 1px solid %1; border-radius: 7px; padding: 6px 10px; background: %2; color: %3; font-family: 'Consolas', 'Cascadia Mono', monospace; font-size: 12.5px; }"
        "QLineEdit:focus { border: 1px solid %4; }"
    ).arg(pal.border, pal.inputBg, pal.textPrimary, pal.accent));

    ui->homebrew_args_edit->setClearButtonEnabled(true);
    ui->homebrew_args_edit->setPlaceholderText(
        StormLang(QStringLiteral("Например: --verbose -noglsl"),
                  QStringLiteral("Example: --verbose -noglsl"),
                  QStringLiteral("Z. B.: --verbose -noglsl"),
                  QStringLiteral("Exemple : --verbose -noglsl"),
                  QStringLiteral("例如: --verbose -noglsl"),
                  QStringLiteral("例: --verbose -noglsl")));

    auto* pills_layout = new QHBoxLayout();
    pills_layout->setSpacing(6);
    pills_layout->setContentsMargins(0, 4, 0, 0);

    auto create_pill = [this, &pal](const QString& arg) {
        auto* btn = new QPushButton(arg, this);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setStyleSheet(QStringLiteral(
            "QPushButton { background: %1; border: 1px solid %2; border-radius: 5px; padding: 3px 10px; color: %3; font-family: 'Consolas', 'Cascadia Mono', monospace; font-size: 11.5px; font-weight: 600; }"
            "QPushButton:hover { background: %4; border: 1px solid %5; color: %5; }"
        ).arg(pal.surface, pal.border, pal.textSecondary, pal.cardAlt, pal.accent));
        connect(btn, &QPushButton::clicked, this, [this, arg]() {
            QString current = ui->homebrew_args_edit->text().trimmed();
            if (current.isEmpty()) {
                ui->homebrew_args_edit->setText(arg);
            } else if (!current.contains(arg)) {
                ui->homebrew_args_edit->setText(current + QStringLiteral(" ") + arg);
            }
        });
        return btn;
    };

    pills_layout->addStretch(1);
    pills_layout->addWidget(create_pill(QStringLiteral("--verbose")));
    pills_layout->addWidget(create_pill(QStringLiteral("-noglsl")));

    ui->verticalLayout_5->addLayout(pills_layout);
}

ConfigureDebug::~ConfigureDebug() = default;

void ConfigureDebug::SetConfiguration() {
    const bool runtime_lock = !system.IsPoweredOn();
    ui->toggle_gdbstub->setChecked(Settings::values.use_gdbstub.GetValue());
    ui->gdbport_spinbox->setEnabled(Settings::values.use_gdbstub.GetValue());
    ui->gdbport_spinbox->setValue(Settings::values.gdbstub_port.GetValue());
    std::string effective_filter = Settings::values.log_filter.GetValue();
    if (effective_filter.empty() || effective_filter == "*:Warning") {
        effective_filter = "*:Info";
    }
    ui->log_filter_edit->setText(QString::fromStdString(effective_filter));
    ui->flush_line->setChecked(Settings::values.log_flush_line.GetValue());
    ui->censor_username->setChecked(Settings::values.censor_username.GetValue());
    ui->reporting_services->setChecked(Settings::values.reporting_services.GetValue());
    ui->dump_audio_commands->setChecked(Settings::values.dump_audio_commands.GetValue());
    ui->quest_flag->setChecked(Settings::values.quest_flag.GetValue());
    ui->quest_flag->setVisible(false);
    if (ui->serial_battery_edit) {
        ui->serial_battery_edit->setVisible(false);
    }
    if (ui->serial_board_edit) {
        ui->serial_board_edit->setVisible(false);
    }
    ui->use_dev_keys->setChecked(Settings::values.use_dev_keys.GetValue());
    ui->use_debug_asserts->setChecked(Settings::values.use_debug_asserts.GetValue());
    ui->use_auto_stub->setChecked(Settings::values.use_auto_stub.GetValue());
    if (storm_tier2_rewrite_checkbox) {
        storm_tier2_rewrite_checkbox->setEnabled(runtime_lock);
        storm_tier2_rewrite_checkbox->setChecked(Settings::values.storm_tier2_rewrite.GetValue());
    }
    ui->enable_all_controllers->setChecked(Settings::values.enable_all_controllers.GetValue());
    ui->extended_logging->setChecked(Settings::values.extended_logging.GetValue());
    ui->perform_vulkan_check->setChecked(Settings::values.perform_vulkan_check.GetValue());
    ui->serial_battery_edit->setText(
        QString::number(Settings::values.serial_battery.GetValue())
    );
    ui->serial_board_edit->setText(
        QString::number(Settings::values.serial_unit.GetValue())
    );
#ifdef YUZU_USE_QT_WEB_ENGINE
    ui->disable_web_applet->setChecked(Settings::values.disable_web_applet.GetValue());
#else
    ui->disable_web_applet->setChecked(true);
#endif

    // Always editable in settings dialog
    (void)runtime_lock;
    ui->homebrew_args_edit->setEnabled(true);
    ui->homebrew_args_edit->setText(
        QString::fromStdString(Settings::values.program_args.GetValue()));
    {
        [[maybe_unused]] const QSignalBlocker blocker(ui->toggle_console);
        ui->toggle_console->setEnabled(true);
        ui->toggle_console->setChecked(UISettings::values.show_console.GetValue());
    }
    ui->fs_access_log->setEnabled(true);
    ui->fs_access_log->setChecked(Settings::values.enable_fs_access_log.GetValue());
    ui->enable_renderdoc_hotkey->setEnabled(true);
    ui->enable_renderdoc_hotkey->setChecked(Settings::values.enable_renderdoc_hotkey.GetValue());
    ui->disable_buffer_reorder->setEnabled(true);
    ui->disable_buffer_reorder->setChecked(Settings::values.disable_buffer_reorder.GetValue());
    ui->enable_graphics_debugging->setEnabled(true);
    ui->enable_graphics_debugging->setChecked(Settings::values.renderer_debug.GetValue());
    ui->enable_shader_feedback->setEnabled(true);
    ui->enable_shader_feedback->setChecked(Settings::values.renderer_shader_feedback.GetValue());
    ui->enable_nsight_aftermath->setEnabled(true);
    ui->enable_nsight_aftermath->setChecked(Settings::values.enable_nsight_aftermath.GetValue());
    ui->dump_guest_shaders->setEnabled(true);
    ui->dump_guest_shaders->setChecked(Settings::values.dump_guest_shaders.GetValue());
    ui->dump_macros->setEnabled(true);
    ui->dump_macros->setChecked(Settings::values.dump_macros.GetValue());
    ui->disable_macro_jit->setEnabled(true);
    ui->disable_macro_jit->setChecked(Settings::values.disable_macro_jit.GetValue());
    ui->disable_macro_hle->setEnabled(true);
    ui->disable_macro_hle->setChecked(Settings::values.disable_macro_hle.GetValue());
    ui->disable_loop_safety_checks->setEnabled(true);
    ui->disable_loop_safety_checks->setChecked(
        Settings::values.disable_shader_loop_safety_checks.GetValue());
    ui->perform_vulkan_check->setEnabled(true);
    ui->perform_vulkan_check->setChecked(Settings::values.perform_vulkan_check.GetValue());
    ui->debug_knobs_spinbox->setEnabled(true);
    ui->debug_knobs_spinbox->setValue(Settings::values.debug_knobs.GetValue());

    ui->gpu_log_level->setEnabled(true);
    ui->gpu_log_level->setCurrentIndex(
        static_cast<int>(Settings::values.gpu_log_level.GetValue()));
    ui->gpu_log_shader_dumps->setEnabled(true);
    ui->gpu_log_shader_dumps->setChecked(Settings::values.gpu_log_shader_dumps.GetValue());
#ifdef YUZU_USE_QT_WEB_ENGINE
    ui->disable_web_applet->setChecked(Settings::values.disable_web_applet.GetValue());
#else
    ui->disable_web_applet->setChecked(true);
    ui->disable_web_applet->setVisible(false);
#endif
}

void ConfigureDebug::ApplyConfiguration() {
    Settings::values.use_gdbstub = ui->toggle_gdbstub->isChecked();
    Settings::values.gdbstub_port = ui->gdbport_spinbox->value();
    UISettings::values.show_console = ui->toggle_console->isChecked();
    Settings::values.log_filter = ui->log_filter_edit->text().toStdString();
    Settings::values.log_flush_line = ui->flush_line->isChecked();
    Settings::values.censor_username = ui->censor_username->isChecked();
    Settings::values.program_args = ui->homebrew_args_edit->text().toStdString();
    Settings::values.enable_fs_access_log = ui->fs_access_log->isChecked();
    Settings::values.reporting_services = ui->reporting_services->isChecked();
    Settings::values.dump_audio_commands = ui->dump_audio_commands->isChecked();
    Settings::values.quest_flag = ui->quest_flag->isChecked();
    Settings::values.use_dev_keys = ui->use_dev_keys->isChecked();
    Settings::values.use_debug_asserts = ui->use_debug_asserts->isChecked();
    Settings::values.use_auto_stub = ui->use_auto_stub->isChecked();
    if (storm_tier2_rewrite_checkbox) {
        Settings::values.storm_tier2_rewrite = storm_tier2_rewrite_checkbox->isChecked();
    }
    Settings::values.enable_all_controllers = ui->enable_all_controllers->isChecked();
    Settings::values.renderer_debug = ui->enable_graphics_debugging->isChecked();
    Settings::values.enable_renderdoc_hotkey = ui->enable_renderdoc_hotkey->isChecked();
    Settings::values.disable_buffer_reorder = ui->disable_buffer_reorder->isChecked();
    Settings::values.renderer_shader_feedback = ui->enable_shader_feedback->isChecked();
    Settings::values.enable_nsight_aftermath = ui->enable_nsight_aftermath->isChecked();
    Settings::values.dump_guest_shaders = ui->dump_guest_shaders->isChecked();
    Settings::values.dump_macros = ui->dump_macros->isChecked();
    Settings::values.disable_shader_loop_safety_checks =
        ui->disable_loop_safety_checks->isChecked();
    Settings::values.disable_macro_jit = ui->disable_macro_jit->isChecked();
    Settings::values.disable_macro_hle = ui->disable_macro_hle->isChecked();
    Settings::values.extended_logging = ui->extended_logging->isChecked();
    Settings::values.perform_vulkan_check = ui->perform_vulkan_check->isChecked();
    Settings::values.disable_web_applet = ui->disable_web_applet->isChecked();
    Settings::values.serial_battery = ui->serial_battery_edit->text().toUInt();
    Settings::values.serial_unit = ui->serial_board_edit->text().toUInt();
    Settings::values.debug_knobs = ui->debug_knobs_spinbox->value();
    Settings::values.gpu_log_level =
        static_cast<Settings::GpuLogLevel>(ui->gpu_log_level->currentIndex());
    Settings::values.gpu_log_shader_dumps = ui->gpu_log_shader_dumps->isChecked();
    Debugger::ToggleConsole();
    Common::Log::Filter filter;
    filter.ParseFilterString(Settings::values.log_filter.GetValue());
    Common::Log::SetGlobalFilter(filter);
    Core::Crypto::KeyManager::Instance().ReloadKeys();
}

void ConfigureDebug::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

void ConfigureDebug::RetranslateUI() {
    ui->retranslateUi(this);
    if (storm_tier2_rewrite_checkbox) {
        storm_tier2_rewrite_checkbox->setText(StormLang(
            QStringLiteral("Экспериментальный переписчик страниц STORM COMPILER (Dynarmic)"),
            QStringLiteral("Experimental STORM COMPILER page rewriter (Dynarmic)"),
            QStringLiteral("Experimenteller STORM COMPILER Seiten-Rewriter (Dynarmic)"),
            QStringLiteral("Réécriture expérimentale des pages STORM COMPILER (Dynarmic)"),
            QStringLiteral("实验性 STORM COMPILER 页面重写器 (Dynarmic)"),
            QStringLiteral("実験的 STORM COMPILER ページリライター (Dynarmic)")));
        storm_tier2_rewrite_checkbox->setToolTip(StormLang(
            QStringLiteral("Включает предварительную оптимизацию 4-КБ страниц кода AArch64 (CNTVCT, BTI, self-MOV, парные YIELD) перед Dynarmic. По умолчанию отключено."),
            QStringLiteral("Enables AArch64 4 KiB code page pre-optimization (CNTVCT, BTI, self-MOV, paired YIELD) before Dynarmic lifting. Disabled by default."),
            QStringLiteral("Aktiviert die AArch64-4-KiB-Seiten-Voroptimierung (CNTVCT, BTI, self-MOV, YIELD-Paare) vor Dynarmic. Standardmäßig deaktiviert."),
            QStringLiteral("Active la pré-optimisation des pages AArch64 de 4 Kio (CNTVCT, BTI, self-MOV, paires YIELD) avant Dynarmic. Désactivé par défaut."),
            QStringLiteral("在 Dynarmic 提升前启用 AArch64 4 KiB 代码页预优化 (CNTVCT、BTI、自 MOV、成对 YIELD)。默认关闭。"),
            QStringLiteral("Dynarmic リフト前に AArch64 4 KiB コードページの事前最適化 (CNTVCT、BTI、自己 MOV、連続 YIELD) を有効にします。既定では無効です。")));
    }
}
