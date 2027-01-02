package com.armsx2.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.mutableStateOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import com.armsx2.EmuState
import com.armsx2.runtime.MainActivityRuntime
import kotlinx.coroutines.flow.first

/** A full manager screen shown as an overlay over the paused game (in-game menu). */
enum class InGameScreen { Settings, Achievements, Memcard, Patches, Controls, ControllerPreview, Skins, Textures, SaveState, LoadState, Hotkeys }

object WindowImpl {
    val toolbarVisible = mutableStateOf(true)
    val showLibrary = mutableStateOf(false)
    val overlayVisible = mutableStateOf(false)
    // Full manager screen shown over the (paused) game — null when none is open.
    // Replaces the earlier per-screen booleans; the in-game menu routes here so the
    // library's Settings / RetroAchievements / Memory Cards / Patches / Controls
    // screens are all reachable in-game, each resuming the game on dismiss.
    val inGameScreen = mutableStateOf<InGameScreen?>(null)

    /** Behind everything. On Android the game's surface shows through it; on Linux the game is a picture beneath this one. */
    private val backdrop = if (com.armsx2.BuildConfig.LINUX) Color.Transparent else Color.Black

    /** True whenever a Compose frontend surface is drawn on top of a running
     *  game (pause menu, an in-game manager/settings/Save-Load screen, or the
     *  library). While any of these is up the embedded game SurfaceView must
     *  release Android focus so Compose can receive the controller D-pad/A/B
     *  (see the focus-release effect in MainActivityRuntime).
     *  Read from composable/effect scopes so recomposition tracks the states. */
    val frontendCovers: Boolean
        get() = screenCovers ||
            // A modal (PadModal) can be raised over a running game with nothing else up, and
            // it needs the D-pad the game surface would otherwise be holding.
            com.armsx2.ui.common.PadModals.visible

    /** [frontendCovers] without the modals: what a question over the game is asked on top of. */
    val screenCovers: Boolean
        get() = overlayVisible.value ||
            inGameScreen.value != null ||
            showLibrary.value ||
            // The shader editor can be opened from the pause menu, which CLOSES as it
            // opens — without this the game would take focus back mid-edit and eat the
            // D-pad the editor runs on.
            com.armsx2.ui.common.ShaderParamsEditor.visible

    fun openInGameScreen(screen: InGameScreen) {
        // PS2 Mode's in-game menu opens its own list for it, and stays up.
        if (com.armsx2.ui.ps2.Ps2Mode.active.value && com.armsx2.ui.ps2.Ps2InGame.route?.invoke(screen) == true) return
        overlayVisible.value = false
        inGameScreen.value = screen
    }

    fun dismissInGameScreen() {
        if (inGameScreen.value == InGameScreen.Settings) {
            InGameOverlay.open()
            inGameScreen.value = null
            return
        }
        inGameScreen.value = null
        resumeIfPaused()
    }

    private fun resumeIfPaused() {
        // Deliberately NOT gated on eState == PAUSED any more. eState is driven by
        // Host::OnVMPaused/OnVMResumed, which fire at the very END of VMManager::SetState — after
        // the pause edge has already parked MTVU/MTGS — so it lags the real VM state. A stale
        // RUNNING here silently skipped the resume and left the game frozen with no overlay up,
        // which is the mirror of the bug in the focus-effect backstop. The native resume() is
        // already a no-op unless the VM is exactly Paused, so calling it unconditionally is safe
        // and drops the stale-state dependency entirely.
        if (!com.armsx2.ui.touch.TouchControls.editMode.value) {
            MainActivityRuntime.resume()
        }
    }

    @Composable
    fun Window(content: @Composable () -> Unit) {
        // Interface scaling (On-Screen tab: UI Size / UI Font Size). Applied HERE because
        // this is the one place every frontend surface passes through — the library, the
        // pause menu, the in-game manager screens and the shader editor are all inside
        // this Box. ScaledUi existed but had no call site at all, so both sliders wrote a
        // pref that nothing ever read: they moved, they persisted, and nothing resized.
        val baseDensity = LocalDensity.current
        ScaledUi {
            Box(Modifier.fillMaxSize().background(backdrop)) {
                content()

                // RetroArch overlay artwork (bezel / border), drawn OVER the game frame but UNDER
                // the touch controls — so it can frame the picture without ever covering a button.
                // Free to composite (it's one image), which is the point: it stacks with a shader
                // preset instead of competing with one.
                //
                // Gated on a game actually being on screen. Window() is the ONE surface every
                // frontend passes through — the game library included — so an ungated draw here
                // painted the bezel over the library itself. Same RUNNING || PAUSED test the touch
                // controls use, and suppressed while the library is pulled up over a running game,
                // which is the other surface this Box hosts.
                val gameOnScreen = MainActivityRuntime.eState.value == EmuState.RUNNING ||
                    MainActivityRuntime.eState.value == EmuState.PAUSED
                // Which overlay is the running game's setting (global, or the game's own): read
                // again when the game, a settings save, or the menus over it change.
                val runningGame = MainActivityRuntime.currentGame.value
                val savedSettings = InGameOverlay.settingsState.value
                androidx.compose.runtime.LaunchedEffect(gameOnScreen, runningGame, savedSettings, overlayVisible.value, inGameScreen.value, showLibrary.value) {
                    if (gameOnScreen) com.armsx2.OverlayRepo.refresh()
                }
                if (gameOnScreen && !showLibrary.value && com.armsx2.SecondScreen.mainScreenPanel.value == null) {
                    com.armsx2.OverlayRepo.activeBitmap()?.let { art ->
                        androidx.compose.foundation.Image(
                            bitmap = art.asImageBitmap(),
                            contentDescription = null,
                            modifier = Modifier.fillMaxSize(),
                            contentScale = androidx.compose.ui.layout.ContentScale.FillBounds,
                            alpha = com.armsx2.OverlayRepo.opacity.floatValue,
                        )
                    }
                }

                // The touch controls keep the REAL density. Their size and position come
                // from the user's own touch layout, so rescaling them would drag the
                // buttons out from under the player's thumbs — which is why the setting
                // says it doesn't touch them. The game surface needs no such guard: it is
                // fillMaxSize, so density can't move it.
                CompositionLocalProvider(
                    LocalDensity provides baseDensity,
                    LocalLayoutDirection provides LayoutDirection.Ltr,
                ) {
                    if (!com.armsx2.BuildConfig.LINUX) com.armsx2.ui.touch.TouchControlsOverlay()
                }

            if (showLibrary.value && MainActivityRuntime.eState.value == EmuState.RUNNING && !overlayVisible.value) {
                Box(Modifier.fillMaxSize().background(MaterialTheme.colorScheme.scrim.copy(alpha = 0.56f))) {
                    com.armsx2.navigation.AppNavigation()
                    Box(
                        modifier = Modifier
                            .align(Alignment.TopEnd)
                            .padding(16.dp)
                            .size(40.dp)
                            .clip(CircleShape)
                            .background(MaterialTheme.colorScheme.surfaceVariant)
                            .clickable { showLibrary.value = false },
                        contentAlignment = Alignment.Center,
                    ) {
                        Text("✕", color = MaterialTheme.colorScheme.onSurface, fontWeight = FontWeight.Bold)
                    }
                }
            }

            if (overlayVisible.value) {
                // PS2 Mode has its own in-game menu, in the console's style.
                if (com.armsx2.ui.ps2.Ps2Mode.active.value) com.armsx2.ui.ps2.Ps2InGameMenu()
                else com.armsx2.ui.emulation.EmulationMenuScreen()
            }

            // Full manager screen over the paused game; dismiss (back or the screen's
            // own back arrow) resumes it. Same overlay pattern as All Settings.
            inGameScreen.value?.let { screen ->
                androidx.activity.compose.BackHandler(enabled = true) { dismissInGameScreen() }
                Box(Modifier.fillMaxSize().background(MaterialTheme.colorScheme.background)) {
                    val dismiss = { dismissInGameScreen() }
                    when (screen) {
                        InGameScreen.Settings -> com.armsx2.ui.settingshub.SettingsScreen(
                            initialCategory = com.armsx2.navigation.SettingsCategory.General,
                            game = MainActivityRuntime.currentGame.value,
                            onBack = dismiss,
                        )
                        InGameScreen.Achievements -> com.armsx2.ui.achievements.AchievementsScreen(onBack = dismiss)
                        InGameScreen.Memcard -> com.armsx2.ui.memorycards.MemoryCardScreen(
                            game = MainActivityRuntime.currentGame.value,
                            onBack = dismiss,
                        )
                        InGameScreen.Patches -> com.armsx2.ui.patches.PatchManagerScreen(
                            game = MainActivityRuntime.currentGame.value,
                            onBack = dismiss,
                        )
                        InGameScreen.Controls -> com.armsx2.ui.controls.ControllerManagerScreen(onBack = dismiss)
                        // Over the game as on its own: the pad is the preview's until B is held, then back to the menu.
                        InGameScreen.ControllerPreview -> com.armsx2.ui.controls.ControllerPreviewScreen(onBack = dismiss)
                        // Straight to the Skins tab of the real settings hub rather than a
                        // bespoke screen: it already has the scope plumbing, so opening it
                        // WITH the running game is what surfaces the per-game skin toggle.
                        InGameScreen.Skins -> com.armsx2.ui.settingshub.SettingsScreen(
                            initialCategory = com.armsx2.navigation.SettingsCategory.Skins,
                            game = MainActivityRuntime.currentGame.value,
                            onBack = dismiss,
                        )
                        // Same for Hotkeys, from the quick menu's Controller tab: binding one is
                        // something you find you need mid-game, like the Pressure Modifier toggle.
                        InGameScreen.Hotkeys -> com.armsx2.ui.settingshub.SettingsScreen(
                            initialCategory = com.armsx2.navigation.SettingsCategory.Hotkeys,
                            game = MainActivityRuntime.currentGame.value,
                            onBack = dismiss,
                        )
                        // Texture packs were only reachable via All Settings -> Renderer,
                        // which is the worst place for them: the pack folder must match the
                        // RUNNING game's serial, so the screen is only meaningful with a game
                        // loaded. Open it directly over the paused game like the other managers.
                        InGameScreen.Textures -> com.armsx2.ui.textures.TextureManagerScreen(onBack = dismiss)
                        InGameScreen.SaveState -> com.armsx2.ui.saves.SaveStatePickerScreen(
                            mode = com.armsx2.ui.saves.SaveMode.Save, onBack = dismiss,
                        )
                        InGameScreen.LoadState -> com.armsx2.ui.saves.SaveStatePickerScreen(
                            mode = com.armsx2.ui.saves.SaveMode.Load, onBack = dismiss,
                        )
                    }
                }
            }

                // LAST = topmost. The shader-parameter editor is opened FROM the settings
                // tab and from the pause menu, so it has to draw over both; hosting it here
                // rather than inside ShaderChainSection is also what lets it be full-screen
                // instead of a block inside a scrolling pane.
                com.armsx2.ui.common.ShaderParamsEditorHost()

                // The modal host and the on-screen keyboard host used to sit here. Both moved UP
                // to setContent — see the comment there. Short version: this Box is one arm of
                // an `if` whose other arm is the setup wizard, so anything hosted here does not
                // exist during setup, and the wizard's own prompt had nothing to render it.

                // Leaving PS2 Mode: the PS2 powering down and ARMSX2's intro, over every screen,
                // since PS2 Mode itself goes away behind it.
                com.armsx2.ui.ps2.Ps2ShutdownOverlay()

                // Transient top-left "Welcome Back!" banner (and any future brief note) — hosted
                // here for the same reason as the keyboard: reachable above every surface.
                com.armsx2.ui.WelcomeBannerOverlay(this)

                // Authors the app-wide confirmation prompt (GlobalConfirm.ask). It is composed
                // here, but drawn by PadModalHost above — this call renders nothing itself.
                com.armsx2.ui.common.GlobalConfirm.Host()

                // The driver offer after an app update. Held back while a game runs, so a game
                // started from a frontend mid-lookup is not covered by it; it shows on return.
                if (MainActivityRuntime.eState.value == EmuState.STOPPED) {
                    com.armsx2.ui.common.DriverUpdateOverlay()
                }

                // The "Report a problem" flow and My reports. Authored here, drawn by PadModalHost.
                com.armsx2.ui.bugreport.BugReportFlowHost()
            }
        }
    }
}
