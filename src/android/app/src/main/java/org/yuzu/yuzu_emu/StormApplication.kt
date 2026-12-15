// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu

import android.content.Context

/**
 * Canonical STORM SWITCH internal Kotlin alias for the Android Application singleton (L-07).
 *
 * Preserves the runtime class name `org.yuzu.yuzu_emu.YuzuApplication` and Android `applicationId`
 * (`dev.storm_switch`) so existing user installs, JNI FindClass lookups, and launcher shortcuts
 * remain 100% compatible while new and refactored Kotlin code adopts STORM naming.
 */
typealias StormApplication = YuzuApplication

object StormApp {
    val application: StormApplication
        get() = YuzuApplication.application

    val context: Context
        get() = YuzuApplication.appContext
}
