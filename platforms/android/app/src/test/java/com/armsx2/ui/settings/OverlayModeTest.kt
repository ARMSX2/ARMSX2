// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.settings

import com.armsx2.config.FakeSharedPreferences
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.InGameOverlay
import com.armsx2.ui.settingshub.SETTINGS_SEARCH_INDEX
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/** The Full / Minimal / Custom / Off choice that All Settings shares with the in-game menu. */
class OverlayModeTest {
    @Test
    fun theStoredModeIsReadBeforeAnyGameStarts() {
        MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
        MainActivityRuntime.prefs.edit().putString("ui.osdMode", "Off").apply()
        InGameOverlay.ensureOsdLoaded()
        assertEquals(InGameOverlay.OsdMode.Off, InGameOverlay.osdMode.value)
    }

    @Test
    fun searchingForAHiddenStatLeadsToTheMode() {
        val mode = "overlay.master.label"
        assertTrue(SETTINGS_SEARCH_INDEX.any { it.text == mode && it.sections.isEmpty() })
        // These work in every mode, so their rows are always there to jump to.
        val always = setOf("onScreenNotifications", "fastForwardPopups", "freeSoftwareNotice")
        val stats = SETTINGS_SEARCH_INDEX.filter {
            it.text.startsWith("overlay.toggle.") && it.text.removePrefix("overlay.toggle.") !in always
        }
        assertEquals(13, stats.size)
        stats.forEach { assertEquals(it.text, listOf(mode), it.sections) }
    }
}
