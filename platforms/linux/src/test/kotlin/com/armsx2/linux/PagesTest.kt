// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.view.KeyEvent
import com.armsx2.EmuState
import com.armsx2.navigation.AppRoute
import com.armsx2.navigation.UiNavigator
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.InGameScreen
import com.armsx2.ui.WindowImpl
import com.armsx2.ui.emulation.EmulationMenuInputController
import com.armsx2.ui.emulation.EmulationMenuTab
import com.armsx2.navigation.SettingsCategory
import java.io.File
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

/** Opens every page the Linux build offers and goes down it with the controller: none may throw. */
class PagesTest {
    private lateinit var host: FakeHost
    private val broken = ArrayList<String>()

    /** Opens a page, looks at it, goes down it, and notes what it threw. */
    private fun visit(name: String, open: () -> Unit) {
        val before = host.problems.size
        host.onUi(open)
        runCatching { host.settle() }
        host.picture("page-$name")
        host.hammer(KeyEvent.KEYCODE_DPAD_DOWN, 45)
        runCatching { host.settle() }
        host.problems.drop(before).firstOrNull()?.let { broken += "$name: $it" }
        host.problems.clear()
    }

    @Test
    fun pages() {
        val root = Files.createTempDirectory("armsx2-pages").toFile()
        val games = File(root, "games").apply { mkdirs() }
        File(games, "SLUS-20312 Final Fantasy X.iso").writeBytes(ByteArray(4096))
        File(root, "bios").mkdirs()
        File(root, "bios/scph39001.bin").writeBytes(ByteArray(4 * 1024 * 1024))
        File(root, "memcards").mkdirs()
        File(root, "memcards/Mcd001.ps2").writeBytes(ByteArray(8650752))
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        FakeCore.base["GameList/RecursivePaths"] = listOf(games.path)
        FakeCore.base["Filenames/BIOS"] = listOf("scph39001.bin")
        host = FakeHost(root)
        host.waitFor("the game") { host.onUi { (MainActivityRuntime.prefs.getString("gamesCache", "") ?: "").contains("\"uri\"") } }

        // By touch: the menu button, then the page beside the open drawer closes it.
        host.touch(66f, 58f)
        assertTrue(host.onUi { UiNavigator.drawerOpen.value }, "a touch on the menu button did not open the drawer")
        host.touch(1000f, 600f)
        assertFalse(host.onUi { UiNavigator.drawerOpen.value })

        val left = listOf(SettingsCategory.Controls, SettingsCategory.Hotkeys, SettingsCategory.Skins, SettingsCategory.Underclocking, SettingsCategory.Info, SettingsCategory.About)
        for (c in SettingsCategory.entries - left) visit("settings-$c") { UiNavigator.navigate(AppRoute.Settings(c)) }
        for ((name, r) in listOf(
            "bios" to AppRoute.BiosManager(), "memorycards" to AppRoute.MemoryCardManager(), "saves" to AppRoute.SaveManager(), "patches" to AppRoute.PatchManager,
            "textures" to AppRoute.TextureManager, "arcade" to AppRoute.Arcade, "achievements" to AppRoute.Achievements, "language" to AppRoute.Language, "news" to AppRoute.News, "about" to AppRoute.About,
        )) visit(name) { UiNavigator.navigate(r) }

        host.onUi { UiNavigator.home() }
        host.settle()
        host.press(KeyEvent.KEYCODE_DPAD_RIGHT)
        host.press(host.confirm)
        host.waitFor("the game to run") { MainActivityRuntime.eState.value == EmuState.RUNNING && !FakeCore.visible }
        for (t in EmulationMenuTab.shown) visit("pause-$t") { EmulationMenuInputController.open(t) }
        for (s in listOf(InGameScreen.Settings, InGameScreen.Achievements, InGameScreen.Memcard, InGameScreen.Patches, InGameScreen.Textures, InGameScreen.SaveState, InGameScreen.LoadState))
            visit("ingame-$s") { WindowImpl.openInGameScreen(s) }
        assertEquals(emptyList(), broken)
        host.exit()
    }
}
