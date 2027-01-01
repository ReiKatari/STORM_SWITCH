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
    const std::string enc = VideoCore::HwRecorder::Instance().ActiveEncoderName();
    const char* ext = (enc.find("hevc") != std::string::npos) ? ".hevc"
                    : (enc == "mpeg4")                        ? ".m4v"
                                                              : ".h264";
    return CaptureDir() / (std::string(prefix) + "_" + ts.toStdString() + ext);
}

QString CaptureTitle() {
    return StormLang(QStringLiteral("Запись геймплея"), QStringLiteral("Gameplay Recording"),
                     QStringLiteral("Gameplay-Aufnahme"), QStringLiteral("Capture vidéo"),
                     QStringLiteral("游戏录制"), QStringLiteral("ゲームプレイ録画"));
}

QString ReplayTitle() {
    return StormLang(QStringLiteral("Мгновенный повтор"), QStringLiteral("Instant Replay"),
                     QStringLiteral("Sofortwiederholung"), QStringLiteral("Relecture instantanée"),
                     QStringLiteral("即时回放"), QStringLiteral("インスタントリプレイ"));
}

bool WarnNeedRunningGame(QWidget* parent, const QString& title) {
    QMessageBox::information(
        parent, title,
        StormLang(QStringLiteral("Сначала запустите игру, чтобы использовать запись или повтор."),
                  QStringLiteral("Launch a game first to use recording or instant replay."),
                  QStringLiteral("Starten Sie zuerst ein Spiel für Aufnahme oder Sofortwiederholung."),
                  QStringLiteral("Lancez d'abord un jeu pour utiliser la capture ou la relecture."),
                  QStringLiteral("请先启动游戏以使用录制或即时回放。"),
                  QStringLiteral("録画やインスタントリプレイを使うには先にゲームを起動してください。")));
    return false;
}

} // namespace

bool ToggleRecording(QWidget* parent, bool game_running) {
    auto& rec = VideoCore::HwRecorder::Instance();
    if (rec.IsRecording()) {
        rec.StopRecording();
        QMessageBox::information(
            parent, CaptureTitle(),
            StormLang(QStringLiteral("Запись остановлена и сохранена в папку:\n%1"),
                      QStringLiteral("Recording stopped and saved to:\n%1"),
                      QStringLiteral("Aufnahme gestoppt und gespeichert in:\n%1"),
                      QStringLiteral("Enregistrement arrêté et sauvegardé dans :\n%1"),
                      QStringLiteral("录制已停止并保存至：\n%1"),
                      QStringLiteral("録画を停止し保存しました：\n%1"))
                .arg(QString::fromStdString(Common::FS::PathToUTF8String(CaptureDir()))));
        return false;
    }
    if (!game_running) {
        return WarnNeedRunningGame(parent, CaptureTitle());
    }
    const auto path = ClipPath("rec");
    const bool ok = rec.StartRecording(path, 1280, 720, 60);
    if (ok) {
        QMessageBox::information(
            parent, CaptureTitle(),
            StormLang(QStringLiteral("Запись геймплея начата. Нажмите Ctrl+Alt+R для остановки и сохранения."),
                      QStringLiteral("Gameplay recording started. Press Ctrl+Alt+R to stop and save."),
                      QStringLiteral("Aufnahme gestartet. Drücken Sie Strg+Alt+R zum Stoppen."),
                      QStringLiteral("Capture démarrée. Appuyez sur Ctrl+Alt+R pour arrêter."),
                      QStringLiteral("录制已开始。按 Ctrl+Alt+R 停止并保存。"),
                      QStringLiteral("録画を開始しました。Ctrl+Alt+R で停止して保存します。")));
    }
    return ok;
}

bool ToggleInstantReplay(QWidget* parent, unsigned int window_seconds, bool game_running) {
    auto& rec = VideoCore::HwRecorder::Instance();
    if (!rec.IsReplayEnabled() && !game_running) {
        return WarnNeedRunningGame(parent, ReplayTitle());
    }
    const bool next = !rec.IsReplayEnabled();
    rec.SetInstantReplayEnabled(next, window_seconds);
    QMessageBox::information(
        parent, ReplayTitle(),
        next ? StormLang(QStringLiteral("Кольцевой буфер повтора (%1 с) включен."),
                         QStringLiteral("Circular replay buffer (%1s) enabled."),
                         QStringLiteral("Ringpuffer für Wiederholung (%1 s) aktiviert."),
                         QStringLiteral("Tampon de relecture (%1 s) activé."),
                         QStringLiteral("环形回放缓存（%1 秒）已开启。"),
                         QStringLiteral("リングリプレイバッファ（%1秒）を有効にしました。"))
                   .arg(window_seconds)
             : StormLang(QStringLiteral("Буфер мгновенного повтора выключен."),
                         QStringLiteral("Instant replay buffer disabled."),
                         QStringLiteral("Sofortwiederholungspuffer deaktiviert."),
                         QStringLiteral("Tampon de relecture désactivé."),
                         QStringLiteral("即时回放缓存已关闭。"),
                         QStringLiteral("インスタントリプレイバッファを無効にしました。")));
    return next;
}

bool SaveInstantReplayClip(QWidget* parent, unsigned int window_seconds, bool game_running) {
    auto& rec = VideoCore::HwRecorder::Instance();
    if (!rec.IsReplayEnabled()) {
        if (!game_running) {
            return WarnNeedRunningGame(parent, ReplayTitle());
        }
        rec.SetInstantReplayEnabled(true, window_seconds);
        QMessageBox::information(
            parent, ReplayTitle(),
            StormLang(QStringLiteral("Буфер мгновенного повтора (%1 с) включен. Нажмите Ctrl+Alt+S еще раз через несколько секунд игры для сохранения клипа."),
                      QStringLiteral("Instant replay buffer (%1s) enabled. Press Ctrl+Alt+S again after a few seconds of gameplay to save the clip."),
                      QStringLiteral("Sofortwiederholungspuffer (%1 s) aktiviert. Drücken Sie nach einigen Sekunden erneut Strg+Alt+S."),
                      QStringLiteral("Tampon (%1 s) activé. Appuyez à nouveau sur Ctrl+Alt+S après quelques secondes de jeu."),
                      QStringLiteral("回放缓存（%1 秒）已开启。游玩数秒后再次按 Ctrl+Alt+S 保存片段。"),
                      QStringLiteral("リプレイバッファ（%1秒）を有効にしました。数秒プレイ後に再度 Ctrl+Alt+S で保存できます。"))
                .arg(window_seconds));
        return true;
    }
    const auto dst = ClipPath("replay");
    const bool ok = rec.SaveInstantReplay(dst);
    QMessageBox::information(
        parent, ReplayTitle(),
        ok ? StormLang(QStringLiteral("Клип повтора сохранен:\n%1"),
                       QStringLiteral("Replay clip saved:\n%1"),
                       QStringLiteral("Wiederholungsclip gespeichert:\n%1"),
                       QStringLiteral("Clip enregistré :\n%1"),
                       QStringLiteral("回放片段已保存：\n%1"),
                       QStringLiteral("リプレイクリップを保存しました：\n%1"))
                 .arg(QString::fromStdString(Common::FS::PathToUTF8String(dst)))
           : StormLang(QStringLiteral("Буфер повтора пока пуст. Подождите несколько секунд активного геймплея."),
                       QStringLiteral("Replay buffer is still empty. Wait a few seconds of active gameplay."),
                       QStringLiteral("Der Puffer ist noch leer. Warten Sie einige Sekunden Gameplay ab."),
                       QStringLiteral("Le tampon est encore vide. Patientez quelques secondes de jeu."),
                       QStringLiteral("回放缓存仍为空，请等待数秒游戏画面。"),
                       QStringLiteral("バッファが空です。数秒ゲームを動かしてください。")));
    return ok;
}

} // namespace CaptureControlsHelper
