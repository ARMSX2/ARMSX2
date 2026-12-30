// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.content.res.Configuration
import android.net.Uri
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.viewmodel.compose.LocalViewModelStoreOwner
import com.armsx2.EmuState
import com.armsx2.GameInfo
import com.armsx2.PlayTime
import com.armsx2.i18n.str
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.WindowImpl
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kr.co.iefriends.pcsx2.NativeApp
import org.json.JSONArray
import java.io.File

/**
 * The app's activity on Linux. Launching, stopping, pausing and the controller are the parent's, unchanged; its onCreate
 * is Android's business and never runs. [create] does the part of that which is not, and [Content] shows the same screens.
 */
class LinuxActivity private constructor() : MainActivityRuntime() {
    internal val resumeFile = mutableStateOf<File?>(null)
    private class LibraryResume(val file: File, val proceed: (Boolean?) -> Unit)
    private var libraryResume = mutableStateOf<LibraryResume?>(null)

    override val toggleSoftwareRendering: () -> Unit = HostBridge::toggleSoftwareRendering
    override val returnToDesktop: (() -> Unit)? =
        if (HostBridge.hasDesktop()) HostBridge::returnToDesktop else null

    override val bootDisc = HostBridge::runWithBootMode

    private var historyLoaded = false

    private suspend fun refreshHistory() {
        val records = withContext(Dispatchers.IO) {
            HostBridge.getPlayHistory().asList().chunked(3).associate { (serial, seconds, last) ->
                serial to PlayTime.Record(seconds.toLong(), last.toLong() * 1000L)
            }
        }
        PlayTime.setHostHistory(records)
        historyLoaded = true
    }

    override val coverDownloader: @Composable (List<GameInfo>, () -> Unit) -> Unit = { games, close ->
        CoverDownloader(games, close)
    }

    override val copyGameSettings: (String, String) -> Unit = { serial, crc ->
        lifecycleScope.launch {
            val ok = withContext(Dispatchers.IO) { SettingsSync.copyGameSettings(serial, crc) }
            Toasts.show(com.armsx2.i18n.I18n.get(if (ok) "games.settingsCopied" else "games.copySettingsFailed"), 4000)
        }
    }

    override val resetPlayTime: (String) -> Unit = { serial ->
        lifecycleScope.launch {
            if (withContext(Dispatchers.IO) { HostBridge.resetPlayTime(serial) })
                refreshHistory()
            else
                Toasts.show(com.armsx2.i18n.I18n.get("games.resetTimeFailed"), 4000)
        }
    }

    override fun askToResume(path: String, proceed: (Boolean?) -> Unit): Boolean {
        selectionJob = lifecycleScope.launch {
            val state = withContext(Dispatchers.IO) { HostBridge.resumePath(com.armsx2.DiscIdentity.nativePath(Uri.parse(path))) }
            selectionJob = null
            if (state.isEmpty()) proceed(null) else libraryResume.value = LibraryResume(File(state), proceed)
        }
        return true
    }
    private val config = mutableStateOf(Configuration(resources.configuration))

    fun configurationChanged() { config.value = Configuration(resources.configuration) }

    /** A game the program started itself, from its command line, is running. */
    fun adoptGame(path: String, serial: String, title: String, externalLauncher: Boolean) {
        resumeFile.value = null
        val file = File(path)
        currentGame.value = GameInfo(
            uri = Uri.fromFile(file), title = title.ifBlank { file.nameWithoutExtension }, serial = serial.takeIf { it.isNotBlank() }, extension = file.extension.uppercase(),
        )
        contextGame.value = currentGame.value
        launchedExternally = externalLauncher
        trackHostGame(path, HostBridge::waitForVMEnd)
        com.armsx2.input.PadRouter.reset()
        com.armsx2.ui.InGameOverlay.loadRunningGame()
    }

    companion object {
        fun create(base: Map<String, List<String>>, library: Boolean): LinuxActivity {
            val app = android.app.Activity.application
            val store = app.getSharedPreferences("ARMSX2", 0)
            prefs = store
            SettingsSync.load(store, base)
            step("reports") { com.armsx2.bugreport.BugReport.init(app) }
            val activity = LinuxActivity()

            step("language") { com.armsx2.i18n.I18n.init(app) }
            step("library") {
                PlayTime.setHostHistory(emptyMap())
                com.armsx2.CoverArtStyle.load()
                com.armsx2.CoverSource.load()
                com.armsx2.GridLabels.load()
                com.armsx2.EnglishTitles.load()
                com.armsx2.CustomNames.load()
                com.armsx2.HiddenGames.load()
                com.armsx2.ArcadeOnly.load()
                com.armsx2.LibraryTitles.load()
                com.armsx2.LibraryRecentShelf.load()
                com.armsx2.LibraryView.load()
            }
            step("looks") {
                com.armsx2.ui.UiScale.load()
                com.armsx2.ui.theme.ThemePreferences.load()
                com.armsx2.ui.QuickMenuSide.load()
                com.armsx2.ui.theme.ToolbarPositionPreferences.load()
                com.armsx2.ui.theme.LibraryChromePreferences.load()
                com.armsx2.ui.theme.LibraryBackgroundColorPreferences.load()
                com.armsx2.OverlayRepo.load()
            }
            step("covers") {
                com.armsx2.CoverRegionIndex.load()
                if (com.armsx2.CoverRegionIndex.needsIndex()) com.armsx2.CoverRegionIndex.ensureBuilt(app)
            }
            step("pads") {
                com.armsx2.ui.settingshub.SettingsCategoryNav.hostInputSearch = { inputSearchEntries }
                com.armsx2.ui.settingshub.SettingsCategoryNav.hostInputTab = { LinuxInputTab(it) }
                com.armsx2.input.ControllerMappings.installRuntimeCacheInvalidation()
                com.armsx2.input.PadRouter.loadPins()
                com.armsx2.ui.touch.TouchControls.refreshGamepadConnected()
            }
            setupComplete.value = store.getBoolean("setupComplete", false)
            bios.value = store.getString("bios", null)
            romsDirs.value = JSONArray(store.getString("romsDirs", "[]")).let { a -> List(a.length()) { a.getString(it) } }
            romsDirsWithoutSubfolders.value = store.getStringSet("romsDirsWithoutSubfolders", null).orEmpty().toSet()
            com.armsx2.config.ConfigStore.loadGlobal().let { renderer.value = it.output.renderer; upscale.floatValue = it.output.upscaleFloat }
            step("arcade") { com.armsx2.arcade.Arcade.forgetArcadeBiosPick() }
            step("core") {
                NativeApp.initializeOnce(app)
                com.armsx2.input.UsbDevices.load()
                com.armsx2.input.Lightgun.load()
            }
            nativeReady.value = true
            LinuxUi.hideUntilGame = !library
            return activity
        }

        /** One part of the start failing must not keep the player from the rest. */
        private fun step(name: String, f: () -> Unit) {
            try { f() } catch (t: Throwable) { android.util.Log.e("LinuxActivity", "start: $name", t) }
        }
    }

    @Composable
    fun Content() = CompositionLocalProvider(
        LocalContext provides this, LocalConfiguration provides config.value, LocalView provides window.decorView,
        LocalLifecycleOwner provides this, LocalViewModelStoreOwner provides this,
    ) {
        com.armsx2.ui.theme.Armsx2Theme {
            com.armsx2.arcade.ArcadeNotice()
            val stateFile = resumeFile.value
            if (stateFile != null) ResumePrompt(stateFile)
            else if (eState.value == EmuState.STOPPED && (!setupComplete.value || setupEditorVisible.value)) com.armsx2.ui.onboarding.OnboardingScreen()
            else {
                MemoryCardQuestion()
                GameEffects()
                libraryResume.value?.let { request ->
                    ResumePrompt(request.file) { load ->
                        libraryResume.value = null
                        if (load != null) request.proceed(load)
                    }
                }
                WindowImpl.Window {
                    if (eState.value == EmuState.STOPPED) Box(Modifier.fillMaxSize().background(com.armsx2.ui.Colors.surface.value)) { com.armsx2.navigation.AppNavigation() }
                }
            }
            com.armsx2.ui.ScaledUi {
                Box(Modifier.fillMaxSize()) {
                    FilePicker.Panel()
                    com.armsx2.ui.common.PadModalHost()
                    com.armsx2.ui.home.LibraryKeyboard.Overlay(this)
                    with(Toasts) { Message() }
                }
            }
            Box(Modifier.fillMaxSize(), contentAlignment = Alignment.TopCenter) { com.armsx2.ui.friends.FriendOnlineBanner() }
        }
    }

    /** A launch found a memory card it cannot read, and a good copy of it. The boot waits for the answer. */
    @Composable
    private fun MemoryCardQuestion() {
        val card = memoryCardRecovery.value.firstOrNull() ?: return
        val newest = remember(card) { com.armsx2.MemoryCardBackup.list(this, card).firstOrNull { it.healthy } }
        com.armsx2.ui.common.ConfirmOverlay(
            title = str("memcard.recovery.title"),
            message = str("memcard.recovery.body").format(card, newest?.takenAtText.orEmpty()),
            confirmLabel = str("memcard.recovery.restore"),
            dismissLabel = str("memcard.recovery.ignore"),
            idPrefix = "memcard-recovery",
            onConfirm = {
                dismissMemoryCardRecovery(startAnyway = true)
                invoke {
                    if (newest != null) withContext(Dispatchers.IO) { com.armsx2.MemoryCardBackup.restore(this@LinuxActivity, newest) }
                    start()
                }
            },
            onDismiss = { dismissMemoryCardRecovery(startAnyway = true); start() },
        )
    }

    /** What the app does beside a running game. */
    @Composable
    private fun GameEffects() {
        val state = eState.value
        val serial = currentGame.value?.serial
        LaunchedEffect(state, serial) {
            if (state != EmuState.RUNNING) PlayTime.endSession()
            if (!historyLoaded || state == EmuState.STOPPED) refreshHistory()
            if (state == EmuState.RUNNING) PlayTime.startSession(serial)
        }
        LaunchedEffect(state, serial) {
            // While the game is loaded the core knows its achievements; the library shows the last numbers taken.
            if (state == EmuState.RUNNING) delay(20_000)
            while (true) {
                withContext(Dispatchers.Default) { com.armsx2.AchievementsProgress.snapshot(serial) }
                if (state != EmuState.RUNNING) break
                delay(60_000)
            }
        }
        // A pause with nothing of the app open is a resume that came too early for the core: ask again.
        val stuck = state == EmuState.PAUSED && !WindowImpl.frontendCovers && !userHeldPause.value
        LaunchedEffect(stuck) {
            if (stuck) repeat(4) { delay(700); resume() }
        }
    }
}
