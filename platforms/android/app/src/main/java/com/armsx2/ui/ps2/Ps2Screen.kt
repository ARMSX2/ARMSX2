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
    LaunchedEffect(Unit) { Ps2Assets.load(context) }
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
    androidx.compose.runtime.DisposableEffect(Unit) {
        onDispose { com.armsx2.memcard.MemcardCovers.forPs2Mode.value = false }
    }
    Box(Modifier.fillMaxSize().background(Color.Black)) {
        key(boot) {
            AndroidView(
                factory = { ctx ->
                    Ps2View(ctx, bios, onExit = { Ps2Mode.exit() }, onOpen = { i ->
                        Ps2Ui.controller.roots.getOrNull(i)?.let { Ps2Ui.controller.open(it) }
                    })
                },
                modifier = Modifier.fillMaxSize(),
            )
        }
        Ps2Overlay(home, settings)
        Ps2RoutePanel()
        Ps2IconScreens(home)
    }
}

/**
 * Whatever the app navigates to while PS2 Mode is up (a game's save states from its options, a
 * screen from System Configuration, one screen opening another) shows in a panel; closing it comes
 * back to where PS2 Mode was.
 */
@Composable
private fun Ps2RoutePanel() {
    val route = UiNavigator.route.value
    if (route == AppRoute.Home) return
    val back: () -> Unit = { UiNavigator.home() }
    when (route) {
        AppRoute.Home -> {}
        // Settings opened from inside a screen (a tab's link, a screen's settings button): PS2
        // Mode's own lists have them, so the panel shows that tab of the regular screen.
        is AppRoute.Settings -> Ps2Panel(str("ps2.sysconf")) {
            com.armsx2.ui.settingshub.SettingsScreen(initialCategory = route.category, game = route.game, onBack = back)
        }
        is AppRoute.BiosManager -> Ps2Panel(str("setup.step.bios.title")) {
            com.armsx2.ui.bios.BiosManagerScreen(onBack = back, game = route.game)
        }
        is AppRoute.MemoryCardManager -> Ps2Panel(str("memcard.title")) {
            com.armsx2.ui.memorycards.MemoryCardScreen(onBack = back, game = route.game)
        }
        is AppRoute.SaveManager -> Ps2Panel(str("savestate.title.loadManage")) {
            com.armsx2.ui.saves.SaveManagerScreen(onBack = back, focusSerial = route.focusSerial)
        }
        AppRoute.ControllerManager -> Ps2Panel(str("tab.controls")) { com.armsx2.ui.controls.ControllerManagerScreen(onBack = back) }
        AppRoute.PatchManager -> Ps2Panel(str("patches.dialog.patchesAndCheats")) { com.armsx2.ui.patches.PatchManagerScreen(onBack = back) }
        AppRoute.TextureManager -> Ps2Panel(str("renderer.section.texturePacks")) { com.armsx2.ui.textures.TextureManagerScreen(onBack = back) }
        AppRoute.Arcade -> Ps2Panel(str("arcade.title")) { com.armsx2.ui.arcade.ArcadeScreen(onBack = back) }
        AppRoute.Achievements -> Ps2Panel(str("ra.title")) { com.armsx2.ui.achievements.AchievementsScreen(onBack = back) }
        AppRoute.Language -> Ps2Panel(str("app.language")) { com.armsx2.ui.language.LanguageScreen(onBack = back) }
        AppRoute.News -> Ps2Panel(str("news.title")) { com.armsx2.ui.news.NewsScreen(onBack = back) }
        AppRoute.Friends -> Ps2Panel(str("friends.title")) { com.armsx2.ui.friends.FriendsScreen(onBack = back) }
        AppRoute.RemotePlay -> Ps2Panel(str("remoteplay.title")) { com.armsx2.remoteplay.RemotePlayScreen(onBack = back) }
        AppRoute.About -> Ps2Panel(str("about.title")) { com.armsx2.ui.about.AboutScreen(onBack = back) }
    }
}

/** The library's icon screens (the Icon Museum, Online Icons, what Memory Card Covers are), over PS2 Mode. */
@Composable
private fun Ps2IconScreens(home: HomeViewModel) {
    val state = com.armsx2.ui.home.MemcardIconViewerState
    val titles = {
        home.state.value.allGames.mapNotNull { g ->
            g.serial?.uppercase()?.let { it to g.displayTitle(com.armsx2.EnglishTitles.enabled.value) }
        }.toMap()
    }
    if (state.open.value) com.armsx2.ui.home.MemcardIconViewer(onClose = { state.open.value = false }, titles = titles)
    if (state.info.value) com.armsx2.ui.home.MemcardCoversInfo(onClose = { state.info.value = false })
    if (state.online.value) com.armsx2.ui.home.OnlineIconsBrowser(onClose = { state.online.value = false }, librarySerials = { titles().keys })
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
