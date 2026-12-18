package com.armsx2.navigation

import androidx.compose.runtime.mutableStateOf
import com.armsx2.GameInfo

sealed interface AppRoute {
    data object Home : AppRoute
    data class Settings(
        val category: SettingsCategory = SettingsCategory.General,
        val game: GameInfo? = null,
    ) : AppRoute
    // Carries an optional game so the per-game BIOS picker can key on it directly
    // (from the library long-press) without the game being loaded; null = global,
    // opened from the drawer (falls back to the currently loaded game if any).
    // returnToArcade: opened from the arcade screen's BIOS step, so Back goes back there.
    data class BiosManager(val game: GameInfo? = null, val returnToArcade: Boolean = false) : AppRoute
    data class MemoryCardManager(val game: GameInfo? = null) : AppRoute
    // Every game's saves, grouped by game. focusSerial scrolls the list to one game's section (the
    // library's long-press menu); null, from the drawer, opens at the top. It is the same list either way.
    data class SaveManager(val focusSerial: String? = null) : AppRoute
    data object ControllerManager : AppRoute
    data object ControllerPreview : AppRoute
    data object PatchManager : AppRoute
    data object TextureManager : AppRoute
    data object Arcade : AppRoute
    data object Achievements : AppRoute
    data object Language : AppRoute
    data object News : AppRoute
    data object Friends : AppRoute
    // Joining a friend's game. Hosting lives in the in-game menu instead, since only a running game
    // can be hosted.
    data object RemotePlay : AppRoute
    data object About : AppRoute
    data object Underclocking : AppRoute
}

enum class SettingsCategory {
    General,
    Info,
    Performance,
    // PS2 Mode only: the full settings list it in the app drawer as a page of its own.
    Underclocking,
    Graphics,
    Audio,
    Controls,
    Hotkeys,
    Network,
    OnScreen,
    Skins,
    Advanced,
    Patches,
    About,
}

object UiNavigator {
    val route = mutableStateOf<AppRoute>(AppRoute.Home)
    val drawerOpen = mutableStateOf(false)

    fun navigate(destination: AppRoute) {
        val changed = route.value != destination
        route.value = destination
        drawerOpen.value = false
        // "Entering a settings menu / sub-screen" blip — but not for just returning Home.
        if (changed && destination != AppRoute.Home) {
            com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.SUBMENU)
        }
    }

    fun home() = navigate(AppRoute.Home)

    /**
     * A step back inside the current screen, taken before leaving it: a list the screen opened
     * within itself (a game's achievements on the RetroAchievements screen). The screen sets it
     * while that list is open and clears it when it closes or leaves.
     */
    var innerBack: (() -> Unit)? = null

    fun back(): Boolean {
        if (drawerOpen.value) {
            drawerOpen.value = false
            return true
        }
        innerBack?.let {
            it()
            return true
        }
        when (val current = route.value) {
            AppRoute.Language -> {
                route.value = AppRoute.Settings(SettingsCategory.General)
                return true
            }
            AppRoute.About -> {
                route.value = AppRoute.Settings(SettingsCategory.General)
                return true
            }
            AppRoute.ControllerPreview -> {
                route.value = AppRoute.Settings(SettingsCategory.Controls)
                return true
            }
            AppRoute.Home -> Unit
            is AppRoute.BiosManager -> {
                route.value = if (current.returnToArcade) AppRoute.Arcade else AppRoute.Home
                return true
            }
            else -> {
                route.value = AppRoute.Home
                return true
            }
        }
        drawerOpen.value = true
        return true
    }
}
