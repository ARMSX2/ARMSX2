// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.config

import com.armsx2.navigation.SettingsCategory
import com.armsx2.ui.settingshub.resetCategory
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Test

class FastForwardResolutionSettingTest {
    private val key = "EmuCore/GS/FastForwardResolution"
    private val defaults = Settings()
    private fun withMode(mode: Int) = defaults.copy(frameLimit = defaults.frameLimit.copy(fastForwardResolution = mode))

    @Test
    fun defaultAndResetMatchTheCore() {
        assertEquals("2", Settings.fromJson(JSONObject()).emittedKeys()[key])
        assertEquals("2", defaults.readFromIni(mapOf(key to "7")).emittedKeys()[key])
        assertEquals("2", withMode(Settings.FF_KEEP).resetCategory(SettingsCategory.Performance).emittedKeys()[key])
    }

    @Test
    fun allModesRoundTripAndCanOverrideOrInheritTheGlobalChoice() {
        for (mode in Settings.FF_AUTO..Settings.FF_NATIVE) {
            val global = withMode(mode)
            assertEquals(mode.toString(), Settings.fromJson(global.toGlobalJson()).emittedKeys()[key])
            assertEquals(mode, defaults.readFromIni(mapOf(key to mode.toString())).frameLimit.fastForwardResolution)
            assertEquals(mode, Settings.merge(global, JSONObject()).frameLimit.fastForwardResolution)
            for (game in Settings.FF_AUTO..Settings.FF_NATIVE) {
                val diff = Settings.diff(global, withMode(game))
                assertEquals(game != mode, diff.has("fastForwardResolution"))
                assertEquals(game.toString(), Settings.merge(global, diff).emittedKeys()[key])
            }
        }
    }
}
