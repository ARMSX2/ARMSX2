// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.common

import com.armsx2.config.FakeSharedPreferences
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.home.LibraryKeyboard
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

/** When "Save as" in the shader parameter editor has a name to save under. */
class ShaderPresetNameTest {
    @Before fun editorWithOneChange() {
        MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
        ShaderParamsEditor.open("/shaders/crt.slangp", mapOf("GAMMA" to 2.2f), onChange = {}, onPresetSaved = {})
        ShaderParamsEditor.beginSave()
    }

    @After fun closed() {
        ShaderParamsEditor.close()
        LibraryKeyboard.close()
    }

    private fun type(text: String) = text.forEach { LibraryKeyboard.pressKey(it.toString()) }

    @Test fun doneSavesUnderTheTypedName() {
        type(" crt")
        assertNull(ShaderParamsEditor.nameToSave)
        LibraryKeyboard.pressKey(LibraryKeyboard.DONE)
        assertEquals("crt", ShaderParamsEditor.nameToSave)
    }

    @Test fun backingOutOfTheKeyboardSavesNothing() {
        type("crt")
        LibraryKeyboard.close()
        assertNull(ShaderParamsEditor.nameToSave)
        assertTrue(ShaderParamsEditor.visible)
    }

    @Test fun anEmptyNameSavesNothing() {
        LibraryKeyboard.pressKey(LibraryKeyboard.DONE)
        assertNull(ShaderParamsEditor.nameToSave)
    }

    @Test fun closingTheEditorTakesItsKeyboardAndNameWithIt() {
        type("crt")
        ShaderParamsEditor.close()
        assertFalse(LibraryKeyboard.visible.value)
        assertNull(ShaderParamsEditor.nameToSave)

        editorWithOneChange()
        type("crt")
        LibraryKeyboard.pressKey(LibraryKeyboard.DONE)
        ShaderParamsEditor.close()
        assertNull(ShaderParamsEditor.nameToSave)
    }

    @Test fun aSearchBehindTheEditorKeepsItsKeyboard() {
        ShaderParamsEditor.close()
        LibraryKeyboard.open("")
        ShaderParamsEditor.close()
        assertTrue(LibraryKeyboard.visible.value)
    }
}
