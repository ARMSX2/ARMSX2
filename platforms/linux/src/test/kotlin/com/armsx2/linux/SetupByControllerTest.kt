// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.view.KeyEvent
import com.armsx2.runtime.MainActivityRuntime
import java.io.File
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

/** With nothing set up, the controller alone gets through setup: a BIOS and a games folder picked in the file list. */
class SetupByControllerTest {
    private lateinit var host: FakeHost
    private var step = 0
    private fun selected() = host.onUi { com.armsx2.ui.settings.SettingsControllerNav.currentSelectedId() }
    private fun picture(name: String) = host.picture("setup-%02d-%s".format(++step, name))

    /** Goes down the file list to line [id] and confirms it. */
    private fun pick(id: String) {
        val seen = ArrayList<String?>()
        repeat(40) {
            if (selected() == id) return host.press(host.confirm)
            seen += selected()
            host.press(KeyEvent.KEYCODE_DPAD_DOWN)
        }
        picture("lost")
        error("never reached $id, went over $seen")
    }

    private fun down() = host.press(KeyEvent.KEYCODE_DPAD_DOWN)
    private fun confirm() = host.press(host.confirm)

    /** From the list of places into [drive], then [folder] in it, and takes that. */
    private fun pickFolder(drive: File, folder: String) {
        host.waitFor("the file list") { selected()?.startsWith("files:") == true }
        pick("files:/" + host.onUi { FilePicker.places() }.indexOf(drive))
        host.waitFor("the drive's folders") { selected()?.startsWith("files:${drive.path}/") == true }
        pick("files:${drive.path}/" + drive.list()!!.filter { !it.startsWith(".") }.sorted().indexOf(folder))
        host.waitFor("the folder") { selected()?.startsWith("files:${drive.path}/$folder/") == true }
        picture("folder-$folder")
        pick("files:${drive.path}/$folder/this")
    }

    @Test
    fun setUp() {
        val root = Files.createTempDirectory("armsx2-setup").toFile()
        val drive = File(root, "drive")
        File(drive, "bios").mkdirs()
        File(drive, "bios/scph39001.bin").writeBytes(ByteArray(4 * 1024 * 1024))
        File(drive, "ps2").mkdirs()
        File(drive, "ps2/SLUS-20312 Final Fantasy X.iso").writeBytes(ByteArray(4096))
        System.setProperty("user.home", drive.path)
        FakeCore.base["UI/SetupWizardIncomplete"] = listOf("true")
        host = FakeHost(root)
        host.settle()
        picture("welcome")
        assertTrue(!host.onUi { MainActivityRuntime.setupComplete.value })
        fun tilt(id: Int) {
            HostBridge.onAxes(id, 0f, 1f, 0f, 0f, 0f, 0f, 0f, 0f)
            host.settle()
            assertTrue(host.onUi { LinuxInput.setupFocus() != null }, "First tilt from controller $id should focus Next")
        }
        tilt(3)
        // Unplug while holding down. A replacement may reuse the same device ID.
        HostBridge.onDevice(3, "", 0, 0, false, false)
        HostBridge.onDevice(3, "Test pad", 0x45e, 0x28e, false, true)
        host.onUi { LinuxInput.focus.clearFocus(force = true) }
        tilt(3)
        HostBridge.onDevice(4, "Second pad", 0x45e, 0x28e, false, true)
        host.onUi { LinuxInput.focus.clearFocus(force = true) }
        tilt(4)
        HostBridge.onDevice(4, "", 0, 0, false, false)
        HostBridge.onAxes(3, 0f, 0f, 0f, 0f, 0f, 0f, 0f, 0f)
        host.onUi { LinuxInput.focus.clearFocus(force = true) }
        down()
        picture("welcome-next")
        confirm()
        picture("bios")
        down()
        confirm()
        picture("places")
        pickFolder(drive, "bios")
        host.waitFor("the BIOS") { host.onUi { MainActivityRuntime.bios.value } != null }
        host.settle()
        picture("bios-found")
        // Next is at the right end of the bottom row.
        fun nextPage(name: String) { repeat(6) { down() }; host.press(KeyEvent.KEYCODE_DPAD_RIGHT); confirm(); picture(name) }
        nextPage("games")
        down()
        picture("games-first")
        confirm()
        pickFolder(drive, "ps2")
        host.settle()
        picture("games-found")
        nextPage("performance")
        nextPage("ready")
        assertEquals(listOf("true"), FakeCore.base["UI/SetupWizardIncomplete"])
        nextPage("library")
        assertTrue(host.onUi { MainActivityRuntime.setupComplete.value })
        assertEquals<Map<String, List<String>>>(
            mapOf(
                "UI/SetupWizardIncomplete" to listOf("false"),
                "Filenames/BIOS" to listOf("scph39001.bin"),
                "GameList/RecursivePaths" to listOf(File(drive, "ps2").path),
            ), FakeCore.base,
        )
        assertTrue(File(root, "bios/scph39001.bin").isFile, "the BIOS was not copied")
        assertTrue(!host.onUi { com.armsx2.navigation.UiNavigator.drawerOpen.value })

        // The drawer opens setup again. The way out leads through its pages, with nothing changed.
        val before = LinkedHashMap<String, List<String>>(FakeCore.base)
        host.press(host.back)
        pick("drawer.games.overflow.setup")
        assertTrue(host.onUi { MainActivityRuntime.setupEditorVisible.value })
        picture("again")
        for (name in listOf("again-games", "again-performance", "again-ready", "again-library")) nextPage(name)
        assertTrue(!host.onUi { MainActivityRuntime.setupEditorVisible.value })
        assertEquals<Map<String, List<String>>>(before, FakeCore.base)
        host.exit()
    }
}
