// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <qdebug.h>
#include "common/logging.h"
#include "core/core.h"
#include "core/cpu_manager.h"
#include "emu_thread.h"
#include "qt_common/qt_common.h"
#include "video_core/gpu.h"
#include "video_core/rasterizer_interface.h"
#include "video_core/renderer_base.h"

EmuThread::EmuThread() {}

EmuThread::~EmuThread() = default;

void EmuThread::run() {
    Common::SetCurrentThreadName("EmuControlThread");
    try {
        auto& gpu = QtCommon::system->GPU();
        auto stop_token = m_stop_source.get_token();

        QtCommon::system->RegisterHostThread();

        // Main process has been loaded. Make the context current to this thread and begin GPU and
        // CPU execution.
        gpu.ObtainContext();

        emit LoadProgress(VideoCore::LoadCallbackStage::Prepare, 0, 0);
        if (Settings::values.use_disk_shader_cache.GetValue()) {
            QtCommon::system->Renderer().ReadRasterizer()->LoadDiskResources(
                QtCommon::system->GetApplicationProcessProgramID(), stop_token,
                [this](VideoCore::LoadCallbackStage stage, std::size_t value, std::size_t total) {
                    emit LoadProgress(stage, value, total);
                });
        }
        emit LoadProgress(VideoCore::LoadCallbackStage::Complete, 0, 0);

        gpu.ReleaseContext();
        if (!stop_token.stop_requested()) {
            gpu.Start();

            if (m_should_run) {
                QtCommon::system->Run();
            }

            QtCommon::system->GetCpuManager().OnGpuReady();

            if (QtCommon::system->DebuggerEnabled()) {
                QtCommon::system->InitializeDebugger();
            }
        }

        while (!stop_token.stop_requested()) {
            std::unique_lock lk{m_should_run_mutex};
            if (m_should_run) {
                m_stopped.Reset();
                lk.unlock();
                QtCommon::system->Run();
                lk.lock();
                if (stop_token.stop_requested()) {
                    break;
                }
                m_should_run_cv.wait(lk, stop_token, [&] { return !m_should_run; });
            } else {
                lk.unlock();
                QtCommon::system->Pause();
                m_stopped.Set();
                lk.lock();
                if (stop_token.stop_requested()) {
                    break;
                }
                if (!m_should_run) {
                    EmulationPaused(lk);
                    m_should_run_cv.wait(lk, stop_token, [&] { return m_should_run; });
                    if (stop_token.stop_requested()) {
                        break;
                    }
                    EmulationResumed(lk);
                }
            }
        }

        // Shutdown the main emulated process
        QtCommon::system->DetachDebugger();
        QtCommon::system->ShutdownMainProcess();
    } catch (const std::exception& e) {
        LOG_CRITICAL(Frontend, "Unhandled exception on EmuControlThread: {}", e.what());
    } catch (...) {
        LOG_CRITICAL(Frontend, "Unknown unhandled exception on EmuControlThread");
    }
}

// Unlock while emitting signals so that the main thread can
// continue pumping events.

void EmuThread::EmulationPaused(std::unique_lock<std::mutex>& lk) {
    lk.unlock();
    emit DebugModeEntered();
    lk.lock();
}

void EmuThread::EmulationResumed(std::unique_lock<std::mutex>& lk) {
    lk.unlock();
    emit DebugModeLeft();
    lk.lock();
}
