// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.onboarding

import android.view.KeyEvent

/** What a controller's buttons are in the setup, where the direction keys move Android's own focus. */
internal object SetupKeys {
    /** The key that the page gets for [keyCode], or null for a button that does nothing here. */
    fun keyFor(keyCode: Int): Int? = when (keyCode) {
        KeyEvent.KEYCODE_BUTTON_A -> KeyEvent.KEYCODE_DPAD_CENTER
        in KeyEvent.KEYCODE_BUTTON_A..KeyEvent.KEYCODE_BUTTON_MODE, in KeyEvent.KEYCODE_BUTTON_1..KeyEvent.KEYCODE_BUTTON_16 -> null
        else -> keyCode
    }
}
