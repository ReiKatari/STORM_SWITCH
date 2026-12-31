// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/render/capture_controls_helper.h"

#include <QDateTime>
#include <QDir>
#include <QMessageBox>
#include <QString>

#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "storm_switch/common/storm_lang.h"
#include "video_core/capture/hw_recorder.h"

namespace CaptureControlsHelper {
namespace {

std::filesystem::path CaptureDir() {
    const auto dir = Common::FS::GetEdenPath(Common::FS::EdenPath::ScreenshotsDir) / "clips";
    void(Common::FS::CreateDirs(dir));
    return dir;
}

std::filesystem::path ClipPath(const char* prefix) {
    const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    return CaptureDir() / (std::string(prefix) + "_" + ts.toStdString() + ".h264");
}

} // namespace

void ToggleRecording(QWidget* parent) {
    auto& rec = VideoCore::HwRecorder::Instance();
    if (rec.IsRecording()) {
        rec.StopRecording();
        QMessageBox::information(parent, QStringLiteral("STORM Capture"),
                                 StormLang(QStringLiteral("Запись остановлена и сохранена."),
                                           QStringLiteral("Recording stopped and saved.")));
    } else {
        (void)rec.StartRecording(ClipPath("rec"), 1280, 720, 60);
    }
}

void ToggleInstantReplay(QWidget* parent, unsigned int window_seconds) {
    auto& rec = VideoCore::HwRecorder::Instance();
    const bool next = !rec.IsReplayEnabled();
    rec.SetInstantReplayEnabled(next, window_seconds);
    QMessageBox::information(
        parent, QStringLiteral("STORM Instant Replay"),
        next ? StormLang(QStringLiteral("Кольцевой Instant Replay (%1 с) включен."),
                         QStringLiteral("Ring Instant Replay (%1s) enabled.")).arg(window_seconds)
             : StormLang(QStringLiteral("Instant Replay выключен."),
                         QStringLiteral("Instant Replay disabled.")));
}

void SaveInstantReplayClip(QWidget* parent, unsigned int window_seconds) {
    auto& rec = VideoCore::HwRecorder::Instance();
    if (!rec.IsReplayEnabled()) {
        rec.SetInstantReplayEnabled(true, window_seconds);
    }
    const bool ok = rec.SaveInstantReplay(ClipPath("replay"));
    QMessageBox::information(
        parent, QStringLiteral("STORM Instant Replay"),
        ok ? StormLang(QStringLiteral("Клип Instant Replay сохранен."),
                       QStringLiteral("Instant Replay clip saved."))
           : StormLang(QStringLiteral("Буфер Instant Replay пока пуст."),
                       QStringLiteral("Instant Replay buffer is still empty.")));
}

} // namespace CaptureControlsHelper
