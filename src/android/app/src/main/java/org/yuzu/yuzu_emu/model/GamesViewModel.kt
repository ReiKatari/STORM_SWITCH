// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.model

import android.content.Intent
import android.net.Uri
import android.widget.Toast
import androidx.documentfile.provider.DocumentFile
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import androidx.preference.PreferenceManager
import java.io.File
import java.util.Locale
import kotlinx.coroutines.delay
import kotlinx.coroutines.Dispatchers
import org.yuzu.yuzu_emu.utils.DirectoryInitialization
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.asSharedFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlinx.serialization.json.Json
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.features.settings.model.Settings
import org.yuzu.yuzu_emu.utils.GameHelper
import org.yuzu.yuzu_emu.utils.NativeConfig
import java.util.concurrent.atomic.AtomicBoolean

class GamesViewModel : ViewModel() {
    val games: StateFlow<List<Game>> get() = _games
    private val _games = MutableStateFlow(emptyList<Game>())

    val scanDiagnostics: StateFlow<GameHelper.DirectoryScanDiagnostics> get() = _scanDiagnostics
    private val _scanDiagnostics = MutableStateFlow(GameHelper.DirectoryScanDiagnostics())

    val isReloading: StateFlow<Boolean> get() = _isReloading
    private val _isReloading = MutableStateFlow(false)

    val refreshFinished: SharedFlow<Unit> get() = _refreshFinished.asSharedFlow()
    private val _refreshFinished = MutableSharedFlow<Unit>(extraBufferCapacity = 4)

    private val pendingReload = AtomicBoolean(false)
    private val reloading = AtomicBoolean(false)

    val shouldSwapData: StateFlow<Boolean> get() = _shouldSwapData
    private val _shouldSwapData = MutableStateFlow(false)

    val shouldScrollToTop: StateFlow<Boolean> get() = _shouldScrollToTop
    private val _shouldScrollToTop = MutableStateFlow(false)

    val searchFocused: StateFlow<Boolean> get() = _searchFocused
    private val _searchFocused = MutableStateFlow(false)

    val shouldScrollAfterReload: StateFlow<Boolean> get() = _shouldScrollAfterReload
    private val _shouldScrollAfterReload = MutableStateFlow(false)

    private val _folders = MutableStateFlow(mutableListOf<GameDir>())
    val folders = _folders.asStateFlow()

    private val _filteredGames = MutableStateFlow<List<Game>>(emptyList())

    var lastScrollPosition: Int = 0

    init {
        // B-05: Load persistent game list from filesDir JSON off the main thread on Dispatchers.IO
        // before waiting for DirectoryInitialization, keeping startup fast and avoiding
        // main-thread SharedPreferences XML parsing.
        viewModelScope.launch(Dispatchers.IO) {
            try {
                val deserializedGames = GameHelper.loadCachedGamesFromDisk(YuzuApplication.appContext)
                if (deserializedGames.isNotEmpty()) {
                    if (GameHelper.cachedGameList.isEmpty()) {
                        GameHelper.cachedGameList.addAll(deserializedGames)
                    }
                    setGames(deserializedGames)
                }
            } catch (e: Exception) {
                org.yuzu.yuzu_emu.utils.Log.error("[GamesViewModel] Error pre-loading cached games: ${e.message}")
            }
            DirectoryInitialization.awaitReady()
            NativeLibrary.reloadKeys()
            getGameDirsAndExternalContent()
            reloadGames(directoriesChanged = false, firstStartup = false)
        }
    }

    fun setGames(games: List<Game>): Boolean {
        val deduplicated = GameHelper.deduplicateGames(games)
        val sortedList = deduplicated.sortedWith(
            compareBy(
                { it.title.lowercase(Locale.getDefault()) },
                { it.path }
            )
        )

        if (_games.value != sortedList) {
            _games.value = sortedList
            return true
        }
        return false
    }

    fun setShouldSwapData(shouldSwap: Boolean) {
        _shouldSwapData.value = shouldSwap
    }

    fun setShouldScrollToTop(shouldScroll: Boolean) {
        _shouldScrollToTop.value = shouldScroll
    }

    fun setShouldScrollAfterReload(shouldScroll: Boolean) {
        _shouldScrollAfterReload.value = shouldScroll
    }

    fun setSearchFocused(searchFocused: Boolean) {
        _searchFocused.value = searchFocused
    }

    fun setFilteredGames(games: List<Game>) {
        _filteredGames.value = games
    }

    fun reloadGames(directoriesChanged: Boolean, firstStartup: Boolean = false) {
        pendingReload.set(true)
        if (!reloading.compareAndSet(false, true)) {
            return
        }
        if (!firstStartup || _games.value.isEmpty()) {
            _isReloading.value = true
        }

        viewModelScope.launch {
            try {
                while (pendingReload.getAndSet(false)) {
                    withContext(Dispatchers.IO) {
                        DirectoryInitialization.awaitReady()
                        NativeLibrary.reloadKeys()
                        getGameDirsAndExternalContent()
                        val newGames = GameHelper.getGames()
                        _scanDiagnostics.value = GameHelper.lastScanDiagnostics
                        val changed = setGames(newGames)
                        if (changed) {
                            _shouldScrollAfterReload.value = true
                            setShouldSwapData(true)
                        }
                    }
                }
            } catch (e: Exception) {
                org.yuzu.yuzu_emu.utils.Log.error("[GamesViewModel] Error reloading games: ${e.message}")
            } finally {
                reloading.set(false)
                if (pendingReload.get()) {
                    reloadGames(true, false)
                } else {
                    _isReloading.value = false
                    _refreshFinished.tryEmit(Unit)
                }
            }
        }
    }

    fun addFolder(gameDir: GameDir, savedFromGameFragment: Boolean) =
        viewModelScope.launch {
            withContext(Dispatchers.IO) {
                when (gameDir.type) {
                    DirectoryType.GAME -> {
                        NativeConfig.addGameDir(gameDir)
                        val prefs = PreferenceManager.getDefaultSharedPreferences(YuzuApplication.appContext)
                        val currentBackup = prefs.getStringSet("game_directories_backup", emptySet())?.toMutableSet() ?: mutableSetOf()
                        currentBackup.add(gameDir.uriString)
                        prefs.edit().putStringSet("game_directories_backup", currentBackup).apply()
                        NativeConfig.saveGlobalConfig()
                        getGameDirsAndExternalContent(reloadList = true)
                    }
                    DirectoryType.EXTERNAL_CONTENT -> {
                        addExternalContentDir(gameDir.uriString)
                        NativeConfig.saveGlobalConfig()
                        getGameDirsAndExternalContent(true)
                    }
                }
            }

            if (savedFromGameFragment) {
                NativeConfig.saveGlobalConfig()
                Toast.makeText(
                    YuzuApplication.appContext,
                    R.string.add_directory_success,
                    Toast.LENGTH_SHORT
                ).show()
            }
        }

    fun addFoldersBatch(gameDirs: List<GameDir>, savedFromGameFragment: Boolean = false) =
        viewModelScope.launch {
            if (gameDirs.isEmpty()) return@launch
            withContext(Dispatchers.IO) {
                val prefs = PreferenceManager.getDefaultSharedPreferences(YuzuApplication.appContext)
                val currentBackup = prefs.getStringSet("game_directories_backup", emptySet())?.toMutableSet() ?: mutableSetOf()
                for (gameDir in gameDirs) {
                    when (gameDir.type) {
                        DirectoryType.GAME -> {
                            NativeConfig.addGameDir(gameDir)
                            currentBackup.add(gameDir.uriString)
                        }
                        DirectoryType.EXTERNAL_CONTENT -> {
                            addExternalContentDir(gameDir.uriString)
                        }
                    }
                }
                prefs.edit().putStringSet("game_directories_backup", currentBackup).apply()
                NativeConfig.saveGlobalConfig()
                getGameDirsAndExternalContent(reloadList = true)
            }
            if (savedFromGameFragment) {
                NativeConfig.saveGlobalConfig()
            }
        }

    fun removeFolder(gameDir: GameDir) =
        viewModelScope.launch {
            withContext(Dispatchers.IO) {
                try {
                    val uri = Uri.parse(gameDir.uriString)
                    YuzuApplication.appContext.contentResolver.releasePersistableUriPermission(
                        uri,
                        Intent.FLAG_GRANT_READ_URI_PERMISSION
                    )
                } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GamesViewModel] ${err.message ?: "error"}") }

                val prefs = PreferenceManager.getDefaultSharedPreferences(YuzuApplication.appContext)
                val targetUri = gameDir.uriString
                val targetDecoded = try { Uri.decode(targetUri) } catch (_: Exception) { targetUri }

                fun matchesTarget(testUri: String): Boolean {
                    if (testUri == targetUri) return true
                    if (testUri.trimEnd('/') == targetUri.trimEnd('/')) return true
                    val decoded = try { Uri.decode(testUri) } catch (_: Exception) { testUri }
                    return decoded == targetDecoded || decoded.trimEnd('/') == targetDecoded.trimEnd('/')
                }

                when (gameDir.type) {
                    DirectoryType.GAME -> {
                        val currentNativeDirs = NativeConfig.getGameDirs().toMutableList()
                        val remainingGameDirs = currentNativeDirs.filterNot { matchesTarget(it.uriString) }
                        NativeConfig.setGameDirs(remainingGameDirs.toTypedArray())
                        if (remainingGameDirs.isEmpty()) {
                            prefs.edit().remove("game_directories_backup").apply()
                            GameHelper.clearCachedGamesOnDisk(YuzuApplication.appContext)
                            _scanDiagnostics.value = GameHelper.DirectoryScanDiagnostics()
                            withContext(Dispatchers.Main) {
                                setGames(emptyList())
                            }
                        } else {
                            val dirSet = remainingGameDirs.map { it.uriString }.toSet()
                            prefs.edit().putStringSet("game_directories_backup", dirSet).apply()
                        }
                    }
                    DirectoryType.EXTERNAL_CONTENT -> {
                        removeExternalContentDir(gameDir.uriString)
                    }
                }
                NativeConfig.saveGlobalConfig()
                getGameDirsAndExternalContent(reloadList = true)
                org.yuzu.yuzu_emu.utils.GameFolderOperations.markGameFoldersChanged()
            }
        }

    fun updateGameDirs() =
        viewModelScope.launch {
            withContext(Dispatchers.IO) {
                val gameDirs = _folders.value.filter { it.type == DirectoryType.GAME }
                NativeConfig.setGameDirs(gameDirs.toTypedArray())
                val prefs = PreferenceManager.getDefaultSharedPreferences(YuzuApplication.appContext)
                val dirSet = gameDirs.map { it.uriString }.toSet()
                prefs.edit().putStringSet("game_directories_backup", dirSet).apply()
                NativeConfig.saveGlobalConfig()
                getGameDirsAndExternalContent(reloadList = true)
                org.yuzu.yuzu_emu.utils.GameFolderOperations.markGameFoldersChanged()
            }
        }

    fun syncFoldersFromNativeConfig() {
        getGameDirsAndExternalContent(reloadList = false)
    }

    fun onOpenGameFoldersFragment() =
        viewModelScope.launch {
            withContext(Dispatchers.IO) {
                getGameDirsAndExternalContent()
            }
        }

    fun onCloseGameFoldersFragment() {
        NativeConfig.saveGlobalConfig()
        viewModelScope.launch {
            withContext(Dispatchers.IO) {
                getGameDirsAndExternalContent(true)
            }
        }
    }

    private fun getGameDirsAndExternalContent(reloadList: Boolean = false) {
        val rawGameDirs = NativeConfig.getGameDirs().filter { it.uriString.isNotBlank() }.distinctBy { it.uriString }
        val gameDirs = rawGameDirs.filter { dir ->
            val parsedUri = runCatching { Uri.parse(dir.uriString) }.getOrNull()
            parsedUri == null || parsedUri.scheme != "content" || org.yuzu.yuzu_emu.utils.FileUtil.isSafUriReadable(parsedUri)
        }.toMutableList()
        val prefs = PreferenceManager.getDefaultSharedPreferences(YuzuApplication.appContext)
        val backupDirs = prefs.getStringSet("game_directories_backup", emptySet()) ?: emptySet()
        if (gameDirs.isEmpty() && backupDirs.isNotEmpty()) {
            backupDirs.forEach { uriStr ->
                if (uriStr.isNotBlank() && gameDirs.none { it.uriString == uriStr }) {
                    val parsedUri = runCatching { Uri.parse(uriStr) }.getOrNull()
                    if (parsedUri == null || parsedUri.scheme != "content" || org.yuzu.yuzu_emu.utils.FileUtil.isSafUriReadable(parsedUri)) {
                        gameDirs.add(GameDir(uriStr, true))
                    }
                }
            }
            if (gameDirs.isNotEmpty()) {
                NativeConfig.setGameDirs(gameDirs.toTypedArray())
                NativeConfig.saveGlobalConfig()
            }
        }
        val externalContentDirs = NativeConfig.getExternalContentDirs().distinct().map {
            GameDir(it, false, DirectoryType.EXTERNAL_CONTENT)
        }
        externalContentDirs.forEach { ext ->
            if (gameDirs.none { it.uriString == ext.uriString }) {
                gameDirs.add(ext)
            }
        }
        _folders.value = gameDirs
        if (reloadList) {
            reloadGames(true)
        }
    }

    private fun addExternalContentDir(path: String) {
        val currentDirs = NativeConfig.getExternalContentDirs().toMutableList()
        if (!currentDirs.contains(path)) {
            currentDirs.add(path)
            NativeConfig.setExternalContentDirs(currentDirs.toTypedArray())
            NativeConfig.saveGlobalConfig()
        }
    }

    private fun removeExternalContentDir(path: String) {
        val currentDirs = NativeConfig.getExternalContentDirs().toMutableList()
        currentDirs.remove(path)
        NativeConfig.setExternalContentDirs(currentDirs.toTypedArray())
        NativeConfig.saveGlobalConfig()
    }
}
