// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.view.InputDevice
import android.view.KeyEvent
import com.armsx2.navigation.AppRoute
import com.armsx2.navigation.UiNavigator
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.home.LibraryKeyboard
import java.io.File
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

/** Text fields take the app's on-screen keyboard and a real one, and short messages show where the player looks. */
class TextTest {
    private lateinit var host: FakeHost
    private fun typed() = host.onUi { LibraryKeyboard.text.value }

    private fun keyboard(key: Int) {
        for (down in listOf(true, false)) HostBridge.onKey(0, InputDevice.SOURCE_KEYBOARD, key, 0, down, 0)
        host.settle()
    }

    @Test
    fun typing() {
        val root = Files.createTempDirectory("armsx2-text").toFile()
        File(root, "bios").mkdirs()
        File(root, "bios/scph39001.bin").writeBytes(ByteArray(4 * 1024 * 1024))
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        FakeCore.base["GameList/Paths"] = listOf(File(root, "games").apply { mkdirs() }.path)
        host = FakeHost(root)
        host.onUi { UiNavigator.navigate(AppRoute.Achievements) }
        host.settle()
        host.picture("text-1-page")
        // A web link: nothing here opens it, so its address is shown.
        host.touch(640f, 631f)
        host.picture("text-1b-link")
        assertTrue("retroachievements.org" in host.onUi { Toasts.text.value }.orEmpty(), "the link showed nothing")
        host.touch(640f, 262f)
        assertTrue(host.onUi { LibraryKeyboard.visible.value }, "the field did not bring up the keyboard")
        host.picture("text-2-field")
        host.press(host.confirm)
        assertEquals("1", typed())
        HostBridge.onText("ab")
        host.settle()
        assertEquals("1ab", typed())
        keyboard(KeyEvent.KEYCODE_DEL)
        assertEquals("1a", typed())
        host.picture("text-3-typed")
        host.onUi { android.widget.Toast.makeText(android.app.Activity.application, "Saved to slot 1", 0).show() }
        host.settle()
        host.picture("text-4-message")
        assertTrue(FakeCore.calls.none { it.startsWith("osdMessage") })
        keyboard(KeyEvent.KEYCODE_ENTER)
        assertTrue(!host.onUi { LibraryKeyboard.visible.value }, "Enter did not finish the text")
        assertEquals("1a", typed())
        host.exit()
    }
}
