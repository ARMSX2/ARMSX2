// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.config

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class SettingsScopeTest {
    @Test
    fun oldVsyncChoicesDoNotBecomeOverrides() {
        for (scope in SettingsScope.entries) {
            for (choice in listOf(true, false, null)) {
                val original = JSONObject().put("vsyncQueueSize", 0).put("other", 3)
                if (choice != null) original.put("vsyncEnable", choice)
                val values = scope.filterStored(original)
                assertFalse(values.has("vsyncEnable"))
                assertEquals(0, values.getInt("vsyncQueueSize"))
                assertEquals(3, values.getInt("other"))
                assertEquals(choice != null, original.has("vsyncEnable"))
            }
        }
    }

    @Test
    fun explicitPacingSurvivesOnlyInGameScope() {
        for (choice in listOf(true, false)) {
            val original = JSONObject().put("dynamicPacing", choice).put("vsyncEnable", true)
            assertEquals(0, SettingsScope.Global.filterStored(original).length())
            val game = SettingsScope.Game.filterStored(original)
            assertEquals(choice, game.getBoolean("dynamicPacing"))
            assertEquals(1, game.length())
        }
        assertTrue(SettingsScope.Game.filterStored(JSONObject()).length() == 0)
    }
}
