// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package org.yuzu.yuzu_emu

import android.app.Application
import android.app.NotificationChannel
import android.app.NotificationManager
import android.content.Context
import kotlinx.coroutines.launch
import org.yuzu.yuzu_emu.features.input.NativeInput
import java.io.File
import java.io.FileOutputStream
import android.content.res.Configuration
import android.os.Build
import android.os.LocaleList
import org.yuzu.yuzu_emu.features.settings.model.IntSetting
import org.yuzu.yuzu_emu.utils.DirectoryInitialization
import org.yuzu.yuzu_emu.utils.DocumentsTree
import org.yuzu.yuzu_emu.utils.GpuDriverHelper
import org.yuzu.yuzu_emu.utils.Log
import org.yuzu.yuzu_emu.utils.PowerStateUpdater
import org.yuzu.yuzu_emu.utils.ControllerNavigationGlobalHook
import org.yuzu.yuzu_emu.utils.FullscreenHelper
import java.util.Locale

fun Context.getPublicFilesDir(): File = File(android.os.Environment.getExternalStorageDirectory(), "STORM SWITCH")

class YuzuApplication : Application() {
    internal fun createNotificationChannels() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) {
            return
        }
        val name: CharSequence = getString(R.string.app_notification_channel_name)
        val description = getString(R.string.app_notification_channel_description)
        val foregroundService = NotificationChannel(
            getString(R.string.app_notification_channel_id),
            name,
            NotificationManager.IMPORTANCE_DEFAULT
        )
        foregroundService.description = description
        foregroundService.setSound(null, null)
        foregroundService.vibrationPattern = null

        val noticeChannel = NotificationChannel(
            getString(R.string.notice_notification_channel_id),
            getString(R.string.notice_notification_channel_name),
            NotificationManager.IMPORTANCE_HIGH
        )
        noticeChannel.description = getString(R.string.notice_notification_channel_description)
        noticeChannel.setSound(null, null)

        val stormDownloadChannel = NotificationChannel(
            "storm_downloads_channel",
            getString(R.string.storm_notif_channel_name),
            NotificationManager.IMPORTANCE_LOW
        ).apply {
            setDescription(getString(R.string.storm_notif_channel_desc))
            setSound(null, null)
            enableVibration(false)
        }

        // Register the channel with the system; you can't change the importance
        // or other notification behaviors after this
        val notificationManager = getSystemService(NotificationManager::class.java)
        notificationManager.createNotificationChannel(noticeChannel)
        notificationManager.createNotificationChannel(foregroundService)
        notificationManager.createNotificationChannel(stormDownloadChannel)
    }

    override fun attachBaseContext(base: Context) {
        super.attachBaseContext(applyLanguage(base))
        org.yuzu.yuzu_emu.utils.CrashHandler.install(base)
    }

    private fun trimAppMemoryCaches(level: Int, aggressive: Boolean) {
        try {
            org.yuzu.yuzu_emu.utils.GameIconUtils.clearMemoryCache()
        } catch (err: Throwable) {
            Log.warning("[YuzuApplication] memory trim Coil clear failed: ${err.message}")
        }
        try {
            org.yuzu.yuzu_emu.translator.ocr.GameTextRecognizer.closeAllIdle()
        } catch (err: Throwable) {
            Log.warning("[YuzuApplication] memory trim OCR close failed: ${err.message}")
        }
        try {
            org.yuzu.yuzu_emu.translator.GameTranslatorManager.trimAllMemoryCaches()
        } catch (err: Throwable) {
            Log.warning("[YuzuApplication] memory trim translator cache clear failed: ${err.message}")
        }
        try {
            org.yuzu.yuzu_emu.fragments.StormWorldCoverLoader.clearCoverCache()
        } catch (err: Throwable) {
            Log.warning("[YuzuApplication] memory trim cover cache clear failed: ${err.message}")
        }
        try {
            org.yuzu.yuzu_emu.fragments.EmulationFragment.trimMemoryCaches()
        } catch (err: Throwable) {
            Log.warning("[YuzuApplication] memory trim pausedFrameBitmap recycle failed: ${err.message}")
        }
        try {
            if (NativeLibrary.isNativeLoaded && (aggressive || NativeLibrary.isRunning())) {
                NativeLibrary.flushMemoryCachesWithLevel(level)
            }
        } catch (err: Throwable) {
            Log.warning("[YuzuApplication] memory trim native flush failed: ${err.message}")
        }
    }

    override fun onTrimMemory(level: Int) {
        super.onTrimMemory(level)
        if (level >= android.content.ComponentCallbacks2.TRIM_MEMORY_RUNNING_MODERATE ||
            level == android.content.ComponentCallbacks2.TRIM_MEMORY_UI_HIDDEN
        ) {
            Log.info("[YuzuApplication] onTrimMemory(level=$level): flushing native GPU/VRAM, OCR, cover, bitmap and Coil caches")
            trimAppMemoryCaches(level, aggressive = level >= android.content.ComponentCallbacks2.TRIM_MEMORY_BACKGROUND)
        }
    }

    override fun onLowMemory() {
        super.onLowMemory()
        Log.warning("[YuzuApplication] onLowMemory(): aggressively flushing native, OCR, cover, bitmap and Coil caches to prevent LMKD kill")
        trimAppMemoryCaches(android.content.ComponentCallbacks2.TRIM_MEMORY_COMPLETE, aggressive = true)
    }

    override fun onCreate() {
        super.onCreate()
        application = this
        org.yuzu.yuzu_emu.utils.CrashHandler.install(this)
        org.yuzu.yuzu_emu.utils.StormDesignEngine.install(this)

        try {
            val startedActivities = java.util.concurrent.atomic.AtomicInteger(0)
            val fragmentCallbacksByActivity = java.util.WeakHashMap<
                androidx.fragment.app.FragmentActivity,
                androidx.fragment.app.FragmentManager.FragmentLifecycleCallbacks
            >()
            registerActivityLifecycleCallbacks(object : ActivityLifecycleCallbacks {
                override fun onActivityCreated(activity: android.app.Activity, savedInstanceState: android.os.Bundle?) {
                    FullscreenHelper.applyToActivity(activity)
                    if (activity is androidx.fragment.app.FragmentActivity) {
                        val cb = object : androidx.fragment.app.FragmentManager.FragmentLifecycleCallbacks() {
                            override fun onFragmentStarted(
                                fm: androidx.fragment.app.FragmentManager,
                                f: androidx.fragment.app.Fragment
                            ) {
                                if (f is androidx.fragment.app.DialogFragment) {
                                    f.dialog?.window?.let { dialogWindow ->
                                        FullscreenHelper.applyToWindow(
                                            dialogWindow,
                                            FullscreenHelper.isFullscreenEnabled(activity)
                                        )
                                    }
                                }
                            }
                        }
                        fragmentCallbacksByActivity[activity] = cb
                        activity.supportFragmentManager.registerFragmentLifecycleCallbacks(cb, true)
                    }
                }

                override fun onActivityStarted(activity: android.app.Activity) {
                    if (startedActivities.incrementAndGet() == 1) {
                        PowerStateUpdater.resume()
                    }
                    FullscreenHelper.applyToActivity(activity)
                }

                override fun onActivityResumed(activity: android.app.Activity) {
                    FullscreenHelper.applyToActivity(activity)
                }

                override fun onActivityPaused(activity: android.app.Activity) {}
                override fun onActivityStopped(activity: android.app.Activity) {
                    if (startedActivities.decrementAndGet().coerceAtLeast(0) == 0) {
                        startedActivities.set(0)
                        PowerStateUpdater.pause()
                    }
                }
                override fun onActivitySaveInstanceState(activity: android.app.Activity, outState: android.os.Bundle) {}
                override fun onActivityDestroyed(activity: android.app.Activity) {
                    if (activity is androidx.fragment.app.FragmentActivity) {
                        fragmentCallbacksByActivity.remove(activity)?.let { cb ->
                            activity.supportFragmentManager.unregisterFragmentLifecycleCallbacks(cb)
                        }
                    }
                }
            })
        } catch (e: Exception) {
            org.yuzu.yuzu_emu.utils.CrashHandler.logError(this, "FullscreenLifecycleCallbacks", e)
        }

        try {
            ControllerNavigationGlobalHook.install(this)
        } catch (e: Exception) {
            org.yuzu.yuzu_emu.utils.CrashHandler.logError(this, "ControllerNavigationGlobalHook.install", e)
        }

        try {
            documentsTree = DocumentsTree()
        } catch (e: Exception) {
            org.yuzu.yuzu_emu.utils.CrashHandler.logError(this, "DocumentsTree", e)
        }

        // B-02: Run heavy storage/config/native system initialization and secondary services
        // lazily via Jetpack App Startup on Dispatchers.IO behind SplashScreen API so
        // Application.onCreate() finishes immediately without blocking the first frame.
        kotlinx.coroutines.CoroutineScope(kotlinx.coroutines.Dispatchers.IO).launch {
            try {
                androidx.startup.AppInitializer.getInstance(this@YuzuApplication)
                    .initializeComponent(org.yuzu.yuzu_emu.utils.PostStartupServicesInitializer::class.java)
            } catch (e: Exception) {
                DirectoryInitialization.markReadyFallback()
                driverInitDeferred.complete(Unit)
                org.yuzu.yuzu_emu.utils.CrashHandler.logError(this@YuzuApplication, "AppStartup", e)
            }
        }
    }

    companion object {
        var documentsTree: DocumentsTree? = null
        lateinit var application: YuzuApplication
        val driverInitDeferred = kotlinx.coroutines.CompletableDeferred<Unit>()

        val appContext: Context
            get() = application.applicationContext

        // J-05: Only verified >=95% (100%) complete locales are exposed in UI;
        // numeric IDs match appLanguageValues in arrays.xml (26 = Hindi for config compat).
        private val SUPPORTED_LANGUAGE_CODES: Map<Int, String> = mapOf(
            0 to "system",
            1 to "en",
            2 to "es",
            3 to "fr",
            4 to "de",
            5 to "it",
            6 to "pt",
            7 to "pt-BR",
            8 to "ru",
            9 to "ja",
            10 to "ko",
            11 to "zh-CN",
            12 to "zh-TW",
            17 to "uk",
            18 to "vi",
            20 to "ar",
            26 to "hi",
            27 to "be",
            28 to "ur",
            29 to "bn"
        )

        fun getLocalizedContext(): Context {
            return applyLanguage(appContext)
        }

        /**
         * J-10: Returns the normalized primary language code selected in app settings
         * (e.g. "ru", "de", "fr", "ja", "zh", "en"), falling back to the system locale
         * only when app_language is set to "system".
         */
        fun getActiveAppLanguageCode(context: Context? = null): String {
            val ctx = context ?: try {
                appContext
            } catch (e: Exception) {
                android.util.Log.w("YuzuApplication", "appContext unavailable: ${e.message}")
                null
            }
            val prefs = if (ctx != null) {
                try {
                    androidx.preference.PreferenceManager.getDefaultSharedPreferences(ctx)
                } catch (e: Exception) {
                    android.util.Log.w("YuzuApplication", "SharedPreferences unavailable: ${e.message}")
                    null
                }
            } else {
                null
            }
            val savedIdx = prefs?.getInt("app_language", -1) ?: -1
            val languageIndex = if (savedIdx >= 0) {
                savedIdx
            } else if (DirectoryInitialization.areDirectoriesReady && org.yuzu.yuzu_emu.NativeLibrary.isNativeLoaded) {
                try {
                    IntSetting.APP_LANGUAGE.getInt()
                } catch (e: UnsatisfiedLinkError) {
                    android.util.Log.w("YuzuApplication", "APP_LANGUAGE JNI unavailable: ${e.message}")
                    0
                } catch (e: Exception) {
                    android.util.Log.w("YuzuApplication", "APP_LANGUAGE read failed: ${e.message}")
                    0
                }
            } else {
                0
            }

            val configured = SUPPORTED_LANGUAGE_CODES[languageIndex] ?: "system"
            val rawTag = if (configured == "system" || configured.isEmpty()) {
                try {
                    android.content.res.Resources.getSystem().configuration.locales[0].language
                } catch (e: Exception) {
                    android.util.Log.w("YuzuApplication", "System locale lookup failed: ${e.message}")
                    Locale.getDefault().language
                }
            } else {
                configured
            }
            return rawTag.substringBefore('-').substringBefore('_').lowercase(Locale.ROOT)
        }

        fun setAppLocale(languageIndex: Int) {
            val langCode = SUPPORTED_LANGUAGE_CODES[languageIndex] ?: "system"
            val effectiveIndex = if (languageIndex in SUPPORTED_LANGUAGE_CODES) languageIndex else 0
            try {
                androidx.preference.PreferenceManager.getDefaultSharedPreferences(appContext)
                    .edit()
                    .putInt("app_language", effectiveIndex)
                    .putString("app_language_code", langCode)
                    .commit()
                IntSetting.APP_LANGUAGE.setInt(effectiveIndex)
            } catch (e: Exception) {
                e.printStackTrace()
            }
            applyLanguage(appContext)
            if (langCode == "system") {
                androidx.appcompat.app.AppCompatDelegate.setApplicationLocales(
                    androidx.core.os.LocaleListCompat.getEmptyLocaleList()
                )
            } else {
                androidx.appcompat.app.AppCompatDelegate.setApplicationLocales(
                    androidx.core.os.LocaleListCompat.forLanguageTags(langCode)
                )
            }
        }

        fun applyLanguage(context: Context): Context {
            val prefs = try {
                androidx.preference.PreferenceManager.getDefaultSharedPreferences(context)
            } catch (e: Exception) { android.util.Log.w("YuzuApplication", "SharedPreferences unavailable: ${e.message}"); null }
            val savedIdx = prefs?.getInt("app_language", -1) ?: -1
            val languageIndex = if (savedIdx >= 0) {
                savedIdx
            } else if (DirectoryInitialization.areDirectoriesReady && org.yuzu.yuzu_emu.NativeLibrary.isNativeLoaded) {
                try {
                    IntSetting.APP_LANGUAGE.getInt()
                } catch (e: UnsatisfiedLinkError) {
                    android.util.Log.w("YuzuApplication", "applyLanguage JNI unavailable: ${e.message}")
                    0
                } catch (e: Exception) {
                    android.util.Log.w("YuzuApplication", "applyLanguage read failed: ${e.message}")
                    0
                }
            } else {
                0
            }

            val langCode = SUPPORTED_LANGUAGE_CODES[languageIndex] ?: "system"

            if (langCode == "system" || langCode.isEmpty()) {
                val sysLocale = android.content.res.Resources.getSystem().configuration.locales[0]
                Locale.setDefault(sysLocale)
                val config = Configuration(context.resources.configuration)
                config.setLocale(sysLocale)
                config.setLocales(LocaleList(sysLocale))
                config.setLayoutDirection(sysLocale)
                @Suppress("DEPRECATION")
                context.resources.updateConfiguration(config, context.resources.displayMetrics)
                return context.createConfigurationContext(config)
            }

            val locale = when {
                langCode.contains("-") -> {
                    val parts = langCode.split("-")
                    Locale.Builder().setLanguage(parts[0]).setRegion(parts[1]).build()
                }
                else -> Locale.Builder().setLanguage(langCode).build()
            }

            Locale.setDefault(locale)

            val config = Configuration(context.resources.configuration)
            config.setLocales(LocaleList(locale))
            config.setLayoutDirection(locale)

            @Suppress("DEPRECATION")
            context.resources.updateConfiguration(config, context.resources.displayMetrics)

            return context.createConfigurationContext(config)
        }
    }
}
