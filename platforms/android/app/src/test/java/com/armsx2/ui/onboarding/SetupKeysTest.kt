// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.onboarding

import android.view.KeyEvent
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class SetupKeysTest {
    @Test fun theConfirmButtonPressesTheControlWithTheFocus() {
        assertEquals(KeyEvent.KEYCODE_DPAD_CENTER, SetupKeys.keyFor(KeyEvent.KEYCODE_BUTTON_A))
    }

    @Test fun directionsAndTheKeysOfTheDeviceStayWhatTheyAre() {
        for (key in listOf(
            KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT,
            KeyEvent.KEYCODE_DPAD_CENTER, KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_TAB, KeyEvent.KEYCODE_BACK,
            KeyEvent.KEYCODE_VOLUME_UP,
        )) assertEquals(key, SetupKeys.keyFor(key))
    }

    // Android would make other keys of them, such as a space or a step back.
    @Test fun noOtherButtonDoesAnything() {
        for (key in listOf(
            KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_BUTTON_Y, KeyEvent.KEYCODE_BUTTON_L1,
            KeyEvent.KEYCODE_BUTTON_R2, KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_BUTTON_MODE, KeyEvent.KEYCODE_BUTTON_1,
            KeyEvent.KEYCODE_BUTTON_16,
        )) assertNull("$key", SetupKeys.keyFor(key))
    }
}
