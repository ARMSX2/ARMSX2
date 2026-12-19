package com.armsx2.ui.settingshub

import android.app.Application
import androidx.lifecycle.AndroidViewModel
import com.armsx2.EmuState
import com.armsx2.GameInfo
import com.armsx2.config.ConfigStore
import com.armsx2.config.Settings
import com.armsx2.config.SettingsScope
import com.armsx2.navigation.SettingsCategory
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.InGameOverlay

data class SettingsUiState(
    val category: SettingsCategory = SettingsCategory.General,
    val game: GameInfo? = null,
    val serial: String? = game?.settingsKey,
)

class SettingsViewModel(application: Application) : AndroidViewModel(application) {
    var uiState = androidx.compose.runtime.mutableStateOf(SettingsUiState())
        private set

    val settings get() = InGameOverlay.settingsState

    fun load(category: SettingsCategory, game: GameInfo?, serial: String? = game?.settingsKey) {
        InGameOverlay.currentSerial.value = serial
        InGameOverlay.settingsScope.value = if (serial == null) SettingsScope.Global else SettingsScope.Game
        settings.value = if (serial == null) ConfigStore.loadGlobal() else ConfigStore.resolveForDisplay(serial)
        val shown = if (serial != null && category == SettingsCategory.General) SettingsCategory.Performance else category
        uiState.value = SettingsUiState(category = shown, game = game, serial = serial)
    }

    fun selectCategory(category: SettingsCategory) {
        if (category != uiState.value.category) com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.NAV)
        uiState.value = uiState.value.copy(category = category)
    }

    /**
     * Reset ONLY the tab currently being shown.
     *
     * This used to reset the entire scope — `Settings()` globally, or clearing the whole
     * per-game override blob — so pressing Reset on the Renderer page also wiped Audio,
     * Network, Performance and Fixes. (Controller settings survived only because they live
     * in ControllerMappings, not because Reset was scoped.) Categories that own no Settings
     * fields are a no-op; Controls keeps its own reset row for binds/tunables.
     */
    fun resetCurrentScope(category: SettingsCategory) {
        // Takes the category the SCREEN is showing, not uiState.category: the screen remaps
        // General -> Performance under a game scope, so reading it here would reset the wrong
        // (or no) tab.
        if (!categoryHasResettableSettings(category)) return
        val serial = uiState.value.serial
        val expectedScope = if (serial == null) SettingsScope.Global else SettingsScope.Game
        if (InGameOverlay.currentSerial.value != serial || InGameOverlay.settingsScope.value != expectedScope) return
        var pacingOnly = false
        if (serial != null) {
            // Per-game: drop just this tab's override keys, so those settings fall back to
            // global while every other per-game tweak the user made is preserved.
            ConfigStore.loadOverrides(serial)?.let { overrides ->
                pacingOnly = resetsOnlyDynamicPacing(overrides, category)
                val pruned = pruneOverrides(overrides, categoryOverrideKeys(category))
                if (pruned == null) ConfigStore.clearOverrides(serial)
                else ConfigStore.saveOverrides(serial, pruned)
            }
            settings.value = ConfigStore.resolveForDisplay(serial)
        } else {
            settings.value = ConfigStore.loadGlobal().resetCategory(category)
            ConfigStore.saveGlobal(settings.value)
        }
        // Push the reset into the emulator's native config + per-game INI. Pruning the override
        // JSON above only updates the on-screen values and the store; the native per-game INI
        // (gamesettings/<serial>_<CRC>.ini) still holds the pruned keys, and VMManager reloads the
        // game layer from it on every commit/boot so the stale keys keep winning — which is why
        // Reset "did nothing". Rewriting that INI clears the tab's keys while preserving the
        // [Patches]/[Cheats] enable lists.
        val running = MainActivityRuntime.nativeReady.value &&
            MainActivityRuntime.eState.value != EmuState.STOPPED
        val gameSerial = serial?.takeIf { it.isNotBlank() }
        runCatching {
            when {
                gameSerial != null && running ->
                    ConfigStore.resolveForGame(gameSerial).applyToRunningGame(gameSerial, pacingOnly)
                // From the library (no VM): the INI can't be reached through a running game, so
                // rewrite it by serial. A no-op when the game never wrote one — then the pruned
                // JSON alone already resolves to global at the next boot.
                gameSerial != null -> ConfigStore.resolveForGame(gameSerial)
                    .writeGameSettingsIni(ConfigStore.loadGlobal(), gameSerial)
                // Global reset must regenerate the running game's sparse layer too. Keep the
                // global base and game overrides separate even when the VM is paused.
                running -> {
                    val active = MainActivityRuntime.currentGame.value?.settingsKey
                    if (active != null) ConfigStore.resolveForGame(active)
                        .applyToRunningGame(active, base = settings.value)
                    else settings.value.applyTo()
                }
            }
        }
        if (running && !pacingOnly) {
            if (category == SettingsCategory.Performance) InGameOverlay.refreshFrameLimit()
            if (category == SettingsCategory.Graphics) MainActivityRuntime.surface.value?.applyOutputScale()
        }
    }
}
