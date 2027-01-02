// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/main_window_internal.h"
#include <QSettings>
#include "common/switch_platform_detect.h"
#include "core/file_sys/romfs_factory.h"
#include "core/hle/service/glue/glue_manager.h"
#include "storm_switch/switch_version_picker_dialog.h"

void MainWindow::StormSessionBackup::Capture() {
    if (is_active) {
        // Never overwrite an already-active pre-game backup with mid-session Auto-Fix values
        return;
    }
    auto capture_switchable = [](const auto& setting) {
        return std::make_pair(setting.GetValue(true), true);
    };
    resolution_setup = capture_switchable(Settings::values.resolution_setup);
    gpu_accuracy = capture_switchable(Settings::values.gpu_accuracy);
    astc_recompression = capture_switchable(Settings::values.astc_recompression);
    accelerate_astc = capture_switchable(Settings::values.accelerate_astc);
    use_asynchronous_shaders = capture_switchable(Settings::values.use_asynchronous_shaders);
    async_presentation = capture_switchable(Settings::values.async_presentation);
    use_reactive_flushing = capture_switchable(Settings::values.use_reactive_flushing);
    sync_memory_operations = capture_switchable(Settings::values.sync_memory_operations);
    gpu_clock = capture_switchable(Settings::values.gpu_clock);
    custom_gpu_clock_mhz = capture_switchable(Settings::values.custom_gpu_clock_mhz);
    bcn_patching_mode = capture_switchable(Settings::values.bcn_patching_mode);
    eco_frame_pacing = capture_switchable(Settings::values.eco_frame_pacing);
    max_anisotropy = capture_switchable(Settings::values.max_anisotropy);
    anti_aliasing = capture_switchable(Settings::values.anti_aliasing);
    scaling_filter = capture_switchable(Settings::values.scaling_filter);
    fsr_sharpening_slider = capture_switchable(Settings::values.fsr_sharpening_slider);
    fsr2_quality_mode = capture_switchable(Settings::values.fsr2_quality_mode);
    nvdec_emulation = capture_switchable(Settings::values.nvdec_emulation);
    dma_accuracy = capture_switchable(Settings::values.dma_accuracy);
    cpu_accuracy = capture_switchable(Settings::values.cpu_accuracy);
    cpuopt_fastmem = capture_switchable(Settings::values.cpuopt_fastmem);
    cpuopt_ignore_memory_aborts = capture_switchable(Settings::values.cpuopt_ignore_memory_aborts);
    cpuopt_recompile_exclusives = capture_switchable(Settings::values.cpuopt_recompile_exclusives);
    cpuopt_fastmem_exclusives = capture_switchable(Settings::values.cpuopt_fastmem_exclusives);
    airplane_mode = capture_switchable(Settings::values.airplane_mode);
    memory_layout_mode = capture_switchable(Settings::values.memory_layout_mode);
    use_docked_mode = capture_switchable(Settings::values.use_docked_mode);
    enable_gpu_buffer_readback = capture_switchable(Settings::values.enable_gpu_buffer_readback);
    early_release_fences = capture_switchable(Settings::values.early_release_fences);
    gpu_fence_behavior = capture_switchable(Settings::values.gpu_fence_behavior);
    barrier_feedback_loops = capture_switchable(Settings::values.barrier_feedback_loops);
    smart_shader_throttle = capture_switchable(Settings::values.smart_shader_throttle);
    vram_garbage_collection = capture_switchable(Settings::values.vram_garbage_collection);
    drs_resolution_lock = capture_switchable(Settings::values.drs_resolution_lock);
    rescale_hack = capture_switchable(Settings::values.rescale_hack);
    fix_bloom_effects = capture_switchable(Settings::values.fix_bloom_effects);
    aspect_ratio = capture_switchable(Settings::values.aspect_ratio);
    vram_usage_mode = capture_switchable(Settings::values.vram_usage_mode);
    enable_frame_skipping = capture_switchable(Settings::values.enable_frame_skipping);
    frame_gen = capture_switchable(Settings::values.frame_gen);
    vram_budget_governor = capture_switchable(Settings::values.vram_budget_governor);
    storm_lowend_turbo = capture_switchable(Settings::values.storm_lowend_turbo);
    storm_thermal_governor = capture_switchable(Settings::values.storm_thermal_governor);
    renderer_force_max_clock = capture_switchable(Settings::values.renderer_force_max_clock);
    skip_cpu_inner_invalidation = capture_switchable(Settings::values.skip_cpu_inner_invalidation);
    cpu_clock = capture_switchable(Settings::values.cpu_clock);
    custom_cpu_clock_mhz = capture_switchable(Settings::values.custom_cpu_clock_mhz);
    use_custom_cpu_ticks = capture_switchable(Settings::values.use_custom_cpu_ticks);
    cpu_ticks = capture_switchable(Settings::values.cpu_ticks);
    cpu_backend = capture_switchable(Settings::values.cpu_backend);
    frame_pacing_mode = capture_switchable(Settings::values.frame_pacing_mode);
    dynamic_performance_scaler = capture_switchable(Settings::values.dynamic_performance_scaler);
    use_fast_gpu_time = capture_switchable(Settings::values.use_fast_gpu_time);
    dyna_state = capture_switchable(Settings::values.dyna_state);
    emulate_bgr565 = capture_switchable(Settings::values.emulate_bgr565);
    use_video_framerate = capture_switchable(Settings::values.use_video_framerate);
    use_vulkan_driver_pipeline_cache = capture_switchable(Settings::values.use_vulkan_driver_pipeline_cache);
    use_disk_shader_cache = capture_switchable(Settings::values.use_disk_shader_cache);
    enable_compute_pipelines = capture_switchable(Settings::values.enable_compute_pipelines);
    vertex_input_dynamic_state = capture_switchable(Settings::values.vertex_input_dynamic_state);
    disable_macro_hle = capture_switchable(Settings::values.disable_macro_hle);
    sync_core_speed = capture_switchable(Settings::values.sync_core_speed);
    language_index = capture_switchable(Settings::values.language_index);
    region_index = capture_switchable(Settings::values.region_index);
    disable_macro_jit = Settings::values.disable_macro_jit.GetValue();
    use_auto_stub = Settings::values.use_auto_stub.GetValue();
    disable_web_applet = Settings::values.disable_web_applet.GetValue();
    s_extra_session_backup.post_processing_shader = capture_switchable(Settings::values.post_processing_shader);
    s_extra_session_backup.enable_hdr10 = capture_switchable(Settings::values.enable_hdr10);
    s_extra_session_backup.auto_aspect_ratio_patch = capture_switchable(Settings::values.auto_aspect_ratio_patch);
    s_extra_session_backup.auto_60fps_unlock = capture_switchable(Settings::values.auto_60fps_unlock);
    s_extra_session_backup.use_storm_tier2_compiler = capture_switchable(Settings::values.use_storm_tier2_compiler);
    s_extra_session_backup.renderer_backend = capture_switchable(Settings::values.renderer_backend);
    s_extra_session_backup.cpuopt_unsafe_unfuse_fma = Settings::values.cpuopt_unsafe_unfuse_fma.GetValue();
    s_extra_session_backup.cpuopt_unsafe_host_mmu = Settings::values.cpuopt_unsafe_host_mmu.GetValue();
    s_extra_session_backup.cpuopt_unsafe_reduce_fp_error = Settings::values.cpuopt_unsafe_reduce_fp_error.GetValue();
    s_extra_session_backup.cpuopt_unsafe_ignore_standard_fpcr = Settings::values.cpuopt_unsafe_ignore_standard_fpcr.GetValue();
    s_extra_session_backup.all_global_settings.clear();
    for (const auto& [category, settings_list] : Settings::values.linkage.by_category) {
        (void)category;
        for (auto* setting : settings_list) {
            if (setting != nullptr) {
                s_extra_session_backup.all_global_settings.emplace_back(setting, setting->ToStringGlobal());
            }
        }
    }
    generic_entries.clear();
    for (const auto& [cat, cat_settings] : Settings::values.linkage.by_category) {
        if (cat == Settings::Category::Paths || cat == Settings::Category::Ui ||
            cat == Settings::Category::UiGeneral || cat == Settings::Category::UiGameList) {
            continue;
        }
        for (auto* s : cat_settings) {
            if (s && s->Switchable()) {
                generic_entries.emplace_back(s, s->ToStringGlobal(), s->UsingGlobal());
            }
        }
    }
    is_active = true;
}

bool MainWindow::StormSessionBackup::Restore(bool update_rescaling) {
    if (!is_active) return false;
    bool changed = false;
    for (const auto& [s, saved_val, saved_global] : generic_entries) {
        if (!s) continue;
        if (s->UsingGlobal() != saved_global || s->ToStringGlobal() != saved_val) {
            changed = true;
        }
        s->SetGlobal(true);
        if (s->ToStringGlobal() != saved_val) {
            s->LoadString(saved_val);
        }
    }
    generic_entries.clear();
    auto restore_switchable = [](auto& setting, const auto& pair) {
        setting.SetGlobal(true);
        setting.SetValue(pair.first);
    };
    restore_switchable(Settings::values.resolution_setup, resolution_setup);
    restore_switchable(Settings::values.gpu_accuracy, gpu_accuracy);
    restore_switchable(Settings::values.astc_recompression, astc_recompression);
    restore_switchable(Settings::values.accelerate_astc, accelerate_astc);
    restore_switchable(Settings::values.use_asynchronous_shaders, use_asynchronous_shaders);
    restore_switchable(Settings::values.async_presentation, async_presentation);
    restore_switchable(Settings::values.use_reactive_flushing, use_reactive_flushing);
    restore_switchable(Settings::values.sync_memory_operations, sync_memory_operations);
    restore_switchable(Settings::values.gpu_clock, gpu_clock);
    restore_switchable(Settings::values.custom_gpu_clock_mhz, custom_gpu_clock_mhz);
    restore_switchable(Settings::values.bcn_patching_mode, bcn_patching_mode);
    restore_switchable(Settings::values.eco_frame_pacing, eco_frame_pacing);
    restore_switchable(Settings::values.max_anisotropy, max_anisotropy);
    restore_switchable(Settings::values.anti_aliasing, anti_aliasing);
    restore_switchable(Settings::values.scaling_filter, scaling_filter);
    restore_switchable(Settings::values.fsr_sharpening_slider, fsr_sharpening_slider);
    restore_switchable(Settings::values.fsr2_quality_mode, fsr2_quality_mode);
    restore_switchable(Settings::values.nvdec_emulation, nvdec_emulation);
    restore_switchable(Settings::values.dma_accuracy, dma_accuracy);
    restore_switchable(Settings::values.cpu_accuracy, cpu_accuracy);
    restore_switchable(Settings::values.cpuopt_fastmem, cpuopt_fastmem);
    restore_switchable(Settings::values.cpuopt_ignore_memory_aborts, cpuopt_ignore_memory_aborts);
    restore_switchable(Settings::values.cpuopt_recompile_exclusives, cpuopt_recompile_exclusives);
    restore_switchable(Settings::values.cpuopt_fastmem_exclusives, cpuopt_fastmem_exclusives);
    restore_switchable(Settings::values.airplane_mode, airplane_mode);
    restore_switchable(Settings::values.memory_layout_mode, memory_layout_mode);
    restore_switchable(Settings::values.use_docked_mode, use_docked_mode);
    restore_switchable(Settings::values.enable_gpu_buffer_readback, enable_gpu_buffer_readback);
    restore_switchable(Settings::values.early_release_fences, early_release_fences);
    restore_switchable(Settings::values.gpu_fence_behavior, gpu_fence_behavior);
    restore_switchable(Settings::values.barrier_feedback_loops, barrier_feedback_loops);
    restore_switchable(Settings::values.smart_shader_throttle, smart_shader_throttle);
    restore_switchable(Settings::values.vram_garbage_collection, vram_garbage_collection);
    restore_switchable(Settings::values.drs_resolution_lock, drs_resolution_lock);
    restore_switchable(Settings::values.rescale_hack, rescale_hack);
    restore_switchable(Settings::values.fix_bloom_effects, fix_bloom_effects);
    restore_switchable(Settings::values.aspect_ratio, aspect_ratio);
    restore_switchable(Settings::values.vram_usage_mode, vram_usage_mode);
    restore_switchable(Settings::values.enable_frame_skipping, enable_frame_skipping);
    restore_switchable(Settings::values.frame_gen, frame_gen);
    restore_switchable(Settings::values.vram_budget_governor, vram_budget_governor);
    restore_switchable(Settings::values.storm_lowend_turbo, storm_lowend_turbo);
    restore_switchable(Settings::values.storm_thermal_governor, storm_thermal_governor);
    restore_switchable(Settings::values.renderer_force_max_clock, renderer_force_max_clock);
    restore_switchable(Settings::values.skip_cpu_inner_invalidation, skip_cpu_inner_invalidation);
    restore_switchable(Settings::values.cpu_clock, cpu_clock);
    restore_switchable(Settings::values.custom_cpu_clock_mhz, custom_cpu_clock_mhz);
    restore_switchable(Settings::values.use_custom_cpu_ticks, use_custom_cpu_ticks);
    restore_switchable(Settings::values.cpu_ticks, cpu_ticks);
    restore_switchable(Settings::values.cpu_backend, cpu_backend);
    restore_switchable(Settings::values.frame_pacing_mode, frame_pacing_mode);
    restore_switchable(Settings::values.dynamic_performance_scaler, dynamic_performance_scaler);
    restore_switchable(Settings::values.use_fast_gpu_time, use_fast_gpu_time);
    restore_switchable(Settings::values.dyna_state, dyna_state);
    restore_switchable(Settings::values.emulate_bgr565, emulate_bgr565);
    restore_switchable(Settings::values.use_video_framerate, use_video_framerate);
    restore_switchable(Settings::values.use_vulkan_driver_pipeline_cache, use_vulkan_driver_pipeline_cache);
    restore_switchable(Settings::values.use_disk_shader_cache, use_disk_shader_cache);
    restore_switchable(Settings::values.enable_compute_pipelines, enable_compute_pipelines);
    restore_switchable(Settings::values.vertex_input_dynamic_state, vertex_input_dynamic_state);
    restore_switchable(Settings::values.disable_macro_hle, disable_macro_hle);
    restore_switchable(Settings::values.sync_core_speed, sync_core_speed);
    restore_switchable(Settings::values.language_index, language_index);
    restore_switchable(Settings::values.region_index, region_index);
    restore_switchable(Settings::values.post_processing_shader, s_extra_session_backup.post_processing_shader);
    restore_switchable(Settings::values.enable_hdr10, s_extra_session_backup.enable_hdr10);
    restore_switchable(Settings::values.auto_aspect_ratio_patch, s_extra_session_backup.auto_aspect_ratio_patch);
    restore_switchable(Settings::values.auto_60fps_unlock, s_extra_session_backup.auto_60fps_unlock);
    restore_switchable(Settings::values.use_storm_tier2_compiler, s_extra_session_backup.use_storm_tier2_compiler);
    restore_switchable(Settings::values.renderer_backend, s_extra_session_backup.renderer_backend);
    Settings::values.disable_macro_jit.SetValue(disable_macro_jit);
    Settings::values.use_auto_stub.SetValue(use_auto_stub);
    Settings::values.disable_web_applet.SetValue(disable_web_applet);
    Settings::values.cpuopt_unsafe_unfuse_fma.SetValue(s_extra_session_backup.cpuopt_unsafe_unfuse_fma);
    Settings::values.cpuopt_unsafe_host_mmu.SetValue(s_extra_session_backup.cpuopt_unsafe_host_mmu);
    Settings::values.cpuopt_unsafe_reduce_fp_error.SetValue(s_extra_session_backup.cpuopt_unsafe_reduce_fp_error);
    Settings::values.cpuopt_unsafe_ignore_standard_fpcr.SetValue(s_extra_session_backup.cpuopt_unsafe_ignore_standard_fpcr);
    for (const auto& [setting, saved_global_val] : s_extra_session_backup.all_global_settings) {
        if (setting != nullptr) {
            setting->SetGlobal(true);
            #ifdef LoadString
#undef LoadString
#endif
            setting->LoadString(saved_global_val);
        }
    }

    Settings::UpdateGPUAccuracy();
    if (update_rescaling) {
        Settings::UpdateRescalingInfo();
    }
    is_active = false;
    return changed;
}

void MainWindow::RestoreSessionSettings() {
    s_autofix_snapshot.Restore();
    if (m_session_backup.is_active) {
        Settings::RestoreGlobalState(false);
        const bool settings_changed = m_session_backup.Restore();
        if (config && settings_changed) {
            config->SaveAllValues();
        }
        Core::GameFixDatabase::SetFixesEnabled(false);
        UpdateStatusButtons();
        ConfigurationShared::ReloadAllActiveWidgets();
    }
}

void MainWindow::OnOpenStormGamesWorld() {
    StormGamesWorldDialog dialog(this);
    dialog.exec();
}

void MainWindow::OnOpenStormSaveSync(u64 target_program_id) {
    if (emulation_running) {
        return;
    }
    StormSaveSyncDialog dialog(this, target_program_id);
    dialog.exec();
}

void MainWindow::OnOpenLogViewer() {
    LogViewerDialog dialog(this);
    dialog.exec();
}


MainWindow::GameFixDialogResult MainWindow::ShowGameFixDialog(u64 title_id, const QString& game_path, bool force_show) {
    GameFixDialog dialog(this, title_id, game_path, force_show, *QtCommon::system);
    const auto res = dialog.Execute();

    if (res == GameFixDialog::Result::ApplyAndLaunch) {
        if (force_show) {
            if (emulation_running) {
                if (!m_session_backup.is_active) {
                    m_session_backup.Capture();
                }
                s_autofix_snapshot.Snapshot();
                Core::GameFixDatabase::ApplyProfileDirectly(title_id, game_path.toStdString());
                if (QtCommon::system && QtCommon::system->IsPoweredOn()) {
                    QtCommon::system->ApplySettings();
                }
                UpdateStatusButtons();
            } else if (!game_path.isEmpty()) {
                QTimer::singleShot(0, this, [this, game_path]() {
                    BootGame(game_path, ApplicationAppletParameters());
                });
            }
        }
        return GameFixDialogResult::ApplyAndLaunch;
    } else if (res == GameFixDialog::Result::LaunchWithoutChanges) {
        return GameFixDialogResult::LaunchWithoutChanges;
    } else {
        return GameFixDialogResult::Cancel;
    }
}

void MainWindow::CheckFirstRunWizard() {
    if (UISettings::values.first_start.GetValue() && (!ContentManager::AreKeysPresent() || UISettings::values.game_dirs.isEmpty())) {
        FirstRunWizard wizard(this, *QtCommon::system, *input_subsystem);
        wizard.exec();
        OnSaveConfig();
        OnGameListRefresh();
    }
}


void MainWindow::OnOpenSettingsProfiles() {
    SettingsProfilesDialog dialog(this, QtCommon::system.get());
    dialog.exec();
}
void MainWindow::OnResetGameFixSuppression() {
    const int count = Core::GameFixDatabase::ResetAllDontAskAgain();
    const QString rst_title = StormLang11(
        QStringLiteral("АВТО-ИСПРАВЛЕНИЯ STORM SWITCH"),
        QStringLiteral("STORM SWITCH AUTO-FIXES"),
        QStringLiteral("STORM SWITCH AUTO-FIXES"),
        QStringLiteral("AUTO-CORRECTIONS STORM SWITCH"),
        QStringLiteral("AUTOCORRECCIONES STORM SWITCH"),
        QStringLiteral("AUTO-CORREZIONI STORM SWITCH"),
        QStringLiteral("CORREÇÕES AUTOMÁTICAS STORM SWITCH"),
        QStringLiteral("STORM SWITCH 自动修复"),
        QStringLiteral("STORM SWITCH 自動修復"),
        QStringLiteral("STORM SWITCH 자동 수정"),
        QStringLiteral("الإصلاحات التلقائية لـ STORM SWITCH"));
    const QString rst_msg = (count > 0)
        ? StormLang11(
              QStringLiteral("Сброшено скрытых профилей: %1. Диалоги снова активны."),
              QStringLiteral("Reset %1 hidden profile(s). Auto-fix dialogs are active again."),
              QStringLiteral("%1 ausgeblendete Profile zurückgesetzt. Dialoge wieder aktiv."),
              QStringLiteral("%1 profil(s) masqué(s) réinitialisé(s). Dialogues actifs."),
              QStringLiteral("Se restablecieron %1 perfiles ocultos. Diálogos activos."),
              QStringLiteral("Ripristinati %1 profili nascosti. Finestre di nuovo attive."),
              QStringLiteral("%1 perfis ocultos repostos. Diálogos novamente ativos."),
              QStringLiteral("已重置 %1 个隐藏配置，自动修复对话框已重新激活。"),
              QStringLiteral("%1 件の非表示プロファイルをリセットしました。"),
              QStringLiteral("숨겨진 프로필 %1개 초기화 완료. 대화상자가 다시 표시됩니다."),
              QStringLiteral("تمت إعادة تعيين %1 من الملفات المخفية. النوافذ نشطة الآن.")).arg(count)
        : StormLang11(
              QStringLiteral("Нет скрытых диалогов авто-исправлений. Все профили активны."),
              QStringLiteral("No hidden auto-fix dialogs found. All profiles are active."),
              QStringLiteral("Keine ausgeblendeten Auto-Fix-Dialoge. Alle Profile sind aktiv."),
              QStringLiteral("Aucun dialogue masqué. Tous les profils sont déjà actifs."),
              QStringLiteral("No hay diálogos ocultos. Todos los perfiles están activos."),
              QStringLiteral("Nessuna finestra nascosta. Tutti i profili sono già attivi."),
              QStringLiteral("Sem diálogos ocultos. Todos os perfis já estão ativos."),
              QStringLiteral("没有隐藏的自动修复对话框，所有配置均处于激活状态。"),
              QStringLiteral("非表示の自動修復ダイアログはありません。すべて有効です。"),
              QStringLiteral("숨겨진 자동 수정 대화상자가 없습니다. 모든 프로필이 활성 상태입니다."),
              QStringLiteral("لا توجد نوافذ إصلاح تلقائي مخفية. جميع الملفات نشطة."));
    statusBar()->showMessage(rst_title + QStringLiteral(" - ") + rst_msg, 5000);
    if (in_game_notification) {
        in_game_notification->ShowNotification(rst_title, rst_msg, QColor(0, 229, 255), QStringLiteral(""), 3200);
    }
}

void MainWindow::BootGame(const QString& filename, Service::AM::FrontendAppletParameters params,
                          StartGameType type) {
    EnsureVkDeviceRecordsPopulated(vk_device_records, this->window()->windowHandle());
    if (emulation_running || (QtCommon::emu_thread && QtCommon::emu_thread->isRunning()) || QtCommon::system->IsPoweredOn()) {
        const auto reply = QMessageBox::question(
            this,
            StormLang(QStringLiteral("Запуск другой игры"), QStringLiteral("Launch Another Game")),
            StormLang(
                QStringLiteral("Эмуляция уже запущена. Остановить текущую игру и запустить выбранную?"),
                QStringLiteral("A game is already running. Stop the current game and launch the selected one?")),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
        if (reply != QMessageBox::Yes) {
            return;
        }
        ShutdownGame();
    }

    LOG_INFO(Frontend, "STORM SWITCH starting...");

    if (game_list) {
        game_list->CancelPopulate();
        game_list->setDisabled(true);
    }

    if (params.program_id == 0 ||
        params.program_id > static_cast<u64>(Service::AM::AppletProgramId::MaxProgramId)) {
        StoreRecentFile(filename); // Put the filename on top of the list
    }

    // Save UI settings without blocking boot with heavy synchronous file writing
    UpdateUISettings();
    game_list->SaveInterfaceLayout();

    m_session_backup.Capture();

    u64 title_id{0};
    if (params.program_id != 0) {
        title_id = params.program_id;
    } else {
        static const QRegularExpression tid_regex(QStringLiteral(R"(((?:0100|0400)[0-9a-fA-F]{12}))"));
        const QString leaf_name = QFileInfo(filename).fileName();
        const auto match = tid_regex.match(leaf_name);
        if (match.hasMatch()) {
            bool ok = false;
            const u64 parsed = match.captured(1).toULongLong(&ok, 16);
            if (ok && parsed != 0) {
                title_id = parsed;
            }
        }
    }

    last_filename_booted = filename;

    const auto utf8_str = filename.toUtf8();
    QtCommon::Content::configureFilesystemProvider(filename.toStdString());

    if (title_id == 0) {
        title_id = QtCommon::system->GetPreloadedProgramId(utf8_str.constData());
        if (title_id == 0) {
            const auto v_file = Core::GetGameFileFromPath(QtCommon::vfs, utf8_str.constData());
            auto loader =
                Loader::GetLoader(*QtCommon::system, v_file, params.program_id, params.program_index);

            if (loader != nullptr) {
                loader->ReadProgramId(title_id);
                if (title_id == 0) {
                    std::vector<u64> pids;
                    if (loader->ReadProgramIds(pids) == Loader::ResultStatus::Success && !pids.empty()) {
                        title_id = pids[0];
                    }
                }
                QtCommon::system->SetPreloadedLoader(utf8_str.constData(), v_file, std::move(loader),
                                                     title_id, params.program_index);
            }
        }
    }

    if (params.program_id == 0 && title_id != 0) {
        params.program_id = title_id;
    }

    const bool raw_is_s2 =
        (params.program_id != 0 && Common::IsSwitch2TitleId(params.program_id)) ||
        filename.endsWith(QStringLiteral(".nup"), Qt::CaseInsensitive);
    const auto platform_res = Common::SwitchPlatform::ResolveGamePlatform(
        filename.toStdString(), params.program_id, raw_is_s2);
    bool is_switch2_boot = platform_res.is_switch2;
    if (platform_res.needs_user_prompt) {
        const QString pref_key = QStringLiteral("SwitchPlatformOverride/%1")
                                     .arg(QString::number(qHash(filename), 16));
        const QString app_name = QFileInfo(filename).completeBaseName();
        QSettings platform_settings(QStringLiteral("STORM SOFT"), QStringLiteral("STORM SWITCH"));
        const int saved_override = platform_settings.value(pref_key, -1).toInt();
        if (saved_override == 0 || saved_override == 1) {
            is_switch2_boot = (saved_override == 1);
        } else if (QGuiApplication::platformName().compare(QStringLiteral("offscreen"),
                                                           Qt::CaseInsensitive) != 0) {
            SwitchVersionPickerDialog picker(app_name, filename, platform_res.recommended_is_switch2,
                                             this);
            if (picker.exec() != QDialog::Accepted ||
                picker.SelectedChoice() == SwitchVersionPickerDialog::Choice::Cancel) {
                return;
            }
            is_switch2_boot =
                (picker.SelectedChoice() == SwitchVersionPickerDialog::Choice::Switch2);
            if (picker.ShouldRememberChoice()) {
                platform_settings.setValue(pref_key, is_switch2_boot ? 1 : 0);
            }
        }
    }
    if (params.program_id != 0) {
        Settings::SetCurrentProgramID(params.program_id);
        Settings::SetCurrentProgramIsSwitch2(is_switch2_boot);
        if (is_switch2_boot) {
            Settings::values.cpuopt_ignore_memory_aborts.SetGlobal(false);
            Settings::values.cpuopt_ignore_memory_aborts.SetValue(true);
        }
    }
    if (is_switch2_boot != raw_is_s2) {
        Settings::values.console_hardware_mode.SetGlobal(false);
        Settings::values.console_hardware_mode.SetValue(
            is_switch2_boot ? Settings::ConsoleHardwareMode::Switch2Ounce
                            : Settings::ConsoleHardwareMode::Switch1);
    }
    if (params.launch_type != Service::AM::LaunchType::ApplicationInitiated &&
        !CheckFirmwarePresence()) {
        const bool is_headless_boot =
            QGuiApplication::platformName().compare(QStringLiteral("offscreen"),
                                                    Qt::CaseInsensitive) == 0 ||
            qEnvironmentVariable("QT_QPA_PLATFORM").compare(QStringLiteral("offscreen"),
                                                            Qt::CaseInsensitive) == 0 ||
            QCoreApplication::arguments().contains(QStringLiteral("--no-firmware-prompt"));
        LOG_WARNING(Frontend,
                    "Booting {} without installed system firmware (FW: None) - title may stall on a black screen",
                    is_switch2_boot ? "Switch 2 title" : "Switch title");

        const QString fw_warn_title = tr("System firmware not installed");
        const QString fw_warn_body =
            is_switch2_boot
                ? tr("No system firmware is installed (FW: None).\n\n"
                     "Nintendo Switch 2 titles (.nup / 0400...) require system firmware "
                     "(system fonts, Mii archives, and OS modules) and usually stall on a black "
                     "screen during kernel and GPU startup without it.\n\n"
                     "Install firmware now or continue at your own risk?")
                : tr("No system firmware is installed (FW: None).\n\n"
                     "Many Nintendo Switch games require system firmware (system fonts, "
                     "Mii applets, and OS modules) and may stall on a black screen or fail to boot "
                     "without it.\n\n"
                     "Install firmware now or continue at your own risk?");

        if (is_headless_boot) {
            statusBar()->showMessage(fw_warn_title, 8000);
        } else {
            QMessageBox fw_box(QMessageBox::Warning, fw_warn_title, fw_warn_body,
                               QMessageBox::NoButton, this);
            QPushButton* install_btn =
                fw_box.addButton(tr("Install firmware"), QMessageBox::ActionRole);
            QPushButton* continue_btn =
                fw_box.addButton(tr("Continue anyway"), QMessageBox::AcceptRole);
            QPushButton* cancel_btn = fw_box.addButton(tr("Cancel"), QMessageBox::RejectRole);
            fw_box.setDefaultButton(install_btn);
            fw_box.exec();

            if (fw_box.clickedButton() == install_btn) {
                OnInstallFirmwareOnline();
                if (!CheckFirmwarePresence()) {
                    LOG_INFO(Frontend,
                             "Game launch canceled because system firmware was not installed");
                    QtCommon::system->ClearPreloadedLoader();
                    RestoreSessionSettings();
                    m_session_backup.is_active = false;
                    if (game_list) {
                        game_list->setEnabled(true);
                    }
                    return;
                }
            } else if (fw_box.clickedButton() == continue_btn) {
                statusBar()->showMessage(fw_warn_title, 8000);
                if (in_game_notification) {
                    in_game_notification->ShowNotification(
                        fw_warn_title,
                        tr("System firmware is missing (Tools -> Install firmware)."),
                        QColor(245, 158, 11), QStringLiteral(""), 5000);
                }
            } else {
                (void)cancel_btn;
                LOG_INFO(Frontend, "Game launch canceled by missing firmware warning");
                QtCommon::system->ClearPreloadedLoader();
                RestoreSessionSettings();
                m_session_backup.is_active = false;
                if (game_list) {
                    game_list->setEnabled(true);
                }
                return;
            }
        }
    }

    if (type == StartGameType::Normal) {
        if (params.launch_type == Service::AM::LaunchType::ApplicationInitiated) {
            Core::GameFixDatabase::SetFixesEnabled(true);
        } else {
            const auto fix_result = ShowGameFixDialog(title_id, filename, false /* force_show */);
            if (fix_result == GameFixDialogResult::Cancel) {
                LOG_INFO(Frontend, "Запуск игры отменен пользователем в диалоге авто-исправлений");
                QtCommon::system->ClearPreloadedLoader();
                RestoreSessionSettings();
                m_session_backup.is_active = false;
                game_list->setEnabled(true);
                return;
            }
        }
    }

    if (title_id != 0 && type == StartGameType::Normal) {
        const auto file_path_hash = Common::CityHash64(utf8_str.constData(), static_cast<std::size_t>(utf8_str.size()));
        const auto specific_config = fmt::format("{:016X}_{:016X}", title_id, file_path_hash);
        const auto legacy_config = fmt::format("{:016X}", title_id);

        std::filesystem::path custom_path = Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "custom";

        // Load per-game settings AFTER GameFix approval so cancelled boots never touch .ini files,
        // and user overrides still have UsingGlobal() == false before Auto-Fix applies.
        std::string config_to_load = specific_config;
        bool has_custom_ini = HasUserPerGameSettings(custom_path / (specific_config + ".ini"));
        if (!has_custom_ini && HasUserPerGameSettings(custom_path / (legacy_config + ".ini"))) {
            config_to_load = legacy_config;
            has_custom_ini = true;
        }

        if (has_custom_ini) {
            QtConfig per_game_config(config_to_load, Config::ConfigType::PerGameConfig);
        }
    }

    if (title_id != 0 && type == StartGameType::Normal) {

        // Always guarantee global player control bindings are preserved unless a custom profile was explicitly set
        bool has_custom_profile = false;
        for (const auto& player : Settings::values.players.GetValue()) {
            if (!player.profile_name.empty()) {
                has_custom_profile = true;
                break;
            }
        }
        if (!has_custom_profile) {
            Settings::values.players.SetGlobal(true);
        }

        QtCommon::system->ApplySettings();

        if (Core::GameFixDatabase::AreFixesEnabled()) {
            if (!m_session_backup.is_active) {
                m_session_backup.Capture();
            }
            s_autofix_snapshot.Snapshot();

            Core::GameFixDatabase::ApplyProfileDirectly(title_id, filename.toStdString());

            // Guaranteed Desktop Safety Overrides (Immune to stale per-game .ini)
            if (Common::Compat::HasQuirk(title_id, Common::Compat::Quirk::SafetyOverrideWonder)) {
                Settings::values.memory_layout_mode.SetGlobal(false);
                Settings::values.memory_layout_mode.SetValue(Settings::MemoryLayout::Memory_4Gb);
                Settings::values.gpu_accuracy.SetGlobal(false);
                Settings::values.gpu_accuracy.SetValue(Settings::GpuAccuracy::Normal);
                Settings::values.use_asynchronous_shaders.SetGlobal(false);
                Settings::values.use_asynchronous_shaders.SetValue(false);
                Settings::values.barrier_feedback_loops.SetGlobal(false);
                Settings::values.barrier_feedback_loops.SetValue(true);
                Settings::values.early_release_fences.SetGlobal(false);
                Settings::values.early_release_fences.SetValue(false);
                Settings::values.use_reactive_flushing.SetGlobal(false);
                Settings::values.use_reactive_flushing.SetValue(false);
                Settings::values.use_fast_gpu_time.SetGlobal(false);
                Settings::values.use_fast_gpu_time.SetValue(true);
                Settings::values.astc_recompression.SetGlobal(false);
                Settings::values.astc_recompression.SetValue(Settings::AstcRecompression::Uncompressed);
                Settings::values.drs_resolution_lock.SetGlobal(false);
                Settings::values.drs_resolution_lock.SetValue(false);
                Settings::values.enable_frame_skipping.SetGlobal(false);
                Settings::values.enable_frame_skipping.SetValue(false);
                Settings::values.vram_budget_governor.SetGlobal(false);
                Settings::values.vram_budget_governor.SetValue(false);
                Settings::values.dynamic_performance_scaler.SetGlobal(false);
                Settings::values.dynamic_performance_scaler.SetValue(false);
                Settings::values.smart_shader_throttle.SetGlobal(false);
                Settings::values.smart_shader_throttle.SetValue(false);
                Settings::values.use_video_framerate.SetGlobal(false);
                Settings::values.use_video_framerate.SetValue(false);
                Settings::values.enable_gpu_buffer_readback.SetGlobal(false);
                Settings::values.enable_gpu_buffer_readback.SetValue(false);
                Settings::values.cpuopt_ignore_memory_aborts.SetGlobal(false);
                Settings::values.cpuopt_ignore_memory_aborts.SetValue(true);
                LOG_INFO(Frontend, "Guaranteed Super Mario Bros. Wonder Golden Matrix on Desktop (4GB, Normal, Async Shaders OFF, Barrier Feedback ON)");
            }

            if (Common::Compat::HasQuirk(title_id, Common::Compat::Quirk::SafetyOverrideD2R)) {
                if (Settings::values.memory_layout_mode.GetValue() == Settings::MemoryLayout::Memory_4Gb) {
                    Settings::values.memory_layout_mode.SetGlobal(false);
                    Settings::values.memory_layout_mode.SetValue(Settings::MemoryLayout::Memory_8Gb);
                }
                auto force_d2r_desktop = [](auto& setting, auto val) {
                    setting.SetGlobal(false);
                    setting.SetValue(val);
                };
                force_d2r_desktop(Settings::values.gpu_accuracy, Settings::GpuAccuracy::Normal);
                force_d2r_desktop(Settings::values.dma_accuracy, Settings::DmaAccuracy::Normal);
                force_d2r_desktop(Settings::values.dyna_state, Settings::ExtendedDynamicState::EDS1);
                force_d2r_desktop(Settings::values.fix_bloom_effects, false);
                force_d2r_desktop(Settings::values.use_asynchronous_shaders, false);
                force_d2r_desktop(Settings::values.async_presentation, true);
                force_d2r_desktop(Settings::values.use_vulkan_driver_pipeline_cache, true);
                force_d2r_desktop(Settings::values.use_reactive_flushing, true);
                force_d2r_desktop(Settings::values.use_fast_gpu_time, true);
                force_d2r_desktop(Settings::values.vram_budget_governor, false);
                force_d2r_desktop(Settings::values.vram_garbage_collection, false);
                force_d2r_desktop(Settings::values.early_release_fences, false);
                force_d2r_desktop(Settings::values.enable_frame_skipping, false);
                force_d2r_desktop(Settings::values.barrier_feedback_loops, true);
                force_d2r_desktop(Settings::values.airplane_mode, true);
                force_d2r_desktop(Settings::values.sync_memory_operations, true);
                force_d2r_desktop(Settings::values.enable_gpu_buffer_readback, false);
                force_d2r_desktop(Settings::values.disable_buffer_reorder, true);
                LOG_INFO(Frontend, "Guaranteed Diablo II: Resurrected fast & glyph-safe overrides on Desktop");
            }

            if (Common::Compat::HasQuirk(title_id, Common::Compat::Quirk::SafetyOverrideUnravel2)) {
                Settings::values.early_release_fences.SetGlobal(false);
                Settings::values.early_release_fences.SetValue(false);
                Settings::values.use_fast_gpu_time.SetGlobal(false);
                Settings::values.use_fast_gpu_time.SetValue(false);
                Settings::values.cpuopt_ignore_memory_aborts.SetGlobal(false);
                Settings::values.cpuopt_ignore_memory_aborts.SetValue(true);
                LOG_INFO(Frontend, "Guaranteed Unravel Two safety overrides on Desktop");
            }

            if (Common::Compat::HasQuirk(title_id, Common::Compat::Quirk::SafetyOverrideMrSoh)) {
                auto force_soh_desktop = [](auto& setting, auto val) {
                    setting.SetGlobal(false);
                    setting.SetValue(val);
                };
                force_soh_desktop(Settings::values.memory_layout_mode, Settings::MemoryLayout::Memory_4Gb);
                force_soh_desktop(Settings::values.fix_bloom_effects, true);
                force_soh_desktop(Settings::values.airplane_mode, true);
                force_soh_desktop(Settings::values.gpu_accuracy, Settings::GpuAccuracy::High);
                force_soh_desktop(Settings::values.dma_accuracy, Settings::DmaAccuracy::Safe);
                force_soh_desktop(Settings::values.nvdec_emulation, Settings::NvdecEmulation::Cpu);
                force_soh_desktop(Settings::values.use_asynchronous_shaders, false);
                force_soh_desktop(Settings::values.async_presentation, false);
                force_soh_desktop(Settings::values.use_fast_gpu_time, false);
                force_soh_desktop(Settings::values.barrier_feedback_loops, true);
                force_soh_desktop(Settings::values.use_reactive_flushing, true);
                force_soh_desktop(Settings::values.sync_memory_operations, true);
                force_soh_desktop(Settings::values.enable_gpu_buffer_readback, true);
                force_soh_desktop(Settings::values.early_release_fences, false);
                force_soh_desktop(Settings::values.enable_frame_skipping, false);
                force_soh_desktop(Settings::values.smart_shader_throttle, false);
                force_soh_desktop(Settings::values.vram_garbage_collection, false);
                force_soh_desktop(Settings::values.vram_budget_governor, false);
                LOG_INFO(Frontend, "Guaranteed Mario + Rabbids: Sparks of Hope Snowdrop overrides on Desktop (FixBloom ON, GPU High, DMA Safe, Async OFF, Readback/Sync ON)");
            }
            QtCommon::system->ApplySettings();
            const QString boot_af_title = StormLang11(
                QStringLiteral("АВТО-ИСПРАВЛЕНИЕ АКТИВНО"),
                QStringLiteral("AUTO-FIX PROFILE ACTIVE"),
                QStringLiteral("AUTO-FIX-PROFIL AKTIV"),
                QStringLiteral("PROFIL D'AUTO-CORRECTION ACTIF"),
                QStringLiteral("PERFIL DE AUTOCORRECCIÓN ACTIVO"),
                QStringLiteral("PROFILO AUTO-CORREZIONE ATTIVO"),
                QStringLiteral("PERFIL DE CORREÇÃO AUTOMÁTICA ATIVO"),
                QStringLiteral("自动修复配置已启用"),
                QStringLiteral("自動修復プロファイル有効"),
                QStringLiteral("자동 수정 프로필 활성"),
                QStringLiteral("ملف الإصلاح التلقائي نشط"));
            const QString boot_af_sub = StormLang11(
                QStringLiteral("Оптимизации игры применены (глобальные настройки защищены)"),
                QStringLiteral("Game optimizations applied (global settings protected)"),
                QStringLiteral("Spieloptimierungen angewendet (globale Einstellungen geschützt)"),
                QStringLiteral("Optimisations appliquées (paramètres globaux protégés)"),
                QStringLiteral("Optimizaciones aplicadas (ajustes globales protegidos)"),
                QStringLiteral("Ottimizzazioni applicate (impostazioni globali protette)"),
                QStringLiteral("Otimizações aplicadas (definições globais protegidas)"),
                QStringLiteral("游戏专属优化已应用（全局设置受保护）"),
                QStringLiteral("ゲーム最適化を適用しました（全体設定は保護されます）"),
                QStringLiteral("게임 최적화 적용됨 (전역 설정 보호됨)"),
                QStringLiteral("تم تطبيق تحسينات اللعبة (الإعدادات العامة محمية)"));
            statusBar()->showMessage(boot_af_title + QStringLiteral(" - ") + boot_af_sub, 8000);
            if (in_game_notification) {
                in_game_notification->ShowNotification(boot_af_title, boot_af_sub, QColor(16, 185, 129), QStringLiteral(""), 3000);
            }
        } else {
            Core::GameFixDatabase::SanitizeSettingsForHostHardware();
            QtCommon::system->ApplySettings();
            if (Core::GameFixDatabase::GetProfileByTitleOrPath(title_id, filename.toStdString()) != nullptr) {
                const QString skip_af = StormLang11(
                    QStringLiteral("⚠️ Авто-исправление: Пропущено (запуск со стандартными настройками)"),
                    QStringLiteral("⚠️ Auto-Fix: Skipped (launched with standard settings)"),
                    QStringLiteral("⚠️ Auto-Fix: Übersprungen (Standardeinstellungen)"),
                    QStringLiteral("⚠️ Auto-correction : Ignorée (paramètres standards)"),
                    QStringLiteral("⚠️ Autocorrección: Omitida (ajustes estándar)"),
                    QStringLiteral("⚠️ Auto-correzione: Ignorata (impostazioni standard)"),
                    QStringLiteral("⚠️ Correção automática: Ignorada (definições padrão)"),
                    QStringLiteral("⚠️ 自动修复：已跳过（使用标准设置启动）"),
                    QStringLiteral("⚠️ 自動修復: スキップ（標準設定で起動）"),
                    QStringLiteral("⚠️ 자동 수정: 건너뜀 (표준 설정으로 실행)"),
                    QStringLiteral("⚠️ الإصلاح التلقائي: تم التخطي (إعدادات قياسية)"));
                statusBar()->showMessage(skip_af, 8000);
            }
        }
        UpdateStatusButtons();
    }

    Settings::LogSettings();

    if (UISettings::values.select_user_on_boot && !user_flag_cmd_line) {
        const Core::Frontend::ProfileSelectParameters parameters{
            .mode = Service::AM::Frontend::UiMode::UserSelector,
            .invalid_uid_list = {},
            .display_options = {},
            .purpose = Service::AM::Frontend::UserSelectionPurpose::General,
        };
        if (SelectAndSetCurrentUser(parameters) == false) {
            QtCommon::system->ClearPreloadedLoader();
            RestoreSessionSettings();
            m_session_backup.is_active = false;
            game_list->setEnabled(true);
            return;
        }
    }

    // If the user specifies -u (successfully) on the cmd line, don't prompt for a user on first
    // game startup only. If the user stops emulation and starts a new one, go back to the expected
    // behavior of asking.
    user_flag_cmd_line = false;
    m_is_cmd_line_launch = false;

    if (!LoadROM(filename, params)) {
        QtCommon::system->ClearPreloadedLoader();
        RestoreSessionSettings();
        m_session_backup.is_active = false;
        game_list->setEnabled(true);
        return;
    }

    CrashReportDialog::MarkSessionActive(title_id);
    QtCommon::system->SetShuttingDown(false);
    game_list->setDisabled(true);

    std::string title_name;
    std::string title_version;
    std::string title_developer;
    QPixmap game_icon_pix;
    const auto res = QtCommon::system->GetGameName(title_name);

    if (QtCommon::system != nullptr && QtCommon::system->HasAppLoader()) {
        FileSys::NACP app_nacp{};
        if (QtCommon::system->GetAppLoader().ReadControlData(app_nacp) == Loader::ResultStatus::Success) {
            title_version = app_nacp.GetVersionString();
            if (title_name.empty()) {
                title_name = app_nacp.GetApplicationName();
            }
            title_developer = app_nacp.GetDeveloperName();
        }
    }

    if (title_id != 0) {
        const int pref_sz = static_cast<int>(
            std::clamp<u32>(std::max<u32>(UISettings::values.game_icon_size.GetValue(), 152u), 152u, 256u));
        for (const int sz : {pref_sz, 152, 256, 128, 64}) {
            if (GameCoverLoader::Instance().TryGetCover(title_id, sz, &game_icon_pix) &&
                !game_icon_pix.isNull()) {
                break;
            }
        }
    }

    u32 raw_internal_version = 0;
    bool has_external_update = false;
    Service::Glue::ApplicationLaunchProperty launch_prop{};
    if (title_id != 0 && QtCommon::system != nullptr &&
        QtCommon::system->GetARPManager().GetLaunchProperty(&launch_prop, title_id).IsSuccess()) {
        raw_internal_version = launch_prop.version;
        has_external_update = launch_prop.update_storage_id != FileSys::StorageId::None;
    }

    std::optional<FileSys::PatchManager> pm;
    if (title_name.empty() || title_version.empty() || has_external_update) {
        pm.emplace(title_id, QtCommon::system->GetFileSystemController(),
                   QtCommon::system->GetContentProvider());
        const auto metadata = pm->GetControlMetadata();
        if (metadata.first != nullptr) {
            if (has_external_update || title_version.empty()) {
                const auto patched_ver = metadata.first->GetVersionString();
                if (!patched_ver.empty()) {
                    title_version = patched_ver;
                }
            }
            if (title_name.empty()) {
                title_name = metadata.first->GetApplicationName();
            }
            if (title_developer.empty()) {
                title_developer = metadata.first->GetDeveloperName();
            }
        }
        if (game_icon_pix.isNull() && metadata.second != nullptr) {
            const auto bytes = metadata.second->ReadAllBytes();
            game_icon_pix.loadFromData(bytes.data(), static_cast<u32>(bytes.size()));
        }
    }
    if (res != Loader::ResultStatus::Success || title_name.empty()) {
        title_name = Common::FS::PathToUTF8String(
            std::filesystem::path{Common::U16StringFromBuffer(filename.utf16(), filename.size())}
                .filename());
    }
    const auto full_file_info_name = QFileInfo(filename).fileName();
    QString resolved_display_version = QString::fromStdString(title_version);

    if (raw_internal_version == 0 && launch_prop.title_id == 0) {
        if (!pm) {
            pm.emplace(title_id, QtCommon::system->GetFileSystemController(),
                       QtCommon::system->GetContentProvider());
        }
        raw_internal_version = pm->GetGameVersion().value_or(0);
    }
    static const QRegularExpression fn_pair_ver_regex{QStringLiteral(R"(\(([0-9]+\.[0-9]+(?:\.[0-9]+)*)\s*-\s*([0-9]+))")};
    const auto fm = fn_pair_ver_regex.match(full_file_info_name);
    if (fm.hasMatch() && !fm.captured(1).isEmpty()) {
        if (fm.captured(1) != QStringLiteral("1.0.0") || resolved_display_version.isEmpty() || resolved_display_version == QStringLiteral("0")) {
            resolved_display_version = fm.captured(1);
        }

        if (raw_internal_version == 0 && !fm.captured(2).isEmpty()) {

            raw_internal_version = fm.captured(2).toUInt();

        }

        if ((resolved_display_version.isEmpty() || resolved_display_version == QStringLiteral("1.0.0")) && raw_internal_version > 0 && (raw_internal_version % 65536U) == 0 && (raw_internal_version / 65536U) <= 200) {
            resolved_display_version = QStringLiteral("1.0.%1").arg(raw_internal_version / 65536U);
        }
    } else {
        static const QRegularExpression fn_ver_regex{QStringLiteral(R"((?:[\(\[\s]v?|\b)([0-9]+\.[0-9]+(?:\.[0-9]+)*)(?!\s*(?:GB|MB|KB|TB|ГБ|МБ|КБ|Б|B)\b))")};
        const auto m = fn_ver_regex.match(full_file_info_name);
        if (m.hasMatch() && m.hasCaptured(1)) {
            if (resolved_display_version.isEmpty() || resolved_display_version == QStringLiteral("1.0.0") || resolved_display_version == QStringLiteral("0")) {
                resolved_display_version = m.captured(1);
            }
        }
    }

    while (resolved_display_version.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
        resolved_display_version.remove(0, 1);
    }
    resolved_display_version = resolved_display_version.trimmed();
    if (resolved_display_version.isEmpty() || resolved_display_version == QStringLiteral("0") || resolved_display_version == QStringLiteral("PACKED")) {
        resolved_display_version = QStringLiteral("1.0.0");
    }

    if (raw_internal_version == 0) {
        static const QRegularExpression ver_regex(QStringLiteral(R"([\[\(_]v(\d+)[\]\)]|[-_\s](\d{5,8})[-_\s\)])"), QRegularExpression::CaseInsensitiveOption);
        const auto match = ver_regex.match(full_file_info_name);
        if (match.hasMatch()) {
            for (int i = 1; i <= match.lastCapturedIndex(); ++i) {
                const auto cap = match.captured(i);
                if (!cap.isEmpty()) {
                    raw_internal_version = cap.toUInt();
                    break;
                }
            }
        }
    }

    const std::string display_version_str = resolved_display_version.toStdString();
    if (raw_internal_version == 0 && !display_version_str.empty() && display_version_str != "1.0.0" && display_version_str != "1.0") {
        int major = 1, minor = 0, patch = 0;
        if (std::sscanf(display_version_str.c_str(), "%d.%d.%d", &major, &minor, &patch) >= 2) {
            if (major >= 1) {
                raw_internal_version = static_cast<u32>((major - 1) * 655360 + minor * 65536 + (patch * 65536) / 10);
            }
        }
    }
    title_version = display_version_str;
    const std::string internal_version_str = std::to_string(raw_internal_version);
    std::string raw_gpu_vendor = "GPU";
    try {
        if (QtCommon::system != nullptr) {
            raw_gpu_vendor = QtCommon::system->GPU().Renderer().GetDeviceVendor();
        }
    } catch (const std::exception& e) {
        LOG_WARNING(Frontend, "Failed to query active GPU renderer vendor: {}", e.what());
        raw_gpu_vendor = "VULKAN GPU";
    } catch (...) {
        LOG_WARNING(Frontend, "Failed to query active GPU renderer vendor (unknown exception)");
        raw_gpu_vendor = "VULKAN GPU";
    }
    const auto gpu_vendor = QString::fromStdString(raw_gpu_vendor).toUpper().toStdString();

    const auto full_file_name = full_file_info_name.toStdString();
    LOG_INFO(Frontend, "Booting game: {:016X} | {} | {} | {} | {}", title_id, full_file_name, display_version_str, internal_version_str, gpu_vendor);
    UpdateWindowTitle(full_file_name, display_version_str, internal_version_str, gpu_vendor);
    UpdateGPUAccuracyButton();
    m_current_addons_game_path = filename.toStdString();
    CaptureControlsHelper::SetActiveGameLabel(filename);
    UpdateAddonsStatusButton(title_id, QString::fromStdString(title_name));

    const QString file_ext = QFileInfo(filename).suffix().toUpper();
    loading_screen->SetGameInfo(
        QString::fromStdString(title_name),
        QString::fromStdString(title_version),
        QString::fromStdString(title_developer),
        title_id,
        game_icon_pix,
        file_ext
    );
    if (QtCommon::system != nullptr && QtCommon::system->HasAppLoader()) {
        loading_screen->Prepare(QtCommon::system->GetAppLoader());
    }
    if (ui->action_Single_Window_Mode->isChecked()) {
        loading_screen->setGeometry(ui->centralwidget->rect());
    }
    loading_screen->show();
    loading_screen->raise();

    // Create emulation thread and connect progress signals BEFORE starting execution
    QtCommon::emu_thread = std::make_unique<EmuThread>();
    connect(QtCommon::emu_thread.get(), &EmuThread::LoadProgress, loading_screen,
            &LoadingScreen::OnLoadProgress, Qt::QueuedConnection);
    emit EmulationStarting();
    QtCommon::emu_thread->start();

    // Register an ExecuteProgram callback such that Core can execute a sub-program
    QtCommon::system->RegisterExecuteProgramCallback(
        [this](std::size_t program_index_) { render_window->ExecuteProgram(program_index_); });

    QtCommon::system->RegisterExitCallback([this] {
        if (QtCommon::emu_thread) {
            QtCommon::emu_thread->ForceStop();
        }
        // Return cleanly to the game library when a title exits or when Stop requests exit;
        // never call render_window->Exit() (which triggers MainWindow::OnExit and closes the app).
        QMetaObject::invokeMethod(
            this,
            [this]() {
                if (emulation_running && !m_is_stopping_emulation &&
                    !(QtCommon::system && QtCommon::system->IsShuttingDown())) {
                    m_is_stopping_emulation = true;
                    play_time_manager->Stop();
                    OnEmulationStopped();
                }
            },
            Qt::QueuedConnection);
    });

    connect(render_window, &GRenderWindow::Closed, this, &MainWindow::OnStopGame);
    connect(render_window, &GRenderWindow::MouseActivity, this, &MainWindow::OnMouseActivity);

    // Update the GUI
    UpdateStatusButtons();
    if (ui->action_Single_Window_Mode->isChecked()) {
        game_list->hide();
        game_list_placeholder->hide();
        render_window->show();
        render_window->setFocus();
    }
    status_bar_update_timer.start(250);
    renderer_status_button->setDisabled(true);
    refresh_button->setDisabled(true);
    refresh_button->setVisible(false);
    SetFPSSuffix();

    const bool auto_hide_cursor =
        !Settings::IsAnyMouseModeActive() && UISettings::values.hide_mouse && isFullScreen();
    render_window->SetHoverEnabled(Settings::IsAnyMouseModeActive() || auto_hide_cursor);
    if (auto_hide_cursor) {
        mouse_hide_timer.start();
    } else {
        mouse_hide_timer.stop();
    }

    emulation_running = true;
    UpdateStatusBarResponsiveVisibility();
    if (Settings::IsAnyMouseModeActive()) {
        SetMouseCaptureState(true, true);
    } else {
        SetMouseCaptureState(false, false);
    }
    if (ui->action_Fullscreen->isChecked()) {
        ShowFullscreen();
    }
    if (ui->action_Single_Window_Mode->isChecked() && loading_screen->isVisible()) {
        loading_screen->setGeometry(ui->centralwidget->rect());
        loading_screen->raise();
    }
    OnStartGame();
}

void MainWindow::BootGameFromList(const QString& filename, StartGameType with_config) {
    BootGame(filename, ApplicationAppletParameters(), with_config);
}

bool MainWindow::OnShutdownBegin() {
    if (!emulation_running) {
        return false;
    }

    if (ui->action_Fullscreen->isChecked()) {
        HideFullscreen();
    }

    AllowOSSleep();

    // Immediately halt performance stats updates to prevent accessing destroyed GPU cores
    status_bar_update_timer.stop();
        if (shader_building_label->property("compiling").toBool()) {
            shader_building_label->setProperty("compiling", false);
            shader_building_label->style()->unpolish(shader_building_label);
            shader_building_label->style()->polish(shader_building_label);
        }
        shader_building_label->setVisible(false);
    res_scale_label->setVisible(false);
    emu_speed_label->setVisible(false);
    game_fps_label->setVisible(false);
    emu_frametime_label->setVisible(false);
        if (emu_ram_label) emu_ram_label->setVisible(false);

    // Disable unlimited frame rate and turbo/slow modes
    Settings::values.use_speed_limit.SetValue(true);
    Settings::values.current_speed_mode = Settings::SpeedMode::Standard;

    if (QtCommon::system->IsShuttingDown()) {
        return false;
    }

    if (perf_overlay) {
        perf_overlay->hide();
        perf_overlay->deleteLater();
        perf_overlay = nullptr;
    }

    QtCommon::system->SetShuttingDown(true);
    discord_rpc->Pause();

    QtCommon::emu_thread->disconnect();
    connect(QtCommon::emu_thread.get(), &QThread::finished, this, &MainWindow::OnEmulationStopped,
            Qt::QueuedConnection);
    RequestGameExit();
    QtCommon::emu_thread->SetRunning(true);
    if (QtCommon::emu_thread->isFinished()) {
        QMetaObject::invokeMethod(this, &MainWindow::OnEmulationStopped, Qt::QueuedConnection);
    }
    emit EmulationStopping();

    int shutdown_time = 1000;

    if (QtCommon::system->DebuggerEnabled()) {
        shutdown_time = 0;
    } else if (QtCommon::system->GetExitLocked()) {
        shutdown_time = 5000;
    }

    shutdown_timer.stop();
    shutdown_timer.disconnect();
    shutdown_timer.setSingleShot(true);
    connect(&shutdown_timer, &QTimer::timeout, this, &MainWindow::OnEmulationStopTimeExpired);
    shutdown_timer.start(shutdown_time);

    // Disable everything to prevent anything from being triggered here
    ui->action_Pause->setEnabled(false);
    ui->action_Restart->setEnabled(false);
    ui->action_Stop->setEnabled(false);

    if (loading_screen) {
        loading_screen->hide();
    }


    return true;

}


void MainWindow::OnShutdownBeginDialog() {
    // Do not show the blocking shutdown/loading card when stopping emulation;
    // return cleanly to the game library once shutdown completes.
    if (loading_screen) {
        loading_screen->hide();
    }
}

void MainWindow::OnEmulationStopTimeExpired() {
    if (!emulation_running && !m_is_stopping_emulation) {
        return;
    }
    if (!QtCommon::emu_thread || QtCommon::emu_thread->isFinished()) {
        OnEmulationStopped();
        return;
    }
    QtCommon::emu_thread->ForceStop();

    // Second-stage watchdog: give Switch 2 teardown up to 8s before forcing UI recovery wait.
    shutdown_timer.stop();
    shutdown_timer.disconnect();
    shutdown_timer.setSingleShot(true);
    connect(&shutdown_timer, &QTimer::timeout, this, [this]() {
        if (!emulation_running && !QtCommon::emu_thread && !m_is_stopping_emulation) {
            return;
        }
        LOG_CRITICAL(Frontend,
                     "Shutdown watchdog expired (8000ms after ForceStop): emu_running={}, "
                     "system_shutting_down={}; entering safe async wait",
                     QtCommon::emu_thread ? QtCommon::emu_thread->isRunning() : false,
                     QtCommon::system ? QtCommon::system->IsShuttingDown() : false);
        OnEmulationStopped();
    });
    shutdown_timer.start(8000);
}

void MainWindow::OnEmulationStopped() {
    static bool s_is_stopping = false;
    if (s_is_stopping) {
        return;
    }
    if (!emulation_running && !QtCommon::emu_thread && !m_is_stopping_emulation) {
        return;
    }
    s_is_stopping = true;
    SCOPE_EXIT {
        s_is_stopping = false;
    };

    status_bar_update_timer.stop();
    shutdown_timer.stop();
    shutdown_timer.disconnect();
    u64 stopped_prog_id =
        QtCommon::system ? QtCommon::system->GetApplicationProcessProgramID() : 0ULL;
    if (QtCommon::emu_thread) {
        QtCommon::emu_thread->disconnect();
        if (QtCommon::emu_thread->isRunning()) {
            if (QtCommon::system && QtCommon::system->IsPoweredOn()) {
                QtCommon::system->SetShuttingDown(true);
                QtCommon::system->GetAppletManager().RequestExit();
            }
            QtCommon::emu_thread->ForceStop();

            // Pump non-user-input Win32/Qt WSI events in short slices so swapchain/PresentThread never deadlock on our HWND
            const auto wait_with_wsi_pump = [](int timeout_ms) {
                QElapsedTimer timer;
                timer.start();
                while (QtCommon::emu_thread->isRunning() && timer.elapsed() < timeout_ms) {
                    if (QtCommon::emu_thread->wait(25)) {
                        return true;
                    }
                    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 10);
                }
                return !QtCommon::emu_thread->isRunning();
            };
            if (!wait_with_wsi_pump(10000)) {
                LOG_WARNING(Frontend, "EmuThread did not exit within 10s; waiting an additional 10s");
                if (!wait_with_wsi_pump(10000)) {
                    LOG_CRITICAL(Frontend,
                                 "EmuThread still shutting down after 20s; deferring teardown "
                                 "without TerminateThread to prevent heap/SRWLOCK corruption");
                    shutdown_timer.stop();
                    shutdown_timer.disconnect();
                    shutdown_timer.setSingleShot(true);
                    connect(&shutdown_timer, &QTimer::timeout, this,
                            &MainWindow::OnEmulationStopped);
                    shutdown_timer.start(2000);
                    return;
                }
            }
        }
        Core::FlushPendingSaveStates();
        if (QtCommon::system) {
            if (stopped_prog_id == 0) {
                stopped_prog_id = QtCommon::system->GetApplicationProcessProgramID();
            }
            if (stopped_prog_id != 0) {
                StormSaveSyncDialog::CreateAutoBackupForTitle(stopped_prog_id);
            }
        }
        QtCommon::emu_thread.reset();
    }

    if (shutdown_dialog) {
        shutdown_dialog->deleteLater();
        shutdown_dialog = nullptr;
    }

    emulation_running = false;

    if (action_toggle_gameplay_recording) {
        action_toggle_gameplay_recording->setChecked(false);
    }
    if (action_toggle_instant_replay_buffer) {
        action_toggle_instant_replay_buffer->setChecked(false);
    }

    if (floating_translate_button) {
        floating_translate_button->SetVisibleState(false);
    }

    discord_rpc->Update();
    Common::FeralGamemode::Stop();

    // The emulation is stopped, so closing the window or not does not matter anymore
    disconnect(render_window, &GRenderWindow::Closed, this, &MainWindow::OnStopGame);

    if (ui->action_Fullscreen->isChecked() &&
        (isFullScreen() || (windowFlags() & Qt::FramelessWindowHint) ||
         (render_window && (render_window->isFullScreen() ||
                            (render_window->windowFlags() & Qt::FramelessWindowHint))))) {
        HideFullscreen();
    }

    // Update the GUI
    UpdateMenuState();

    render_window->hide();
    loading_screen->hide();
    loading_screen->Clear();
    if (game_list->IsEmpty()) {
        game_list_placeholder->show();
    } else {
        game_list->show();
    }
    game_list->SetFilterFocus();
    tas_label->clear();
    tas_label->setVisible(false);
    input_subsystem->GetTas()->Stop();
    OnTasStateChanged();
    render_window->FinalizeCamera();

    QtCommon::system->GetFrontendAppletHolder().SetCurrentAppletId(Service::AM::AppletId::None);

    // Enable all controllers
    QtCommon::system->HIDCore().SetSupportedStyleTag({Core::HID::NpadStyleSet::All});

    SetMouseCaptureState(false, false);
    render_window->removeEventFilter(render_window);
    render_window->setAttribute(Qt::WA_Hover, false);

    UpdateWindowTitle();

    // Disable status bar updates
    status_bar_update_timer.stop();
    shader_building_label->setVisible(false);
    res_scale_label->setVisible(false);
    emu_speed_label->setVisible(false);
    game_fps_label->setVisible(false);
    emu_frametime_label->setVisible(false);
        if (emu_ram_label) emu_ram_label->setVisible(false);

    renderer_status_button->setEnabled(!UISettings::values.has_broken_vulkan);
    refresh_button->setEnabled(true);
    refresh_button->setVisible(true);
    LoadFooterSettings();

    if (!firmware_label->text().isEmpty() &&
        !firmware_label->property("stormUserHidden").toBool()) {
        firmware_label->setVisible(true);
    }

    current_game_path.clear();
    CaptureControlsHelper::SetActiveGameLabel(QString());

    // When closing the game, destroy the GLWindow to clear the context after the game is closed
    if (!QtCommon::emu_thread) {
        render_window->ReleaseRenderTarget();
    }
    CrashReportDialog::ClearSessionActive();

    // Enable game list
    game_list->setEnabled(true);

    s_autofix_snapshot.Restore();
    RestoreSessionSettings();
    Settings::RestoreGlobalState(false);
    if (config) {
        config->SaveAllValues();
    }
    if (!m_is_closing_window) {
        QtCommon::system->HIDCore().ReloadInputDevices();
    }
    UpdateStatusButtons();
    UpdateGPUAccuracyButton();
    UpdateAirplaneModeButton();
    UpdateAstcRecompressText();
    UpdateAnisotropyText();
    UpdateResScaleText();
    UpdateVSyncText();
    UpdateSpeedLimitText();
    UpdateNvdecText();
    UpdateDockedButton();
    UpdateStatusBarResponsiveVisibility();
    m_is_stopping_emulation = false;
    if (!m_is_closing_window && stopped_prog_id != 0) {
        // Update only the stopped game's row to show new play time without a full library rescan
        if (!game_list->RefreshTitle(stopped_prog_id, false)) {
            game_list->SchedulePopulateAsync();
        }
    }
}

void MainWindow::ShutdownGame() {
    if (!emulation_running && QtCommon::emu_thread == nullptr) {
        return;
    }

    // TODO(crueter): make this common as well (frontend_common?)
    if (play_time_manager) {
        play_time_manager->Stop();
    }
    if (!m_is_stopping_emulation && emulation_running) {
        OnShutdownBegin();
    }
    OnEmulationStopped();
}

void MainWindow::StoreRecentFile(const QString& filename) {
    UISettings::values.recent_files.prepend(filename);
    UISettings::values.recent_files.removeDuplicates();
    while (UISettings::values.recent_files.size() > max_recent_files_item) {
        UISettings::values.recent_files.removeLast();
    }

    UpdateRecentFiles();
}

void MainWindow::UpdateRecentFiles() {
    const int num_recent_files =
        (std::min)(static_cast<int>(UISettings::values.recent_files.size()), max_recent_files_item);

    for (int i = 0; i < num_recent_files; i++) {
        const QString text = QStringLiteral("&%1. %2").arg(i + 1).arg(
            QFileInfo(UISettings::values.recent_files[i]).fileName());
        actions_recent_files[i]->setText(text);
        actions_recent_files[i]->setData(UISettings::values.recent_files[i]);
        actions_recent_files[i]->setToolTip(UISettings::values.recent_files[i]);
        actions_recent_files[i]->setVisible(true);
    }

    for (int j = num_recent_files; j < max_recent_files_item; ++j) {
        actions_recent_files[j]->setVisible(false);
    }

    // Enable the recent files menu if the list isn't empty
    ui->menu_recent_files->setEnabled(num_recent_files != 0);
}

void MainWindow::OnGameListLoadFile(QString game_path, u64 program_id) {
    if (emulation_running || (QtCommon::emu_thread && QtCommon::emu_thread->isRunning()) || QtCommon::system->IsPoweredOn()) {
        return;
    }
    auto params = ApplicationAppletParameters();
    params.program_id = program_id;

    BootGame(game_path, params);
}

// TODO(crueter): Common profile selector
