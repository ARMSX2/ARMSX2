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

private fun openLogin(): FakeHost {
    val root = Files.createTempDirectory("armsx2-text").toFile()
    File(root, "bios").mkdirs()
    File(root, "bios/scph39001.bin").writeBytes(ByteArray(4 * 1024 * 1024))
    FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
    FakeCore.base["GameList/Paths"] = listOf(File(root, "games").apply { mkdirs() }.path)
    val host = FakeHost(root)
    host.onUi { UiNavigator.navigate(AppRoute.Achievements) }
    host.settle()
    return host
}

class LibraryLogoutTest {
    @Test
    fun logoutAndAccountChangeForgetThePreviousLibrary() {
        val host = openLogin()
        val library = com.armsx2.RaLibrary
        val prefs = MainActivityRuntime.prefs
        fun seed() {
            library.userName = "first"
            library.webApiKey = "dummy"
            library.retroPoints.longValue = 321
            prefs.edit().putLong("ra.retroPoints", 321).putLong("ra.lastLibrarySync", 10)
                .putLong("playtime.secs.TEST", 42).apply()
            com.armsx2.PlayTime.recordAchievements("TEST", 1, 0, 3)
        }
        fun checkReset() {
            assertEquals("", library.webApiKey)
            assertEquals(-1L, library.retroPoints.longValue)
            assertTrue(!prefs.contains("ra.retroPoints") && !prefs.contains("ra.lastLibrarySync"))
            assertEquals(null, com.armsx2.PlayTime.achievements("TEST"))
            assertEquals(42L, prefs.getLong("playtime.secs.TEST", 0))
        }
        val model = host.onUi {
            seed()
            com.armsx2.ui.achievements.AchievementsViewModel(android.app.Activity.application).apply {
                state.value = state.value.copy(loggedIn = true)
                logout()
            }
        }
        host.waitFor("logout") { !model.state.value.loggedIn }
        assertTrue(FakeCore.calls.contains("logoutAchievements()"))
        host.onUi {
            checkReset()
            assertEquals("", library.userName)
            seed()
            val first = library.accountSession
            library.finishSync(prefs) {
                library.userName = "second"
                "late result"
            }
            library.ifCurrent(first) { com.armsx2.PlayTime.recordAchievements("TEST", 1, 0, 3) }
            checkReset()
            assertEquals("second", library.userName)
        }
        host.exit()
    }
}

class LibraryKeyTest {
    @Test
    fun enterMaskedKeyByController() {
        // No username, so this test never requests a profile from the web API.
        FakeCore.achievementsJson = """{"loggedIn":true}"""
        val host = openLogin()
        fun selected() = host.onUi { com.armsx2.ui.settings.SettingsControllerNav.currentSelectedId() }
        repeat(6) { if (selected() != "ra.library.controlPanel") host.press(KeyEvent.KEYCODE_DPAD_DOWN) }
        assertEquals("ra.library.controlPanel", selected())
        host.press(KeyEvent.KEYCODE_DPAD_DOWN)
        assertEquals("ra.library.apiKey", selected())
        host.press(KeyEvent.KEYCODE_DPAD_DOWN)
        assertEquals("ra.library.sync", selected())
        host.press(host.confirm)
        assertEquals("", host.onUi { com.armsx2.RaLibrary.lastResult.value })
        host.press(KeyEvent.KEYCODE_DPAD_UP)
        host.press(host.confirm)
        host.press(host.confirm)
        assertEquals("•", host.onUi { LibraryKeyboard.displayText })
        host.hammer(KeyEvent.KEYCODE_DPAD_DOWN, 4)
        host.hammer(KeyEvent.KEYCODE_DPAD_RIGHT, 6)
        host.press(host.confirm)
        assertEquals("", host.onUi { LibraryKeyboard.text.value })
        assertEquals("1", com.armsx2.RaLibrary.webApiKey)
        host.press(KeyEvent.KEYCODE_DPAD_DOWN)
        assertEquals("ra.library.sync", selected())
        host.exit()
    }
}

class ControllerLoginTest {
    @Test
    fun signInByController() {
        val host = openLogin()
        fun typed() = host.onUi { LibraryKeyboard.text.value }
        fun selected() = host.onUi { com.armsx2.ui.settings.SettingsControllerNav.currentSelectedId() }
        fun enterDigit() {
            host.press(host.confirm)
            assertTrue(host.onUi { LibraryKeyboard.visible.value }, "no keyboard for ${selected()}")
            host.press(host.confirm)
            assertEquals("1", typed())
        }
        fun done() {
            host.hammer(KeyEvent.KEYCODE_DPAD_DOWN, 4)
            host.hammer(KeyEvent.KEYCODE_DPAD_RIGHT, 6)
            host.press(host.confirm)
            assertTrue(!host.onUi { LibraryKeyboard.visible.value })
        }
        repeat(5) { if (selected() != "ra.username") host.press(KeyEvent.KEYCODE_DPAD_DOWN) }
        assertEquals("ra.username", selected())
        enterDigit()
        assertTrue(!host.onUi { LibraryKeyboard.password.value })
        done()
        host.press(KeyEvent.KEYCODE_DPAD_DOWN)
        assertEquals("ra.password", selected())
        enterDigit()
        assertTrue(host.onUi { LibraryKeyboard.password.value })
        assertEquals("•", host.onUi { LibraryKeyboard.displayText })
        done()
        assertEquals("", typed(), "keyboard kept the password")
        host.press(KeyEvent.KEYCODE_DPAD_DOWN)
        assertEquals("ra.login", selected())
        host.press(host.confirm)
        host.waitFor("the sign-in request") { "loginAchievements(1,1)" in FakeCore.calls }
        host.exit()
    }
}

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
        host = openLogin()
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
