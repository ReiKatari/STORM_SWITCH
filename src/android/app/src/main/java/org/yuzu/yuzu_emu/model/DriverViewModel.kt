// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.model

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting
import org.yuzu.yuzu_emu.features.settings.model.StringSetting
import org.yuzu.yuzu_emu.features.settings.utils.SettingsFile
import org.yuzu.yuzu_emu.model.Driver.Companion.toDriver
import org.yuzu.yuzu_emu.utils.GpuDriverHelper
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.utils.GpuDriverMetadata
import org.yuzu.yuzu_emu.utils.NativeConfig
import android.widget.Toast
import org.yuzu.yuzu_emu.utils.DirectoryInitialization
import org.yuzu.yuzu_emu.utils.Log
import java.io.File

class DriverViewModel : ViewModel() {
    private val _areDriversLoading = MutableStateFlow(false)
    private val _isDriverReady = MutableStateFlow(true)
    private val _isDeletingDrivers = MutableStateFlow(false)


    val isInteractionAllowed: StateFlow<Boolean> =
        combine(
            _areDriversLoading,
            _isDriverReady,
            _isDeletingDrivers
        ) { loading, ready, deleting ->
            !loading && ready && !deleting
        }.stateIn(viewModelScope, SharingStarted.Eagerly, initialValue = true)

    private val driverDataLock = Any()
    @Volatile
    var driverData = mutableListOf<Pair<String, GpuDriverMetadata>>()

    @Volatile
    var installedZipNames: Set<String> = emptySet()
        private set

    @Volatile
    private var installedByFileName: Map<String, Pair<String, GpuDriverMetadata>> = emptyMap()

    @Volatile
    var activeCustomMetadata: GpuDriverMetadata = GpuDriverMetadata()
        private set

    private val _driverList = MutableStateFlow(emptyList<Driver>())
    val driverList: StateFlow<List<Driver>> get() = _driverList

    // Used for showing which driver is currently installed within the driver manager card
    private val _selectedDriverTitle = MutableStateFlow("")
    val selectedDriverTitle: StateFlow<String> get() = _selectedDriverTitle

    private val _selectedDriverVersion = MutableStateFlow("")
    val selectedDriverVersion: StateFlow<String> get() = _selectedDriverVersion

    private val _showClearButton = MutableStateFlow(false)
    val showClearButton = _showClearButton.asStateFlow()

    private val driversToDelete = mutableListOf<String>()

    private var previousDriverPath: String = ""
    private var activeGame: Game? = null

    private val _shouldShowDriverShaderDialog = MutableStateFlow(false)
    val shouldShowDriverShaderDialog: StateFlow<Boolean> get() = _shouldShowDriverShaderDialog

    init {
        _areDriversLoading.value = true
        viewModelScope.launch(Dispatchers.IO) {
            try {
                DirectoryInitialization.awaitReady()
                GpuDriverHelper.checkAndAutoUpgradeStormDriver()
                val loaded = GpuDriverHelper.getDrivers()
                synchronized(driverDataLock) {
                    driverData = loaded
                    rebuildInstalledIndexLocked(loaded)
                }
                refreshActiveCustomMetadataFromDisk()
                updateDriverList()
                updateDriverNameForGame(null)
                previousDriverPath = StringSetting.DRIVER_PATH.getString()
            } finally {
                _areDriversLoading.value = false
            }
        }
    }

    private fun rebuildInstalledIndexLocked(entries: List<Pair<String, GpuDriverMetadata>>) {
        val byName = HashMap<String, Pair<String, GpuDriverMetadata>>(entries.size)
        val names = HashSet<String>(entries.size)
        for (entry in entries) {
            val fname = File(entry.first).name.lowercase()
            if (fname.isNotEmpty()) {
                byName[fname] = entry
                names.add(fname)
            }
        }
        installedByFileName = byName
        installedZipNames = names
    }

    private fun refreshActiveCustomMetadataFromDisk() {
        val currentDriverPath = StringSetting.DRIVER_PATH.getString()
        if (currentDriverPath.isEmpty()) {
            activeCustomMetadata = GpuDriverMetadata()
            return
        }
        val currentFileName = File(currentDriverPath).name.lowercase()
        val cached = installedByFileName[currentFileName]?.second
        if (cached != null) {
            activeCustomMetadata = cached
            return
        }
        val file = File(currentDriverPath)
        activeCustomMetadata = if (file.exists()) {
            GpuDriverHelper.getMetadataFromZip(file)
        } else {
            GpuDriverMetadata()
        }
    }

    fun findInstalledDriverForArtifact(artifactName: String): Pair<String, GpuDriverMetadata>? {
        val lower = artifactName.lowercase()
        installedByFileName[lower]?.let { return it }
        val snapshot = synchronized(driverDataLock) { driverData.toList() }
        return snapshot.firstOrNull { entry ->
            File(entry.first).name.equals(artifactName, ignoreCase = true) ||
                (!entry.second.name.isNullOrEmpty() &&
                    artifactName.contains(entry.second.name!!, ignoreCase = true) &&
                    !entry.second.version.isNullOrEmpty() &&
                    artifactName.contains(entry.second.version!!, ignoreCase = true))
        }
    }

    fun reloadDriverData() {
        _areDriversLoading.value = true
        try {
            val loaded = GpuDriverHelper.getDrivers()
                .filterNot { driversToDelete.contains(it.first) }
                .toMutableList()
            synchronized(driverDataLock) {
                driverData = loaded
                rebuildInstalledIndexLocked(loaded)
            }
            refreshActiveCustomMetadataFromDisk()
            updateDriverList()
        } finally {
            _areDriversLoading.value = false
        }
    }

    fun reloadDriverDataAsync(onComplete: (() -> Unit)? = null) {
        viewModelScope.launch(Dispatchers.IO) {
            reloadDriverData()
            if (onComplete != null) {
                withContext(Dispatchers.Main) {
                    onComplete()
                }
            }
        }
    }

    fun updateDriverList() {
        val currentDriverPath = StringSetting.DRIVER_PATH.getString()
        val snapshot = synchronized(driverDataLock) { driverData.toList() }
        val selectedDriver = if (currentDriverPath.isEmpty()) {
            GpuDriverMetadata()
        } else {
            val currentName = File(currentDriverPath).name
            snapshot.firstOrNull {
                it.first.equals(currentDriverPath, ignoreCase = true) ||
                    File(it.first).name.equals(currentName, ignoreCase = true)
            }?.second ?: activeCustomMetadata
        }
        activeCustomMetadata = selectedDriver

        val systemDriverName = try {
            NativeLibrary.getSystemDriverName()
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[DriverViewModel] ${err.message ?: "error"}")
            ""
        }
        val systemDriverTitle = YuzuApplication.appContext.getString(R.string.system_gpu_driver)

        val isSystemSelected = currentDriverPath.isEmpty() ||
            (selectedDriver.name == null && !File(currentDriverPath).exists())

        val newDriverList = mutableListOf(
            Driver(
                selected = isSystemSelected,
                title = systemDriverTitle,
                version = NativeLibrary.getVulkanDriverVersion().takeIf { !it.isNullOrEmpty() } ?: systemDriverTitle,
                description = systemDriverName
            )
        )
        snapshot.forEach {
            val isSelected = !isSystemSelected && (
                it.first.equals(currentDriverPath, ignoreCase = true) ||
                File(it.first).name.equals(File(currentDriverPath).name, ignoreCase = true) ||
                (it.second.name != null && it.second.name == selectedDriver.name && it.second.version == selectedDriver.version)
            )
            newDriverList.add(it.second.toDriver(isSelected))
        }

        if (!isSystemSelected && newDriverList.none { it.selected }) {
            val matchedIndex = snapshot.indexOfFirst {
                File(it.first).name.equals(File(currentDriverPath).name, ignoreCase = true)
            }
            if (matchedIndex != -1) {
                newDriverList[matchedIndex + 1].selected = true
            } else if (newDriverList.isNotEmpty()) {
                newDriverList[0].selected = true
            }
        }

        _driverList.value = newDriverList
        previousDriverPath = StringSetting.DRIVER_PATH.getString()
    }

    fun onOpenDriverManager(game: Game?) {
        activeGame = game
        if (game != null) {
            NativeConfig.unloadPerGameConfig()
            org.yuzu.yuzu_emu.model.GameFixDatabase.prepareForUserCustomEdit(game)
            SettingsFile.loadCustomConfig(game)
        }
        updateDriverList()
    }

    fun showClearButton(value: Boolean) {
        _showClearButton.value = value
    }

    fun onDriverSelected(
        position: Int,
        skipShaderWipe: Boolean = false,
        skipInstall: Boolean = false
    ) {
        val safePosition = if (position in 0..driverData.size) position else 0
        val newDriverPath = if (safePosition == 0) {
            ""
        } else {
            driverData[safePosition - 1].first
        }

        if (!skipShaderWipe && newDriverPath != previousDriverPath) {
            if (activeGame != null) {
                wipeGameShaders(activeGame!!)
            } else {
                wipeAllShaders()
            }

            if (!BooleanSetting.DONT_SHOW_DRIVER_SHADER_WARNING.getBoolean(needsGlobal = true)) {
                _shouldShowDriverShaderDialog.value = true
            }
        }

        if (activeGame != null) {
            StringSetting.DRIVER_PATH.global = false
        }
        if (safePosition == 0) {
            StringSetting.DRIVER_PATH.setString("")
            activeCustomMetadata = GpuDriverMetadata()
            if (!skipInstall && activeGame == null) {
                GpuDriverHelper.installDefaultDriver()
            }
        } else {
            val selectedEntry = synchronized(driverDataLock) { driverData.getOrNull(safePosition - 1) }
            if (selectedEntry != null) {
                val driverFile = File(selectedEntry.first)
                StringSetting.DRIVER_PATH.setString(driverFile.path)
                activeCustomMetadata = selectedEntry.second
                if (!skipInstall && activeGame == null && driverFile.exists()) {
                    GpuDriverHelper.installCustomDriver(driverFile)
                }
            }
        }
        if (activeGame == null) {
            NativeConfig.saveGlobalConfig()
        } else {
            NativeConfig.savePerGameConfig()
            GameFixDatabase.markConfigAsUserCustom(activeGame!!)
            GpuDriverHelper.savePerGameDriver(activeGame!!, newDriverPath)
        }
        previousDriverPath = newDriverPath
        updateName()
    }

    fun onDriverShaderDialogDismissed(dontShowAgain: Boolean) {
        if (dontShowAgain) {
            BooleanSetting.DONT_SHOW_DRIVER_SHADER_WARNING.setBoolean(true)
            NativeConfig.saveGlobalConfig()
        }
        _shouldShowDriverShaderDialog.value = false
    }

    fun wipeGameShaders(game: Game) {
        viewModelScope.launch {
            withContext(Dispatchers.IO) {
                deleteGameShadersInternal(game)
            }
        }
    }

    fun wipeAllShaders() {
        viewModelScope.launch {
            withContext(Dispatchers.IO) {
                deleteAllShadersInternal()
            }
        }
    }

    private fun deleteGameShadersInternal(game: Game) {
        val targets = mutableListOf<File>()
        val userDir = DirectoryInitialization.userDirectory
        val names = listOf(
            game.settingsName.lowercase(),
            game.settingsName.uppercase(),
            game.settingsName,
            game.programIdHex.lowercase(),
            game.programIdHex.uppercase()
        ).distinct()

        if (userDir != null) {
            for (name in names) {
                targets.add(File(userDir, "cache/shader/$name"))
                targets.add(File(userDir, "shader/$name"))
            }
        }

        val extFiles = YuzuApplication.appContext.getExternalFilesDir(null)
        if (extFiles != null) {
            for (name in names) {
                targets.add(File(extFiles, "shader/$name"))
                targets.add(File(extFiles, "cache/shader/$name"))
            }
        }

        val cacheDir = YuzuApplication.appContext.cacheDir
        if (cacheDir != null) {
            for (name in names) {
                targets.add(File(cacheDir, "shader/$name"))
            }
            targets.add(File(cacheDir, "vulkan_pipelines.bin"))
            targets.add(File(cacheDir, "vulkan_static_pipelines.bin"))
            targets.add(File(cacheDir, "mesa_shader_cache"))
        }
        val filesDir = YuzuApplication.appContext.filesDir
        if (filesDir != null) {
            targets.add(File(filesDir, "vulkan_static_pipelines.bin"))
            targets.add(File(filesDir, "mesa_shader_cache"))
            targets.add(File(filesDir, "gpu/vk_file_redirect/mesa_shader_cache"))
        }

        for (target in targets) {
            try {
                if (target.exists()) {
                    if (target.isDirectory) {
                        target.deleteRecursively()
                    } else {
                        target.delete()
                    }
                    Log.info("[DriverViewModel] Deleted shader cache target: ${target.absolutePath}")
                }
            } catch (e: Exception) {
                Log.error("[DriverViewModel] Failed to delete shader cache target ${target.absolutePath}: ${e.message}")
            }
        }
    }

    private fun deleteAllShadersInternal() {
        GpuDriverHelper.clearShaderAndPipelineCaches(YuzuApplication.appContext)
    }

    val isPerGame: Boolean
        get() = activeGame != null || NativeConfig.isPerGameConfigLoaded()

    fun onDriverRemoved(removedPosition: Int, selectedPosition: Int) {
        if (isPerGame) {
            // Per-game settings must NEVER delete driver packages from storage or global settings.
            // Reset this game's driver override to use the global driver instead.
            val targetGame = activeGame
            if (targetGame != null) {
                if (!NativeConfig.isPerGameConfigLoaded()) {
                    SettingsFile.loadCustomConfig(targetGame)
                }
                StringSetting.DRIVER_PATH.global = true
                NativeConfig.savePerGameConfig()
                GameFixDatabase.markConfigAsUserCustom(targetGame)
                GpuDriverHelper.resetPerGameDriverToGlobal(targetGame)
                wipeGameShaders(targetGame)
            } else {
                StringSetting.DRIVER_PATH.global = true
            }
            updateDriverList()
            updateName()
            showClearButton(false)
            return
        }

        val driverIndex = removedPosition - 1
        if (driverIndex !in driverData.indices) {
            updateDriverList()
            return
        }

        val pathToDelete = driverData[driverIndex].first
        deleteDriver(pathToDelete)
    }

    fun deleteDriver(driverPath: String) {
        viewModelScope.launch(Dispatchers.IO) {
            val file = File(driverPath)
            if (file.exists()) {
                file.delete()
            }
            driversToDelete.remove(driverPath)

            val currentSelectedPath = StringSetting.DRIVER_PATH.getString()
            val isCurrentSelected = currentSelectedPath.equals(driverPath, ignoreCase = true) ||
                (file.name.isNotEmpty() && File(currentSelectedPath).name.equals(file.name, ignoreCase = true))

            reloadDriverData()

            if (isCurrentSelected) {
                val fallbackDriverPath = synchronized(driverDataLock) { driverData.firstOrNull()?.first ?: "" }
                StringSetting.DRIVER_PATH.setString(fallbackDriverPath)
                if (activeGame == null) {
                    if (fallbackDriverPath.isNotEmpty() && File(fallbackDriverPath).exists()) {
                        GpuDriverHelper.installCustomDriver(File(fallbackDriverPath))
                    } else {
                        GpuDriverHelper.installDefaultDriver()
                    }
                    NativeConfig.saveGlobalConfig()
                } else {
                    NativeConfig.savePerGameConfig()
                }
                wipeAllShaders()
            }

            refreshActiveCustomMetadataFromDisk()
            updateDriverList()
            updateName()

            withContext(Dispatchers.Main) {
                Toast.makeText(
                    YuzuApplication.appContext,
                    R.string.driver_deleted,
                    Toast.LENGTH_SHORT
                ).show()
            }
        }
    }

    fun addDriverOnly(driver: Pair<String, GpuDriverMetadata>) {
        if (driversToDelete.contains(driver.first)) {
            driversToDelete.remove(driver.first)
        }

        synchronized(driverDataLock) {
            val existingDriverIndex = driverData.indexOfFirst {
                it.first == driver.first || it.second == driver.second
            }
            if (existingDriverIndex == -1) {
                driverData.add(driver)
            }
            rebuildInstalledIndexLocked(driverData)
        }
    }

    fun onDriverAdded(driver: Pair<String, GpuDriverMetadata>) {
        addDriverOnly(driver)
        val existingDriverIndex = driverData.indexOfFirst {
            it.first == driver.first || it.second == driver.second
        }
        if (existingDriverIndex != -1) {
            onDriverSelected(existingDriverIndex + 1)
        }
    }

    fun onCloseDriverManager(game: Game?) {
        _isDeletingDrivers.value = true
        try {
            updateDriverNameForGame(game)
            if (game == null) {
                NativeConfig.saveGlobalConfig()
                val globalDriverPath = StringSetting.DRIVER_PATH.getString(needsGlobal = true)
                val globalDriverFile = File(globalDriverPath)
                if (globalDriverPath.isEmpty() || !globalDriverFile.exists()) {
                    GpuDriverHelper.installDefaultDriver()
                } else {
                    val installedMeta = GpuDriverHelper.installedCustomDriverData
                    val targetMeta = GpuDriverHelper.getMetadataFromZip(globalDriverFile)
                    if (installedMeta != targetMeta) {
                        GpuDriverHelper.installCustomDriver(globalDriverFile)
                    }
                }

                // Drivers are physically deleted from storage ONLY from global settings
                driversToDelete.forEach {
                    val driver = File(it)
                    if (driver.exists()) {
                        driver.delete()
                    }
                }
            } else {
                NativeConfig.savePerGameConfig()
                GameFixDatabase.markConfigAsUserCustom(game)
                NativeConfig.unloadPerGameConfig()
                NativeConfig.reloadGlobalConfig()
            }

            driversToDelete.clear()
        } finally {
            activeGame = null
            _isDeletingDrivers.value = false
        }
    }

    // It is the Emulation Fragment's responsibility to load per-game settings so that this function
    fun onLaunchGame(game: Game? = null) {
        _isDriverReady.value = false

        viewModelScope.launch {
            withContext(Dispatchers.IO) {
                try {
                    YuzuApplication.driverInitDeferred.await()
                } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[DriverViewModel] ${err.message ?: "error"}") }
                if (game != null) {
                    GpuDriverHelper.activeGameProgramId = game.programIdHex
                    GpuDriverHelper.activeGameTitle = game.title
                    try {
                        GpuDriverHelper.applyPerGameDriverConfig(game.programIdHex, game.title)
                    } catch (e: Exception) {
                        Log.warning("[DriverViewModel] Per-game applyPerGameDriverConfig failed: ${e.message}")
                    }
                }
                var selectedDriverPath = ""
                var isCustomDriverForGame = false

                if (game != null) {
                    val customFile = SettingsFile.getCustomSettingsFile(game)
                    if (customFile.exists() && customFile.length() > 0) {
                        try {
                            var inGpuDriver = false
                            var useGlobal = true
                            var pathInIni: String? = null
                            for (line in customFile.readLines()) {
                                val trimmed = line.trim()
                                if (trimmed.isEmpty() || trimmed.startsWith("#") || trimmed.startsWith(";")) {
                                    continue
                                }
                                if (trimmed.startsWith("[") && trimmed.endsWith("]")) {
                                    inGpuDriver = trimmed.equals("[GpuDriver]", ignoreCase = true)
                                    continue
                                }
                                if (inGpuDriver && trimmed.contains("=")) {
                                    val key = trimmed.substringBefore("=").trim()
                                    val value = trimmed.substringAfter("=").trim().removeSurrounding("\"", "\"")
                                    if (key.equals("driver_path\\use_global", ignoreCase = true)) {
                                        useGlobal = value.equals("true", ignoreCase = true)
                                    } else if (key.equals("driver_path", ignoreCase = true)) {
                                        pathInIni = value
                                    }
                                }
                            }
                            if (!useGlobal) {
                                selectedDriverPath = pathInIni ?: ""
                                isCustomDriverForGame = true
                            }
                        } catch (e: Exception) {
                            Log.error("[DriverViewModel] Error reading custom driver from INI for ${game.title}: ${e.message}")
                        }
                    }
                }

                if (!isCustomDriverForGame) {
                    GpuDriverHelper.ensureStormDriverReadyForLaunch()
                    selectedDriverPath = StringSetting.DRIVER_PATH.getString(needsGlobal = true)
                    if (selectedDriverPath.isNotEmpty() && !File(selectedDriverPath).exists()) {
                        val fallback = GpuDriverHelper.getDrivers().firstOrNull()?.first
                        if (!fallback.isNullOrEmpty()) {
                            selectedDriverPath = fallback
                            StringSetting.DRIVER_PATH.setString(fallback)
                        }
                    }
                }

                var selectedDriverFile = File(selectedDriverPath)
                var selectedDriverMetadata = if (selectedDriverPath.isNotEmpty() && selectedDriverFile.exists()) {
                    GpuDriverHelper.getMetadataFromZip(selectedDriverFile)
                } else {
                    GpuDriverMetadata()
                }
                if (selectedDriverMetadata.name != null &&
                    GpuDriverHelper.isAdreno8xx() &&
                    !GpuDriverHelper.isDriverCompatibleWithAdreno8xx(selectedDriverMetadata)) {
                    val compatibleDriver = GpuDriverHelper.getDrivers().firstOrNull {
                        GpuDriverHelper.isDriverCompatibleWithAdreno8xx(it.second)
                    }
                    if (compatibleDriver != null) {
                        Log.warning("[DriverViewModel] Auto-switching incompatible driver '${selectedDriverMetadata.name}' on Adreno 8xx to '${compatibleDriver.second.name}'")
                        selectedDriverPath = compatibleDriver.first
                        selectedDriverFile = File(selectedDriverPath)
                        selectedDriverMetadata = compatibleDriver.second
                    } else {
                        Log.warning("[DriverViewModel] Auto-reverting incompatible driver '${selectedDriverMetadata.name}' on Adreno 8xx to System GPU Driver")
                        selectedDriverPath = ""
                        selectedDriverFile = File("")
                        selectedDriverMetadata = GpuDriverMetadata()
                        if (isCustomDriverForGame && game != null) {
                            isCustomDriverForGame = false
                            GpuDriverHelper.resetPerGameDriverToGlobal(game)
                            deleteGameShadersInternal(game)
                        } else {
                            StringSetting.DRIVER_PATH.global = true
                            StringSetting.DRIVER_PATH.setString("")
                            NativeConfig.saveGlobalConfig()
                            if (game != null) {
                                deleteGameShadersInternal(game)
                            }
                        }
                    }
                }
                val installedMetadata = GpuDriverHelper.installedCustomDriverData

                Log.info(
                    "[DriverViewModel] onLaunchGame for '${game?.title}': selected='$selectedDriverPath' (${selectedDriverMetadata.name}), installed='${installedMetadata.name}', isPerGameOverride=$isCustomDriverForGame"
                )

                // Sync StringSetting with selected driver if per-game
                if (game != null && isCustomDriverForGame) {
                    StringSetting.DRIVER_PATH.global = false
                    StringSetting.DRIVER_PATH.setString(selectedDriverPath)
                }

                if (selectedDriverPath.isEmpty() || selectedDriverMetadata.name == null) {
                    if (installedMetadata.name != null) {
                        Log.info("[DriverViewModel] Reverting to default system driver for '${game?.title}'")
                        GpuDriverHelper.installDefaultDriver()
                    } else {
                        GpuDriverHelper.initializeDriverParameters()
                    }
                } else if (selectedDriverFile.exists()) {
                    val libName = installedMetadata.libraryName
                    val libFile = if (!libName.isNullOrEmpty()) File(GpuDriverHelper.driverInstallationPath, libName) else null
                    if (installedMetadata != selectedDriverMetadata || libFile == null || !libFile.exists()) {
                        Log.info("[DriverViewModel] Installing custom driver: ${selectedDriverFile.name} for '${game?.title}'")
                        GpuDriverHelper.installCustomDriver(selectedDriverFile)
                    } else {
                        Log.info("[DriverViewModel] Driver already active: ${installedMetadata.name} for '${game?.title}'")
                        GpuDriverHelper.initializeDriverParameters()
                    }
                } else {
                    Log.info("[DriverViewModel] Selected driver file missing ($selectedDriverPath), falling back to default")
                    GpuDriverHelper.installDefaultDriver()
                }

                // Crucial: ALWAYS apply per-game driver config (00-storm.conf / drirc) AFTER the driver is unzipped and parameters initialized!
                if (game != null) {
                    GpuDriverHelper.applyPerGameDriverConfig(game.programIdHex, game.title)
                }

                // Re-sanitize active settings after final driver selection (Turnip vs System driver)
                org.yuzu.yuzu_emu.utils.StormHardwareCalibrator.sanitizeSettingsForHardware()

                setDriverReady()
            }
        }
    }

    fun updateDriverNameForGame(game: Game?) {
        if (!GpuDriverHelper.supportsCustomDriverLoading()) {
            return
        }

        try {
            if (game != null) {
                val (useGlobal, customDriverPath) = GpuDriverHelper.getPerGameDriver(game)
                if (!useGlobal && !customDriverPath.isNullOrEmpty()) {
                    val driverFile = File(customDriverPath)
                    val metadata = if (driverFile.exists()) {
                        GpuDriverHelper.getMetadataFromZip(driverFile)
                    } else {
                        GpuDriverMetadata()
                    }
                    applyDriverMetadataToTitle(metadata)
                    return
                } else if (!useGlobal && customDriverPath.isNullOrEmpty()) {
                    // System driver explicitly selected for this game
                    val systemDriverTitle = YuzuApplication.appContext.getString(R.string.system_gpu_driver)
                    val systemDriverVersion = NativeLibrary.getVulkanDriverVersion().takeIf { !it.isNullOrEmpty() } ?: systemDriverTitle
                    _selectedDriverTitle.value = systemDriverTitle
                    _selectedDriverVersion.value = systemDriverVersion
                    return
                }
            }

            if (game == null || NativeConfig.isPerGameConfigLoaded()) {
                updateName()
            } else {
                SettingsFile.loadCustomConfig(game)
                updateName()
                NativeConfig.unloadPerGameConfig()
                NativeConfig.reloadGlobalConfig()
            }
        } catch (e: Exception) {
            org.yuzu.yuzu_emu.utils.Log.error("[DriverViewModel] Error updating driver name: ${e.message}")
        }
    }

    private fun applyDriverMetadataToTitle(customDriver: GpuDriverMetadata) {
        val systemDriverTitle = YuzuApplication.appContext.getString(R.string.system_gpu_driver)
        val systemDriverVersion = NativeLibrary.getVulkanDriverVersion().takeIf { !it.isNullOrEmpty() } ?: systemDriverTitle

        val effectiveVer = customDriver.packageVersion?.takeIf { it.isNotBlank() }
            ?: customDriver.version?.takeIf { it.isNotBlank() } ?: ""
        val rawName = customDriver.name?.takeIf { it.isNotBlank() } ?: ""
        val baseName = if (rawName.contains("(") && rawName.contains(")")) {
            rawName.substringBefore("(").trim()
        } else {
            rawName.trim()
        }

        val mainVerNumber = effectiveVer.substringBefore("-").trim()
        val customDisplayTitle = when {
            baseName.isNotEmpty() && mainVerNumber.isNotEmpty() && baseName.contains(mainVerNumber) -> baseName
            baseName.isNotEmpty() && effectiveVer.isNotEmpty() && baseName.contains(effectiveVer) -> baseName
            baseName.isNotEmpty() && effectiveVer.isNotEmpty() && !baseName.endsWith(effectiveVer) -> "$baseName $effectiveVer"
            baseName.isNotEmpty() -> baseName
            effectiveVer.isNotEmpty() -> effectiveVer
            else -> null
        }

        _selectedDriverTitle.value = customDisplayTitle ?: systemDriverTitle
        _selectedDriverVersion.value = if (effectiveVer.isNotEmpty()) effectiveVer else systemDriverVersion
    }

    private fun updateName() {
        val currentDriverPath = StringSetting.DRIVER_PATH.getString()
        val customDriver = if (currentDriverPath.isEmpty()) {
            GpuDriverMetadata()
        } else {
            val currentName = File(currentDriverPath).name.lowercase()
            installedByFileName[currentName]?.second
                ?: activeCustomMetadata.takeIf { it.name != null }
                ?: if (File(currentDriverPath).exists()) {
                    GpuDriverHelper.getMetadataFromZip(File(currentDriverPath)).also {
                        activeCustomMetadata = it
                    }
                } else {
                    GpuDriverMetadata()
                }
        }

        applyDriverMetadataToTitle(customDriver)
    }

    private fun setDriverReady() {
        _isDriverReady.value = true
        updateName()
    }
}
