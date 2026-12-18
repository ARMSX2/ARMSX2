package com.armsx2.ui.ps2

import android.content.Context
import android.widget.Toast
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.key
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.viewinterop.AndroidView
import androidx.lifecycle.viewmodel.compose.viewModel
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str
import com.armsx2.navigation.AppRoute
import com.armsx2.navigation.SettingsCategory
import com.armsx2.navigation.UiNavigator
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.home.HomeViewModel
import com.armsx2.ui.settingshub.SettingsViewModel
import java.io.File

/**
 * PS2 Mode in place of the whole frontend: the boot and main menu (GL), the Browser and System
 * Configuration over them, and any of the app's own screens in a panel. Back is the console's Circle.
 */
@Composable
fun Ps2Screen() {
    val context = LocalContext.current
    val boot = Ps2Mode.bootCount.intValue
    val bios = remember(boot) { activeBiosFile(context) }
    val home: HomeViewModel = viewModel()
    val settings: SettingsViewModel = viewModel()
    BackHandler(enabled = true) { Ps2Input.dispatch(Ps2Button.CIRCLE) }
    if (bios == null) {
        LaunchedEffect(boot) {
            Toast.makeText(context, I18n.get("ps2.needsBios"), Toast.LENGTH_LONG).show()
            Ps2Mode.exit()
        }
        return
    }
    LaunchedEffect(Unit) { Ps2Assets.load(context); Ps2Sounds.load(context, bios); Ps2Music.setBios(bios) }
    // The library and the settings, loaded as the regular UI loads them: PS2 Mode can be the first
    // thing the app shows.
    val directories = MainActivityRuntime.romsDirs.value
    val nativeReady = MainActivityRuntime.nativeReady.value
    LaunchedEffect(directories, nativeReady) { home.load(directories, nativeReady) }
    // Another screen changed what is in the game folders, or a rescan was asked for: scan again.
    val refreshRequest = com.armsx2.data.library.LibraryRefresh.requests.intValue
    LaunchedEffect(refreshRequest, nativeReady, directories) {
        if (nativeReady) home.onRefreshRequested(refreshRequest, directories)
    }
    LaunchedEffect(Unit) { settings.load(SettingsCategory.General, null) }
    val allGames = home.state.value.allGames
    LaunchedEffect(allGames) {
        com.armsx2.memcard.MemcardCovers.load()
        com.armsx2.memcard.MemcardCovers.forPs2Mode.value = true
        com.armsx2.memcard.MemcardCovers.refresh(
            context,
            allGames.filter { it.platform == com.armsx2.GamePlatform.PS2 }.mapNotNull { g ->
                g.serial?.takeIf { it.isNotBlank() }?.let { com.armsx2.memcard.MemcardCovers.DiscGame(it, g.uri) }
            },
        )
    }
    // Back from a game (or in for the first time): which games have save states is read again.
    LaunchedEffect(Unit) { SaveCatalogCache.clear() }
    Ps2CustomCovers.Keep()
    androidx.compose.runtime.DisposableEffect(Unit) {
        // A game run from PS2 Mode takes the screen from it, but the game's menu is still PS2 Mode's:
        // the icons stay until PS2 Mode is left ([Ps2Mode.exit]), so that menu shows the game by its
        // icon and Dynamic lights its room in the icon's colours, as the Browser did.
        onDispose { if (!Ps2Mode.active.value) com.armsx2.memcard.MemcardCovers.forPs2Mode.value = false }
    }
    Box(Modifier.fillMaxSize().background(Color.Black)) {
        key(boot) {
            AndroidView(
                factory = { ctx ->
                    Ps2View(ctx, bios, onExit = { Ps2Shutdown.start() }, onClose = { MainActivityRuntime.exitApp() }, onUnreadable = { Ps2Mode.unreadable(ctx) }, onOpen = { i, silent ->
                        Ps2Ui.controller.roots.getOrNull(i)?.let { node ->
                            // The Browser after the orbs have flown: it fades up from black on its first page,
                            // the games, its Enter already heard.
                            if (silent) { Ps2Ui.browserEntry = System.nanoTime(); Ps2Ui.browserTab = 0 }
                            Ps2Ui.controller.open(node, silent)
                        }
                    })
                },
                modifier = Modifier.fillMaxSize(),
            )
        }
        Ps2Overlay(home, settings)
        Ps2Routes()
    }
}

/**
 * Wherever the app navigates while PS2 Mode is up (a settings tab's link, one screen opening
 * another, a game's options), PS2 Mode opens its own screen for it instead, and the app's own
 * navigation goes back home.
 */
@Composable
private fun Ps2Routes() {
    val route = UiNavigator.route.value
    LaunchedEffect(route) {
        if (route == AppRoute.Home) return@LaunchedEffect
        UiNavigator.home()
        when (route) {
            AppRoute.Home -> {}
            is AppRoute.Settings -> Ps2Open.settings(route.category, route.game)
            is AppRoute.BiosManager -> Ps2Open.bios(route.game)
            is AppRoute.MemoryCardManager -> Ps2Open.memoryCards(route.game)
            is AppRoute.SaveManager -> Ps2Open.saveStates(route.focusSerial)
            AppRoute.PatchManager -> Ps2Open.patches(null)
            AppRoute.ControllerManager, AppRoute.ControllerPreview -> Ps2Open.node("controls")
            AppRoute.TextureManager -> Ps2Open.node("textures")
            AppRoute.Arcade -> Ps2Open.node("arcade")
            AppRoute.Achievements -> Ps2Open.node("ra")
            AppRoute.Language -> Ps2Ui.controller.open(ps2LanguageNode())
            AppRoute.News -> Ps2Open.node("news")
            AppRoute.Friends -> Ps2Open.node("friends")
            AppRoute.RemotePlay -> Ps2Open.node("remoteplay")
            AppRoute.About -> Ps2Open.node("about")
            AppRoute.Underclocking -> Ps2Open.settings(com.armsx2.navigation.SettingsCategory.Underclocking, null)
        }
    }
}

/**
 * The BIOS the console boots: the chosen one in the app's BIOS folder, else the first file there
 * that reads as a PS2 BIOS.
 */
internal fun activeBiosFile(context: Context): File? {
    val dir = MainActivityRuntime.internalBiosDir(context)
    val chosen = MainActivityRuntime.bios.value?.takeIf { it.isNotEmpty() }?.let { File(dir, File(it).name) }
    if (chosen != null && chosen.isFile) return chosen
    return dir.listFiles()?.firstOrNull { it.isFile && it.length() >= 4L * 1024 * 1024 && Ps2Bios.open(it) != null }
}
