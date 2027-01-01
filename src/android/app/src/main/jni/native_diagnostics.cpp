// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <filesystem>

#include <jni.h>

#include "common/android/id_cache.h"
#include "common/android/android_common.h"
#include "common/common_types.h"
#include "common/fs/path_util.h"
#include "core/bug_bundle_exporter.h"
#include "core/hardware_diagnostics.h"
#include "video_core/capture/hw_recorder.h"

extern "C" {

JNIEXPORT jboolean JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_exportCleanBugBundle(
    JNIEnv* env, jobject obj, jlong title_id, jstring jgame_version, jstring joutput_path) {
    Core::BugBundleInput input{};
    input.title_id = static_cast<u64>(title_id);
    if (jgame_version != nullptr) {
        input.game_version = Common::Android::GetJString(env, jgame_version);
    }
    input.hardware = Core::RunHardwareDiagnostics();
    const auto out_str = Common::Android::GetJString(env, joutput_path);
    return Core::BugBundleExporter::ExportBugBundle(
               input, std::filesystem::path{Common::FS::ToU8String(out_str)})
               ? JNI_TRUE
               : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_startGameplayRecording(
    JNIEnv* env, jobject obj, jstring joutput_path) {
    const auto out_str = Common::Android::GetJString(env, joutput_path);
    return VideoCore::HwRecorder::Instance().StartRecording(
               std::filesystem::path{Common::FS::ToU8String(out_str)}, 1280, 720, 60)
               ? JNI_TRUE
               : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_stopGameplayRecording(
    JNIEnv* env, jobject obj) {
    VideoCore::HwRecorder::Instance().StopRecording();
}

JNIEXPORT jboolean JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_isGameplayRecording(
    JNIEnv* env, jobject obj) {
    return VideoCore::HwRecorder::Instance().IsRecording() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_setInstantReplayEnabled(
    JNIEnv* env, jobject obj, jboolean enabled, jint window_sec) {
    VideoCore::HwRecorder::Instance().SetInstantReplayEnabled(
        enabled != JNI_FALSE, static_cast<u32>(std::clamp(static_cast<int>(window_sec), 10, 60)));
}

JNIEXPORT jboolean JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_isInstantReplayEnabled(
    JNIEnv* env, jobject obj) {
    return VideoCore::HwRecorder::Instance().IsReplayEnabled() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL Java_org_yuzu_yuzu_1emu_NativeLibrary_saveInstantReplayClip(
    JNIEnv* env, jobject obj, jstring joutput_path) {
    const auto out_str = Common::Android::GetJString(env, joutput_path);
    return VideoCore::HwRecorder::Instance().SaveInstantReplay(
               std::filesystem::path{Common::FS::ToU8String(out_str)})
               ? JNI_TRUE
               : JNI_FALSE;
}

} // extern "C"
