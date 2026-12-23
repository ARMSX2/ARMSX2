// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui

import com.armsx2.config.ConfigStore
import com.armsx2.config.FakeSharedPreferences
import com.armsx2.config.Settings
import com.armsx2.config.SettingsScope
import com.armsx2.runtime.MainActivityRuntime
import org.json.JSONObject
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Before
import org.junit.Test

/** What the settings screens show after the store itself changed: a Reset, a game database switch, Reset tuning. */
class StoredChangeTest {
    private val game = "SCUS-97472"
    private val other = "SCUS-97481"

    @Before
    fun freshStore() {
        MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
        ConfigStore.saveGlobal(ConfigStore.loadGlobal())
        ConfigStore.saveOverrides(game, JSONObject().put("audioVolume", 40))
    }

    @After
    fun globalAgain() = show(null)

    private fun show(serial: String?) {
        InGameOverlay.currentSerial.value = serial
        InGameOverlay.settingsScope.value = if (serial == null) SettingsScope.Global else SettingsScope.Game
        InGameOverlay.settingsState.value = ConfigStore.resolveForDisplay(serial)
    }

    private val shownVolume get() = InGameOverlay.settingsState.value.audio.audioVolume

    @Test
    fun theScreenOfThatGameShowsWhatIsStoredNow() {
        show(game)
        assertEquals(40, shownVolume)

        ConfigStore.clearOverrides(game)
        InGameOverlay.applyStored(game)

        assertEquals(Settings().audio.audioVolume, shownVolume)
        assertEquals(null, ConfigStore.loadOverrides(game))
    }

    @Test
    fun theGlobalScreenShowsANewGlobalValue() {
        show(null)

        ConfigStore.saveGlobal(ConfigStore.loadGlobal().let { it.copy(audio = it.audio.copy(audioVolume = 60)) })
        InGameOverlay.applyStored(null)

        assertEquals(60, shownVolume)
    }

    @Test
    fun aScreenOfOtherSettingsKeepsWhatItShows() {
        for (shown in listOf(null, other)) {
            show(shown)
            val before = InGameOverlay.settingsState.value

            InGameOverlay.applyStored(game)

            assertEquals(before, InGameOverlay.settingsState.value)
        }
        show(game)
        InGameOverlay.applyStored(null)
        assertEquals(40, shownVolume)
    }
}
