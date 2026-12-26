// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.config

import com.armsx2.navigation.SettingsCategory
import com.armsx2.ui.settingshub.resetCategory
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class FastForwardResolutionSettingTest {
    private val key = "EmuCore/GS/FastForwardNativeResolution"
    private val defaults = Settings()
    private val off = defaults.copy(frameLimit = defaults.frameLimit.copy(fastForwardNativeResolution = false))

    @Test
    fun existingInstallsKeepNativeResolutionUntilDisabled() {
        assertEquals("true", Settings.fromJson(JSONObject()).emittedKeys()[key])
        assertEquals("false", Settings.fromJson(off.toGlobalJson()).emittedKeys()[key])
        assertFalse(defaults.readFromIni(mapOf(key to "false")).frameLimit.fastForwardNativeResolution)
        assertTrue(off.resetCategory(SettingsCategory.Performance).frameLimit.fastForwardNativeResolution)
    }

    @Test
    fun gamesCanOverrideEitherGlobalChoiceOrInheritIt() {
        assertFalse(Settings.merge(off, JSONObject()).frameLimit.fastForwardNativeResolution)
        assertEquals("true", Settings.merge(off, Settings.diff(off, defaults)).emittedKeys()[key])
        assertEquals("false", Settings.merge(defaults, Settings.diff(defaults, off)).emittedKeys()[key])
    }
}
