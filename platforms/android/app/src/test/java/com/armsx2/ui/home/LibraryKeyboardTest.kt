// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.home

import com.armsx2.config.FakeSharedPreferences
import com.armsx2.runtime.MainActivityRuntime
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

/** When the on-screen keyboard hands over what was typed. */
class LibraryKeyboardTest {
    private val committed = ArrayList<String>()

    @Before fun freshStore() {
        MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
    }

    @After fun closed() = LibraryKeyboard.close()

    private fun type(text: String) = text.forEach { LibraryKeyboard.pressKey(it.toString()) }

    @Test fun doneHandsTheTextOverOnce() {
        LibraryKeyboard.open("", onDone = { committed += it })
        type("8.8.8.8")
        assertTrue(committed.isEmpty())
        LibraryKeyboard.pressKey(LibraryKeyboard.DONE)
        assertEquals(listOf("8.8.8.8"), committed)
        assertFalse(LibraryKeyboard.visible.value)
        LibraryKeyboard.submit()
        LibraryKeyboard.close()
        assertEquals(listOf("8.8.8.8"), committed)
    }

    @Test fun theSystemKeyboardsActionKeyHandsTheTextOverToo() {
        LibraryKeyboard.open("", systemKeyboard = true, onDone = { committed += it })
        assertTrue(LibraryKeyboard.useSystemIme.value)
        LibraryKeyboard.text.value = "Onimusha"
        LibraryKeyboard.submit()
        assertEquals(listOf("Onimusha"), committed)
        assertFalse(LibraryKeyboard.visible.value)
        // It was asked for this one entry only.
        assertFalse(LibraryKeyboard.useSystemIme.value)
    }

    @Test fun closingHandsNothingOver() {
        LibraryKeyboard.open("0.0.0.0", onDone = { committed += it })
        type("1")
        LibraryKeyboard.close()
        LibraryKeyboard.submit()
        // Nor does the next entry finish the one that was given up.
        LibraryKeyboard.open("")
        type("x")
        LibraryKeyboard.pressKey(LibraryKeyboard.DONE)
        assertTrue(committed.isEmpty())
    }

    @Test fun aSearchFollowsEveryKey() {
        val seen = ArrayList<String>()
        LibraryKeyboard.open("", { seen += it })
        type("ab")
        LibraryKeyboard.backspace()
        LibraryKeyboard.pressKey(LibraryKeyboard.DONE)
        assertEquals(listOf("a", "ab", "a"), seen)
    }

    @Test fun doneMayOpenTheKeyboardForTheNextField() {
        LibraryKeyboard.open("", onDone = { user ->
            committed += user
            LibraryKeyboard.open("", password = true, onDone = { committed += it })
        })
        type("me")
        LibraryKeyboard.pressKey(LibraryKeyboard.DONE)
        assertTrue(LibraryKeyboard.visible.value)
        type("secret")
        LibraryKeyboard.pressKey(LibraryKeyboard.DONE)
        assertEquals(listOf("me", "secret"), committed)
        assertFalse(LibraryKeyboard.visible.value)
    }
}
