// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import com.armsx2.EmuState
import com.armsx2.GameInfo
import com.armsx2.config.ConfigStore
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
        // So is a memory card picked for this game alone.
        FakeCore.calls.clear()
        host.onUi { MemoryCardViewModel(app).assignToGame(game, 1, MemoryCardItem(File(cards, "Other.ps2"), slot1 = false, slot2 = false, size = 0)) }
        host.settle()
        assertTrue("gameIniPut(MemoryCards,Slot1_Filename,Other.ps2)" in FakeCore.calls, "the card is not among ${FakeCore.calls.filter { it.startsWith("gameIniPut") }}")
        assertEquals<Map<String, List<String>>>(moved, base(), "a per-game setting changed PCSX2.ini")
        host.exit()
    }
}
