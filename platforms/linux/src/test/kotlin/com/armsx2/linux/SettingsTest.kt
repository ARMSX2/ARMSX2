// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import com.armsx2.EmuState
import com.armsx2.GameInfo
import com.armsx2.config.ConfigStore
import com.armsx2.config.Settings
import com.armsx2.navigation.AppRoute
import com.armsx2.navigation.UiNavigator
import com.armsx2.ui.settings.SettingsControllerNav
import com.armsx2.ui.settingshub.SETTINGS_SEARCH_INDEX
import com.armsx2.ui.settingshub.available
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.bios.BiosManagerViewModel
import com.armsx2.ui.memorycards.MemoryCardItem
import com.armsx2.ui.memorycards.MemoryCardViewModel
import java.io.File
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

/** PCSX2.ini is the player's: the app reads it, and writes the keys he changed and no other. */
class SettingsTest {
    private fun base() = synchronized(FakeCore.base) { LinkedHashMap<String, List<String>>(FakeCore.base) }

    @Test
    fun settings() {
        val root = Files.createTempDirectory("armsx2-settings").toFile()
        val cards = File(root, "elsewhere/cards").apply { mkdirs() }
        File(root, "bios").mkdirs()
        File(root, "bios/scph39001.bin").writeBytes(ByteArray(4 * 1024 * 1024))
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        FakeCore.base["Folders/MemoryCards"] = listOf("elsewhere/cards")
        FakeCore.base["MemoryCards/Slot2_Enable"] = listOf("false")
        File(root, "bios/scph70004.bin").writeBytes(ByteArray(4 * 1024 * 1024))
        FakeCore.base["Filenames/BIOS"] = listOf("scph39001.bin")
        FakeCore.base["GameList/RecursivePaths"] = listOf("/games/one", "/games/two")
        FakeCore.base["GameList/Paths"] = listOf("/games/flat")
        // A per-game file as another program writes it, with a key the app does not know.
        val perGame = File(root, "gamesettings/SLUS-20312_BB3D833A.ini").apply { parentFile.mkdirs() }
        val perGameText = "[EmuCore/GS]\nupscale_multiplier = 3\nAspectRatio = 4:3\nMadeUpKey = 7\n\n[SPU2/Output]\nStandardVolume = 40\n"
        perGame.writeText(perGameText)

        val start = base()
        val host = FakeHost(root)
        host.settle()
        assertEquals(start, base(), "starting changed PCSX2.ini")

        // What the app shows is what the file says.
        host.onUi {
            val g = ConfigStore.loadGlobal()
            assertEquals(listOf<Any>("auto", 2f, 73, true, true, 3), listOf<Any>(g.output.renderer, g.output.upscaleFloat, g.audio.audioVolume, g.audio.audioMuted, g.audio.audioSwapChannels, g.output.aspectRatio))
            assertEquals(listOf("file:///games/one", "file:///games/two", "file:///games/flat"), MainActivityRuntime.romsDirs.value)
            assertEquals(cards, MainActivityRuntime.dataFolder(root.path, "memcards"))
            assertEquals(File(root, "bios/scph39001.bin").path, MainActivityRuntime.bios.value)
        }

        // One setting changed: one key.
        host.onUi { ConfigStore.saveGlobal(ConfigStore.loadGlobal().let { it.copy(cpu = it.cpu.copy(fastCDVD = true)) }) }
        host.settle()
        val changed = start + ("EmuCore/Speedhacks/fastCDVD" to listOf("true"))
        assertEquals<Map<String, List<String>>>(changed, base())

        // The game folders are a list each.
        host.onUi { MainActivityRuntime.setRomsDirs(listOf("file:///games/two", "file:///games/flat", "file:///new")) }
        host.settle()
        val folders = changed + ("GameList/RecursivePaths" to listOf("/games/two", "/new"))
        assertEquals<Map<String, List<String>>>(folders, base())

        // A memory card and a BIOS picked on their pages. The app hands both to the core past its settings model.
        val app = android.app.Activity.application
        host.onUi { MemoryCardViewModel(app).assign(2, MemoryCardItem(File(cards, "Other.ps2"), slot1 = false, slot2 = false, size = 0)) }
        host.settle()
        val card = folders + ("MemoryCards/Slot2_Enable" to listOf("true")) + ("MemoryCards/Slot2_Filename" to listOf("Other.ps2"))
        assertEquals<Map<String, List<String>>>(card, base())
        host.onUi { BiosManagerViewModel(app).select(File(root, "bios/scph70004.bin")) }
        host.settle()
        val moved = card + ("Filenames/BIOS" to listOf("scph70004.bin"))
        assertEquals<Map<String, List<String>>>(moved, base())

        // A launch with a per-game file: its values reach the core, PCSX2.ini and the file stay as they are.
        FakeCore.calls.clear()
        val game = GameInfo(uri = android.net.Uri.parse("file:///games/one/x.iso"), title = "X", serial = "SLUS-20312")
        host.onUi { MainActivityRuntime.launchGame("/games/one/x.iso", game) }
        host.waitFor("the game") { MainActivityRuntime.eState.value == EmuState.RUNNING && FakeCore.calls.any { it.startsWith("runVMThread") } }
        host.settle()
        val live = FakeCore.calls.toList()
        for (expected in listOf("renderUpscalemultiplier(3.0)", "renderAuto()", "setAudioVolume(40)", "setAudioMuted(true)", "setAudioSwapChannels(true)", "setAspectRatio(2)", "setNominalSpeed(100)"))
            assertTrue(expected in live, "$expected is not among ${live.filter { it.startsWith("render") || it.startsWith("set") }}")
        assertEquals(1, live.filter { it.startsWith("renderUpscalemultiplier") }.distinct().size, "the upscale went back and forth: $live")
        assertEquals<Map<String, List<String>>>(moved, base(), "a launch changed PCSX2.ini")
        assertTrue(live.none { it.startsWith("setBaseSetting") }, "a launch wrote to PCSX2.ini: ${live.filter { it.startsWith("setBaseSetting") }}")
        assertEquals(perGameText, perGame.readText())
        assertTrue(live.none { it.startsWith("gameIniPut") || it.startsWith("gameIniCommit") }, "a launch wrote the per-game file")

        // The player changes a setting for this game: the file is written with what it held, PCSX2.ini is not.
        FakeCore.calls.clear()
        host.onUi {
            val now = ConfigStore.resolveForGame("SLUS-20312")
            ConfigStore.saveOverrides("SLUS-20312", com.armsx2.config.Settings.diff(ConfigStore.loadGlobal(), now.copy(cpu = now.cpu.copy(eeCycleRate = 1))))
        }
        host.settle()
        val put = FakeCore.calls.filter { it.startsWith("gameIniPut") }
        for (expected in listOf("EmuCore/GS,upscale_multiplier,3.0", "EmuCore/GS,MadeUpKey,7", "EmuCore/Speedhacks,EECycleRate,1", "SPU2/Output,StandardVolume,40"))
            assertTrue("gameIniPut($expected)" in put, "$expected is not among $put")
        // Slot 2 inherits Other.ps2. Reject a duplicate before writing the game's INI.
        FakeCore.calls.clear()
        host.onUi {
            val vm = MemoryCardViewModel(app)
            vm.assignToGame(game, 1, MemoryCardItem(File(cards, "Other.ps2"), false, false, 0))
            assertTrue(vm.state.value.error != null, "mounted the inherited card twice")
        }
        host.settle()
        assertTrue(FakeCore.calls.none { it.startsWith("gameIniPut") || it.startsWith("gameIniCommit") })
        // A distinct memory card picked for this game alone is saved.
        FakeCore.calls.clear()
        host.onUi { MemoryCardViewModel(app).assignToGame(game, 1, MemoryCardItem(File(cards, "Game.ps2"), slot1 = false, slot2 = false, size = 0)) }
        host.settle()
        assertTrue("gameIniPut(MemoryCards,Slot1_Filename,Game.ps2)" in FakeCore.calls, "the card is not among ${FakeCore.calls.filter { it.startsWith("gameIniPut") }}")
        FakeCore.calls.clear()
        // An empty filename set by the host must survive an unrelated edit.
        host.onUi {
            val overrides = checkNotNull(ConfigStore.loadOverrides("SLUS-20312"))
            overrides.put("memoryCardSlot1Filename", "")
            ConfigStore.saveOverrides("SLUS-20312", overrides)
        }
        host.settle()
        assertTrue("gameIniPut(MemoryCards,Slot1_Filename,)" in FakeCore.calls, "the game file must retain an explicit empty filename")
        assertEquals<Map<String, List<String>>>(moved, base(), "a per-game setting changed PCSX2.ini")
        host.exit()
    }
}

class CardSlotsTest {
    @Test
    fun assignmentsRespectBothLayers() {
        val root = Files.createTempDirectory("armsx2-cards").toFile()
        val cards = File(root, "memcards").apply { mkdirs() }
        fun card(name: String) = MemoryCardItem(File(cards, name), false, false, 0)
        card("Mcd001.ps2").file.writeText("original")
        Files.createLink(card("Alias.ps2").file.toPath(), card("Mcd001.ps2").file.toPath())
        File(root, "bios").mkdirs()
        File(root, "bios/scph39001.bin").writeBytes(ByteArray(4 * 1024 * 1024))
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        FakeCore.base["GameList/Paths"] = listOf(File(root, "games").apply { mkdirs() }.path)
        val host = FakeHost(root)
        host.settle()
        val game = GameInfo(uri = android.net.Uri.parse("file:///games/one/x.iso"), title = "X", serial = "SLUS-20312")
        host.onUi {
            val app = android.app.Activity.application
            fun rejected(action: MemoryCardViewModel.() -> Unit) {
                val before = ConfigStore.loadGlobal()
                val overrides = ConfigStore.loadOverrides(game.settingsKey!!)?.toString()
                FakeCore.calls.clear()
                val vm = MemoryCardViewModel(app)
                vm.action()
                assertTrue(vm.state.value.error != null, "no warning for a duplicate card")
                assertEquals(before, ConfigStore.loadGlobal())
                assertEquals(overrides, ConfigStore.loadOverrides(game.settingsKey!!)?.toString())
                assertTrue(FakeCore.calls.none { it.startsWith("setBaseSetting") || it.startsWith("gameIniPut") })
            }
            rejected { assign(2, card("Mcd001.ps2")) }
            rejected { assign(2, card("Alias.ps2")) }
            rejected { assignToGame(game, 2, card("Alias.ps2")) }
            // Reverting a game override can also put an inherited card in both slots.
            val vm = MemoryCardViewModel(app)
            vm.assignToGame(game, 1, card("Game.ps2"))
            rejected { assign(2, card("Game.ps2")) }
            vm.assignToGame(game, 2, card("Mcd001.ps2"))
            assertEquals(null, vm.state.value.error)
            rejected { clearGameCard(game, 1) }
            vm.clearGameCard(game, 2)
            vm.clearGameCard(game, 1)
            val global = ConfigStore.loadGlobal()
            ConfigStore.saveGlobal(global.copy(system = global.system.copy(memoryCardSlot1Enabled = false)))
            vm.assign(2, card("Mcd001.ps2"))
            assertEquals(null, vm.state.value.error)
            assertEquals("Mcd001.ps2", ConfigStore.loadGlobal().system.memoryCardSlot2Filename)
        }
        host.exit()
    }
}

class CardControlsTest {
    @Test
    fun assignAndClearByController() {
        val root = Files.createTempDirectory("armsx2-card-controls").toFile()
        File(root, "bios").mkdirs()
        File(root, "bios/scph39001.bin").writeBytes(ByteArray(4 * 1024 * 1024))
        val cards = File(root, "memcards").apply { mkdirs() }
        val card = File(cards, "Game.ps2").apply { writeText("keep") }
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        FakeCore.base["GameList/Paths"] = listOf(File(root, "games").apply { mkdirs() }.path)
        val host = FakeHost(root)
        val game = GameInfo(uri = android.net.Uri.parse("file:///games/one/x.iso"), title = "X", serial = "SLUS-20312")
        val before = FakeCore.base.toMap()
        host.onUi { UiNavigator.navigate(AppRoute.MemoryCardManager(game)) }
        host.settle()
        fun choose(id: String) {
            assertTrue(host.onUi { SettingsControllerNav.selectById(id) }, "missing $id")
            host.settle()
            host.press(host.confirm)
        }
        fun firstSlot() = host.onUi { ConfigStore.resolveForGame(game.settingsKey).system.memoryCardSlot1Filename }
        choose("memcard.Game.ps2.slot1")
        assertEquals("Game.ps2", firstSlot())
        host.press(host.confirm) // Dismiss the assignment message.
        choose("memcard.Game.ps2.slot1.global")
        assertEquals("Mcd001.ps2", firstSlot())
        assertEquals(before, FakeCore.base.toMap())
        assertEquals("keep", card.readText())
        host.exit()
    }
}

class RelocatedFoldersTest {
    @Test fun coverProfilesAndCache() {
        val root = Files.createTempDirectory("armsx2-folders").toFile()
        val covers = File(root, "external/box art")
        val profiles = File(root, "library/controllers")
        val cache = File(root, "external/cache")
        fun marker(file: File) = file.apply { parentFile.mkdirs(); writeText("keep") }
        val cover = marker(File(covers, "custom/Test.png"))
        val compiled = marker(File(cache, "vu_jit/serial/block.bin"))
        val retained = listOf(
            marker(File(cache, "vu_jit/vuaot_tripped.txt")),
            marker(File(cache, "placement/serial.ini")),
            marker(File(cache, "ui/unrelated.txt")),
            marker(File(root, "cache/vu_jit/previous/block.bin")),
            marker(File(root, "cache/ui/unrelated.txt")),
            marker(File(root, "covers/custom/Test.png")),
            cover,
        )
        File(root, "bios").mkdirs()
        File(root, "bios/scph39001.bin").writeBytes(ByteArray(4 * 1024 * 1024))
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        FakeCore.base["GameList/Paths"] = listOf(File(root, "games").apply { mkdirs() }.path)
        FakeCore.base["Folders/Covers"] = listOf(covers.path)
        FakeCore.base["Folders/InputProfiles"] = listOf("library/controllers")
        FakeCore.base["Folders/Cache"] = listOf(cache.path)
        val before = FakeCore.base.toMap()
        val host = FakeHost(root)
        host.settle()
        val app = android.app.Activity.application
        assertEquals(cover, com.armsx2.CustomCovers.loadAll(app)["test"])
        assertEquals(profiles, MainActivityRuntime.inputProfilesDir())
        assertTrue(profiles.isDirectory)
        assertTrue(app.cacheDir.toPath().startsWith(cache.toPath()))
        val fonts = cache.walk().single { it.name == "fonts.conf" }
        val temporary = marker(File(app.cacheDir, "temp"))
        host.onUi { UiNavigator.navigate(AppRoute.Settings(com.armsx2.navigation.SettingsCategory.General)) }
        host.settle()
        val androidOnly = setOf(
            "secondScreen.label", "secondScreen.swap", "tvmode.label", "app.blockHome", "app.bootLogo",
            "app.launcherRotation", "app.menuSfx", "perf.adpf.label", "perf.sustainedPerformance.label",
        )
        val settings = host.onUi { com.armsx2.ui.InGameOverlay.settingsState.value }
        val results = SETTINGS_SEARCH_INDEX.filter { it.available(settings, stopped = true) }.map { it.text }
        assertTrue("app.theme" in results)
        assertEquals(emptySet(), results.intersect(androidOnly))
        assertTrue(host.onUi { !SettingsControllerNav.selectByLabel("Second screen panel") })
        HostBridge.panel(true, -1f, -1f, false)
        host.settle()
        val panel = SETTINGS_SEARCH_INDEX.single { it.text == "secondScreen.label" }
        assertTrue(host.onUi { SettingsControllerNav.selectByLabel("Second screen panel") })
        host.settle()
        host.press(host.confirm)
        assertTrue(MainActivityRuntime.prefs.getBoolean("secondScreen.enabled", false))
        assertTrue(host.onUi { panel.available(settings, stopped = true) })
        HostBridge.panel(false, -1f, -1f, false)
        host.settle()
        assertTrue(host.onUi { !panel.available(settings, stopped = true) })
        assertTrue(host.onUi { !SettingsControllerNav.selectByLabel("Second screen panel") })
        for (id in listOf("section.Maintenance", "app.clearCache")) {
            assertTrue(host.onUi { SettingsControllerNav.selectById(id) }, "missing $id")
            host.settle()
            host.press(host.confirm)
        }
        host.waitFor("cache cleanup") { !temporary.exists() && !compiled.exists() }
        retained.forEach { assertEquals("keep", it.readText(), it.path) }
        assertTrue(fonts.isFile)
        assertEquals(before, FakeCore.base.toMap())
        host.exit()
    }
}
