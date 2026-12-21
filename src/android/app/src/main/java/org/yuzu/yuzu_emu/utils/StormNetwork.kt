// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.os.Build
import okhttp3.ConnectionPool
import okhttp3.OkHttpClient
import org.yuzu.yuzu_emu.BuildConfig
import java.util.concurrent.TimeUnit

/**
 * Shared HTTP client and unified User-Agent configuration for STORM SWITCH Android.
 */
object StormNetwork {
    val USER_AGENT: String =
        "StormSwitch/${BuildConfig.VERSION_NAME} (Android ${Build.VERSION.RELEASE})"

    val BROWSER_USER_AGENT: String =
        "Mozilla/5.0 (Linux; Android ${Build.VERSION.RELEASE}; Mobile) " +
            "AppleWebKit/537.36 (KHTML, like Gecko) Chrome/128.0.0.0 " +
            "StormSwitch/${BuildConfig.VERSION_NAME}"

    val sharedClient: OkHttpClient by lazy {
        OkHttpClient.Builder()
            .dns(SmartDns)
            .connectTimeout(15, TimeUnit.SECONDS)
            .readTimeout(25, TimeUnit.SECONDS)
            .writeTimeout(25, TimeUnit.SECONDS)
            .followRedirects(true)
            .followSslRedirects(true)
            .retryOnConnectionFailure(true)
            .connectionPool(ConnectionPool(8, 2, TimeUnit.MINUTES))
            .build()
    }

    val downloadClient: OkHttpClient by lazy {
        sharedClient.newBuilder()
            .connectTimeout(15, TimeUnit.SECONDS)
            .readTimeout(45, TimeUnit.SECONDS)
            .writeTimeout(45, TimeUnit.SECONDS)
            .build()
    }
}
