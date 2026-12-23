// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

import android.app.Application
import android.view.KeyEvent
import com.armsx2.config.FakeSharedPreferences
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.controls.ControllerManagerViewModel
import com.armsx2.ui.controls.ControllerSection
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

/** A hotkey waiting for its button takes every press of the controller, so it must not outlive the screen that asked. */
class HotkeyCaptureTest {
    private lateinit var controls: ControllerManagerViewModel

    @Before
    fun waitingForAButton() {
        MainActivityRuntime.prefs = FakeSharedPreferences()
        controls = ControllerManagerViewModel(Application())
        controls.setSection(ControllerSection.Hotkeys)
        controls.beginHotkeyCapture(ControllerMappings.SysHotkey.RESET_GAME)
        ControllerMappings.captureKeys.add(KeyEvent.KEYCODE_BUTTON_A)
        assertEquals(ControllerMappings.SysHotkey.RESET_GAME, ControllerMappings.captureHotkey.value)
    }

    @After
    fun done() = ControllerMappings.endHotkeyCapture()

    private fun assertNotWaiting() {
        assertNull(ControllerMappings.captureHotkey.value)
        assertTrue(ControllerMappings.captureKeys.isEmpty())
    }

    @Test
    fun leavingTheScreenEndsTheWait() {
        controls.cancelCapture()

        assertNotWaiting()
    }

    @Test
    fun anotherSectionOfTheScreenEndsTheWait() {
        controls.setSection(ControllerSection.Buttons)

        assertNotWaiting()
    }

    @Test
    fun theOtherPlayersButtonsEndTheWait() {
        controls.setPlayer(1)

        assertNotWaiting()
    }
}
