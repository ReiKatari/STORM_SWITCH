// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.ui.main

import android.content.Intent
import android.content.Context
import android.net.Uri
import android.os.Bundle
import android.view.View
import android.view.ViewGroup.MarginLayoutParams
import android.view.KeyEvent
import android.view.WindowManager
import android.view.animation.PathInterpolator
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.viewModels
import androidx.appcompat.app.AppCompatActivity
import androidx.core.content.ContextCompat
import androidx.core.splashscreen.SplashScreen.Companion.installSplashScreen
import androidx.core.view.ViewCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.navigation.NavController
import androidx.navigation.fragment.NavHostFragment
import androidx.preference.PreferenceManager
import com.google.android.material.color.MaterialColors
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import java.io.File
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.databinding.ActivityMainBinding
import org.yuzu.yuzu_emu.dialogs.NetPlayDialog
import org.yuzu.yuzu_emu.features.settings.model.Settings
import org.yuzu.yuzu_emu.fragments.AddGameFolderDialogFragment
import org.yuzu.yuzu_emu.fragments.MessageDialogFragment
import org.yuzu.yuzu_emu.model.AddonViewModel
import org.yuzu.yuzu_emu.model.DriverViewModel
import org.yuzu.yuzu_emu.model.GamesViewModel
import org.yuzu.yuzu_emu.model.HomeViewModel
import android.os.Build
import org.yuzu.yuzu_emu.model.TaskViewModel
import org.yuzu.yuzu_emu.utils.*
import org.yuzu.yuzu_emu.utils.ViewUtils.setVisible
import androidx.core.content.edit
import androidx.lifecycle.lifecycleScope
import org.yuzu.yuzu_emu.activities.EmulationActivity
import kotlin.text.compareTo
import androidx.core.net.toUri
import com.google.android.material.progressindicator.LinearProgressIndicator
import com.google.android.material.textview.MaterialTextView
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.updater.APKDownloader
import org.yuzu.yuzu_emu.updater.APKInstaller
import org.yuzu.yuzu_emu.updater.StormUpdateManager
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import androidx.documentfile.provider.DocumentFile

class MainActivity : AppCompatActivity(), ThemeProvider {
    private lateinit var binding: ActivityMainBinding

    private val homeViewModel: HomeViewModel by viewModels()
    private val gamesViewModel: GamesViewModel by viewModels()
    private val taskViewModel: TaskViewModel by viewModels()
    private val addonViewModel: AddonViewModel by viewModels()
    private val driverViewModel: DriverViewModel by viewModels()

    override var themeId: Int = 0

    private val CHECKED_DECRYPTION = "CheckedDecryption"
    private var checkedDecryption = false
    private var hasPassedInitialResume = false

    private val requestStoragePermissionLauncher = registerForActivityResult(
        ActivityResultContracts.StartActivityForResult()
    ) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            if (android.os.Environment.isExternalStorageManager()) {
                lifecycleScope.launch(Dispatchers.IO) {
                    DirectoryInitialization.awaitReady()
                    DirectoryInitialization.initializeSharedStorage()
                }
            }
        }
    }

    private val requestLegacyStorageLauncher = registerForActivityResult(
        ActivityResultContracts.RequestMultiplePermissions()
    ) { permissions ->
        if (permissions[android.Manifest.permission.WRITE_EXTERNAL_STORAGE] == true ||
            permissions[android.Manifest.permission.READ_EXTERNAL_STORAGE] == true) {
            lifecycleScope.launch(Dispatchers.IO) {
                DirectoryInitialization.awaitReady()
                DirectoryInitialization.initializeSharedStorage()
            }
        }
    }

    fun checkAllFilesAccessPermission() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            if (!android.os.Environment.isExternalStorageManager()) {
                try {
                    val intent = Intent(android.provider.Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION).apply {
                        data = Uri.fromParts("package", packageName, null)
                    }
                    requestStoragePermissionLauncher.launch(intent)
                } catch (_: Exception) {
                    try {
                        val intent = Intent(android.provider.Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION)
                        requestStoragePermissionLauncher.launch(intent)
                    } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[MainActivity] ${err.message ?: "error"}") }
                }
            } else {
                val migrated = PreferenceManager.getDefaultSharedPreferences(applicationContext)
                    .getBoolean("legacy_shared_storage_migrated_v1", false)
                if (!migrated) {
                    lifecycleScope.launch(Dispatchers.IO) {
                        DirectoryInitialization.awaitReady()
                        DirectoryInitialization.initializeSharedStorage()
                    }
                }
            }
        } else {
            val writeGranted = ContextCompat.checkSelfPermission(this, android.Manifest.permission.WRITE_EXTERNAL_STORAGE) == android.content.pm.PackageManager.PERMISSION_GRANTED
            val readGranted = ContextCompat.checkSelfPermission(this, android.Manifest.permission.READ_EXTERNAL_STORAGE) == android.content.pm.PackageManager.PERMISSION_GRANTED
            if (!writeGranted || !readGranted) {
                requestLegacyStorageLauncher.launch(arrayOf(
                    android.Manifest.permission.READ_EXTERNAL_STORAGE,
                    android.Manifest.permission.WRITE_EXTERNAL_STORAGE
                ))
            } else {
                val migrated = PreferenceManager.getDefaultSharedPreferences(applicationContext)
                    .getBoolean("legacy_shared_storage_migrated_v1", false)
                if (!migrated) {
                    lifecycleScope.launch(Dispatchers.IO) {
                        DirectoryInitialization.awaitReady()
                        DirectoryInitialization.initializeSharedStorage()
                    }
                }
            }
        }
    }

    override fun attachBaseContext(base: Context) {
        super.attachBaseContext(YuzuApplication.applyLanguage(base))
        CrashHandler.install(base)
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        try {
            val splashScreen = installSplashScreen()
            splashScreen.setKeepOnScreenCondition { !DirectoryInitialization.areDirectoriesReady }
        } catch (t: Exception) {
            CrashHandler.logError(this, "MainActivity.installSplashScreen", t)
        }

        try {
            ThemeHelper.ThemeChangeListener(this)
            ThemeHelper.setTheme(this)
        } catch (t: Exception) {
            CrashHandler.logError(this, "MainActivity.ThemeHelper", t)
        }

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            window.attributes.layoutInDisplayCutoutMode =
                WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
        }

        super.onCreate(savedInstanceState)

        val firstTimeSetup = PreferenceManager.getDefaultSharedPreferences(applicationContext)
            .getBoolean(Settings.PREF_FIRST_APP_LAUNCH, true)
        if (!firstTimeSetup) {
            checkAllFilesAccessPermission()
        }

        lifecycleScope.launch(Dispatchers.IO) {
            try {
                DirectoryInitialization.awaitReady()
                NativeLibrary.initMultiplayer()
            } catch (t: Exception) {
                CrashHandler.logError(this@MainActivity, "MainActivity.initMultiplayer", t)
            }
        }

        lifecycleScope.launch {
            DirectoryInitialization.awaitReady()
            if (!isFinishing && !isDestroyed) {
                ThemeHelper.setCorrectTheme(this@MainActivity)
            }
        }

        binding = ActivityMainBinding.inflate(layoutInflater)

        val activeDisplay = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            display
        } else {
            @Suppress("DEPRECATION")
            windowManager.defaultDisplay
        }
        activeDisplay?.let { disp ->
            val currentMode = disp.mode
            val supportedModes = disp.supportedModes
            val sameResolutionModes = supportedModes.filter { mode ->
                mode.physicalWidth == currentMode.physicalWidth &&
                    mode.physicalHeight == currentMode.physicalHeight
            }
            val maxRefreshRate = (if (sameResolutionModes.isNotEmpty()) sameResolutionModes else supportedModes.toList())
                .maxByOrNull { mode -> mode.refreshRate }

            if (maxRefreshRate != null &&
                maxRefreshRate.physicalWidth == currentMode.physicalWidth &&
                maxRefreshRate.physicalHeight == currentMode.physicalHeight
            ) {
                val layoutParams = window.attributes
                layoutParams.preferredDisplayModeId = maxRefreshRate.modeId
                window.attributes = layoutParams
            }
        }

        setContentView(binding.root)
        binding.root.post { StormWordIntegrity.enforce(binding.root) }
        // StormButton3dHelper removed

        if (savedInstanceState != null) {
            checkedDecryption = savedInstanceState.getBoolean(CHECKED_DECRYPTION)
        }
        if (!checkedDecryption) {
            val firstTimeSetup = PreferenceManager.getDefaultSharedPreferences(applicationContext)
                .getBoolean(Settings.PREF_FIRST_APP_LAUNCH, true)
            if (!firstTimeSetup) {
                checkKeys()
            }
            checkedDecryption = true
        }

        WindowCompat.setDecorFitsSystemWindows(window, false)
        window.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING)
        ThemeHelper.applySystemBarsTheme(window, this)

        window.statusBarColor =
            ContextCompat.getColor(applicationContext, android.R.color.transparent)
        window.navigationBarColor =
            ContextCompat.getColor(applicationContext, android.R.color.transparent)

        binding.statusBarShade.setBackgroundColor(
            ThemeHelper.getColorWithOpacity(
                MaterialColors.getColor(
                    binding.root,
                    com.google.android.material.R.attr.colorSurface
                ),
                ThemeHelper.SYSTEM_BAR_ALPHA
            )
        )
        if (InsetsHelper.getSystemGestureType(applicationContext) != InsetsHelper.GESTURE_NAVIGATION) {
            binding.navigationBarShade.setBackgroundColor(
                ThemeHelper.getColorWithOpacity(
                    MaterialColors.getColor(
                        binding.root,
                        com.google.android.material.R.attr.colorSurface
                    ),
                    ThemeHelper.SYSTEM_BAR_ALPHA
                )
            )
        }

        if (FullscreenHelper.isFullscreenEnabled(applicationContext)) {
            binding.statusBarShade.visibility = View.GONE
            binding.navigationBarShade.visibility = View.GONE
        }

        val navHostFragment =
            supportFragmentManager.findFragmentById(R.id.fragment_container) as NavHostFragment
        setUpNavigation(navHostFragment.navController)

        homeViewModel.statusBarShadeVisible.collect(this) { showStatusBarShade(it) }
        homeViewModel.contentToInstall.collect(
            this,
            resetState = { homeViewModel.setContentToInstall(null) }
        ) {
            if (it != null) {
                installContent(it)
            }
        }
        homeViewModel.checkKeys.collect(this, resetState = { homeViewModel.setCheckKeys(false) }) {
            if (it) checkKeys()
        }

        // Dismiss previous notifications (should not happen unless a crash occurred)
        EmulationActivity.stopForegroundService(this)

        ThemeHelper.applySystemBarsTheme(window, this)

        val isFirstLaunch = PreferenceManager.getDefaultSharedPreferences(applicationContext)
                .getBoolean(Settings.PREF_FIRST_APP_LAUNCH, true)

        setInsets()
        applyFullscreenPreference()

        // M-16: Defer background update check and catalog sync until after initial game list renders
        lifecycleScope.launch(Dispatchers.IO) {
            kotlinx.coroutines.delay(3000L)
            if (!isFirstLaunch) {
                withContext(Dispatchers.Main) {
                    if (!isFinishing && !isDestroyed) {
                        StormUpdateManager.checkForUpdates(this@MainActivity, manual = false)
                    }
                }
            }
            try {
                org.yuzu.yuzu_emu.fragments.StormGamesWorldDialogFragment.syncCatalogInBackground(applicationContext)
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[MainActivity] ${err.message ?: "error"}") }
        }
    }

    fun checkForUpdates(manual: Boolean = false) {
        StormUpdateManager.checkForUpdates(this, manual = manual)
    }

    fun displayMultiplayerDialog() {
        val dialog = NetPlayDialog(this)
        dialog.show()
    }

    private fun checkKeys() {
        lifecycleScope.launch {
            val keysPresent = withContext(Dispatchers.IO) {
                DirectoryInitialization.awaitReady()
                runCatching { NativeLibrary.areKeysPresent() }.getOrDefault(true)
            }
            if (!keysPresent && !isFinishing && !isDestroyed && !supportFragmentManager.isStateSaved) {
                MessageDialogFragment.newInstance(
                    titleId = R.string.keys_missing,
                    descriptionId = R.string.keys_missing_description,
                    helpLinkId = R.string.keys_missing_help
                ).show(supportFragmentManager, MessageDialogFragment.TAG)
            }
        }
    }
    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        outState.putBoolean(CHECKED_DECRYPTION, checkedDecryption)
    }

    fun finishSetup(navController: NavController) {
        navController.navigate(R.id.action_firstTimeSetupFragment_to_gamesFragment)
    }

    private fun setUpNavigation(navController: NavController) {
        val firstTimeSetup = PreferenceManager.getDefaultSharedPreferences(applicationContext)
            .getBoolean(Settings.PREF_FIRST_APP_LAUNCH, true)

        if (firstTimeSetup && !homeViewModel.navigatedToSetup) {
            navController.navigate(R.id.firstTimeSetupFragment)
            homeViewModel.navigatedToSetup = true
        }
    }

    private fun showStatusBarShade(visible: Boolean) {
        if (FullscreenHelper.isFullscreenEnabled(applicationContext)) {
            binding.statusBarShade.visibility = View.GONE
            return
        }
        binding.statusBarShade.animate().apply {
            if (visible) {
                binding.statusBarShade.setVisible(true)
                binding.statusBarShade.translationY = binding.statusBarShade.height.toFloat() * -2
                duration = 300
                translationY(0f)
                interpolator = PathInterpolator(0.05f, 0.7f, 0.1f, 1f)
            } else {
                duration = 300
                translationY(binding.statusBarShade.height.toFloat() * -2)
                interpolator = PathInterpolator(0.3f, 0f, 0.8f, 0.15f)
            }
        }.withEndAction {
            if (!visible) {
                binding.statusBarShade.setVisible(visible = false, gone = false)
            }
        }.start()
    }

    override fun onResume() {
        ThemeHelper.setCorrectTheme(this)
        super.onResume()
        applyFullscreenPreference()
        binding.root.post {
            if (org.yuzu.yuzu_emu.utils.GameFolderOperations.consumeGameFoldersChanged()) {
                gamesViewModel.syncFoldersFromNativeConfig()
                gamesViewModel.reloadGames(directoriesChanged = true)
            }
        }
        val isInitialResume = !hasPassedInitialResume
        hasPassedInitialResume = true
        if (!isInitialResume) {
            lifecycleScope.launch(Dispatchers.IO) {
                DirectoryInitialization.awaitReady()
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R &&
                    android.os.Environment.isExternalStorageManager()
                ) {
                    DirectoryInitialization.initializeSharedStorage()
                }
                YuzuApplication.driverInitDeferred.await()
                org.yuzu.yuzu_emu.features.settings.utils.SettingsFile.sanitizePoisonedConfigs(applicationContext)
                org.yuzu.yuzu_emu.utils.GpuDriverHelper.checkAndAutoUpgradeStormDriver(applicationContext)
            }
        }
        APKInstaller.resumePendingInstall(this)
        if (!isInitialResume) {
            val isFirstLaunch = PreferenceManager.getDefaultSharedPreferences(applicationContext)
                .getBoolean(Settings.PREF_FIRST_APP_LAUNCH, true)
            if (!isFirstLaunch) {
                StormUpdateManager.checkForUpdates(this, manual = false)
            }
        }
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) {
            applyFullscreenPreference()
        }
    }

    private fun setInsets() = ViewCompat.setOnApplyWindowInsetsListener(
        binding.root
    ) { _: View, windowInsets: WindowInsetsCompat ->
        val isFullscreen = FullscreenHelper.isFullscreenEnabled(applicationContext)
        if (isFullscreen) {
            binding.statusBarShade.visibility = View.GONE
            binding.navigationBarShade.visibility = View.GONE
        } else {
            val insets = windowInsets.getInsets(WindowInsetsCompat.Type.systemBars())
            val mlpStatusShade = binding.statusBarShade.layoutParams as MarginLayoutParams
            mlpStatusShade.height = insets.top
            binding.statusBarShade.layoutParams = mlpStatusShade

            val mlpNavShade = binding.navigationBarShade.layoutParams as MarginLayoutParams
            mlpNavShade.height = insets.bottom
            binding.navigationBarShade.layoutParams = mlpNavShade
        }

        windowInsets
    }

    private fun applyFullscreenPreference() {
        val isFullscreen = FullscreenHelper.isFullscreenEnabled(this)
        FullscreenHelper.applyToActivity(this)
        if (isFullscreen) {
            binding.statusBarShade.visibility = View.GONE
            binding.navigationBarShade.visibility = View.GONE
        }
    }

    override fun setTheme(resId: Int) {
        super.setTheme(resId)
        themeId = resId
    }

    override fun onDestroy() {
        EmulationActivity.stopForegroundService(this)
        super.onDestroy()
    }

    val getGamesDirectory =
        registerForActivityResult(ActivityResultContracts.OpenDocumentTree()) { result ->
            if (result != null) {
                processGamesDir(result)
            }
        }

    val getExternalContentDirectory =
        registerForActivityResult(ActivityResultContracts.OpenDocumentTree()) { result ->
            if (result != null) {
                processExternalContentDir(result)
            }
        }

    fun processGamesDir(result: Uri, calledFromGameFragment: Boolean = false) {
        if (result.scheme == "content") {
            try {
                contentResolver.takePersistableUriPermission(
                    result,
                    Intent.FLAG_GRANT_READ_URI_PERMISSION
                )
            } catch (e: Exception) {
                android.util.Log.e("STORM_SWITCH", "takePersistableUriPermission error: ${e.message}")
            }
        }

        val uriString = result.toString()
        val normNew = org.yuzu.yuzu_emu.utils.PathUtil.getPathFromUri(result)?.trimEnd('/') ?: uriString.trimEnd('/')
        val folder = gamesViewModel.folders.value.firstOrNull {
            val normExisting = org.yuzu.yuzu_emu.utils.PathUtil.getPathFromUri(Uri.parse(it.uriString))?.trimEnd('/') ?: it.uriString.trimEnd('/')
            it.uriString == uriString || normExisting == normNew
        }
        if (folder != null) {
            Toast.makeText(
                applicationContext,
                R.string.folder_already_added,
                Toast.LENGTH_SHORT
            ).show()
            return
        }

        AddGameFolderDialogFragment.newInstance(uriString, calledFromGameFragment)
            .show(supportFragmentManager, AddGameFolderDialogFragment.TAG)
    }

    fun processMultipleGamesDirs(
        results: List<Uri>,
        deepScan: Boolean = true,
        calledFromGameFragment: Boolean = false
    ) {
        if (results.isEmpty()) return
        val newGameDirs = mutableListOf<org.yuzu.yuzu_emu.model.GameDir>()
        val existingNorms = gamesViewModel.folders.value.map {
            (org.yuzu.yuzu_emu.utils.PathUtil.getPathFromUri(Uri.parse(it.uriString))?.trimEnd('/') ?: it.uriString.trimEnd('/'))
        }.toMutableSet()

        for (result in results) {
            if (result.scheme == "content") {
                try {
                    contentResolver.takePersistableUriPermission(
                        result,
                        Intent.FLAG_GRANT_READ_URI_PERMISSION
                    )
                } catch (e: Exception) {
                    android.util.Log.e("STORM_SWITCH", "takePersistableUriPermission error: ${e.message}")
                }
            }
            val uriString = result.toString()
            val normNew = org.yuzu.yuzu_emu.utils.PathUtil.getPathFromUri(result)?.trimEnd('/') ?: uriString.trimEnd('/')
            if (existingNorms.add(normNew)) {
                newGameDirs.add(org.yuzu.yuzu_emu.model.GameDir(uriString, deepScan))
            }
        }

        if (newGameDirs.isEmpty()) {
            Toast.makeText(
                applicationContext,
                R.string.folder_already_added,
                Toast.LENGTH_SHORT
            ).show()
            return
        }

        val job = gamesViewModel.addFoldersBatch(newGameDirs, calledFromGameFragment)
        job.invokeOnCompletion {
            runOnUiThread {
                try {
                    homeViewModel.setGamesDirSelected(true)
                } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[MainActivity] ${err.message ?: "error"}") }
                Toast.makeText(
                    applicationContext,
                    getString(R.string.storm_folder_picker_added_count, newGameDirs.size),
                    Toast.LENGTH_SHORT
                ).show()
            }
        }
    }

    fun processExternalContentDir(result: Uri) {
        if (result.scheme == "content") {
            try {
                contentResolver.takePersistableUriPermission(
                    result,
                    Intent.FLAG_GRANT_READ_URI_PERMISSION
                )
            } catch (e: Exception) {
                android.util.Log.e("STORM_SWITCH", "processExternalContentDir takePermission error: ${e.message}")
            }
        }

        val uriString = result.toString()
        val folder = gamesViewModel.folders.value.firstOrNull {
            it.uriString == uriString && it.type == org.yuzu.yuzu_emu.model.DirectoryType.EXTERNAL_CONTENT
        }
        if (folder != null) {
            Toast.makeText(
                applicationContext,
                R.string.folder_already_added,
                Toast.LENGTH_SHORT
            ).show()
            return
        }

        val externalContentDir = org.yuzu.yuzu_emu.model.GameDir(uriString, false, org.yuzu.yuzu_emu.model.DirectoryType.EXTERNAL_CONTENT)
        gamesViewModel.addFolder(externalContentDir, savedFromGameFragment = false)
    }

    val getProdKey = registerForActivityResult(ActivityResultContracts.OpenDocument()) { result ->
        if (result != null) {
            processKey(result, "keys")
        }
    }

    val getAmiiboKey = registerForActivityResult(ActivityResultContracts.OpenDocument()) { result ->
        if (result != null) {
            processKey(result, "bin")
        }
    }

    fun processKey(result: Uri, extension: String = "keys") {
        InstallableActions.processKey(
            activity = this,
            fragmentManager = supportFragmentManager,
            gamesViewModel = gamesViewModel,
            result = result,
            extension = extension
        )
    }

    fun processKeysFolder(result: Uri) {
        InstallableActions.processKeysFolder(
            activity = this,
            fragmentManager = supportFragmentManager,
            gamesViewModel = gamesViewModel,
            treeUri = result
        )
    }

    val getFirmware = registerForActivityResult(ActivityResultContracts.OpenDocument()) { result ->
        if (result != null) {
            processFirmware(result)
        }
    }

    fun processFirmware(result: Uri, onComplete: (() -> Unit)? = null) {
        InstallableActions.processFirmware(
            activity = this,
            fragmentManager = supportFragmentManager,
            homeViewModel = homeViewModel,
            result = result,
            onComplete = onComplete
        )
    }

    fun processFirmwareFolder(result: Uri, onComplete: (() -> Unit)? = null) {
        InstallableActions.processFirmwareFolder(
            activity = this,
            fragmentManager = supportFragmentManager,
            homeViewModel = homeViewModel,
            treeUri = result,
            onComplete = onComplete
        )
    }

    fun uninstallFirmware() {
        InstallableActions.uninstallFirmware(
            activity = this,
            fragmentManager = supportFragmentManager,
            homeViewModel = homeViewModel
        )
    }

    private fun installContent(documents: List<Uri>) {
        InstallableActions.installContent(
            activity = this,
            fragmentManager = supportFragmentManager,
            addonViewModel = addonViewModel,
            documents = documents
        )
    }

    val exportUserData = registerForActivityResult(
        ActivityResultContracts.CreateDocument("application/zip")
    ) { result ->
        if (result == null) {
            return@registerForActivityResult
        }
        InstallableActions.exportUserData(
            activity = this,
            fragmentManager = supportFragmentManager,
            result = result
        )
    }

    val importUserData =
        registerForActivityResult(ActivityResultContracts.OpenDocument()) { result ->
            if (result == null) {
                return@registerForActivityResult
            }
            InstallableActions.importUserData(
                activity = this,
                fragmentManager = supportFragmentManager,
                gamesViewModel = gamesViewModel,
                driverViewModel = driverViewModel,
                result = result
            )
        }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (event.keyCode == KeyEvent.KEYCODE_ESCAPE && event.action == KeyEvent.ACTION_UP) {
            val fragments = supportFragmentManager.fragments
            for (fragment in fragments.reversed()) {
                if (fragment is androidx.fragment.app.DialogFragment && fragment.dialog?.isShowing == true) {
                    fragment.dismiss()
                    return true
                }
                val childFragments = fragment.childFragmentManager.fragments
                for (child in childFragments.reversed()) {
                    if (child is androidx.fragment.app.DialogFragment && child.dialog?.isShowing == true) {
                        child.dismiss()
                        return true
                    }
                }
            }
            onBackPressedDispatcher.onBackPressed()
            return true
        }
        return super.dispatchKeyEvent(event)
    }
}
