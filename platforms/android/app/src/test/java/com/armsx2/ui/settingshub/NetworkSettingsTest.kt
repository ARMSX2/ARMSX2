// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.settingshub

import com.armsx2.config.Settings
import com.armsx2.i18n.I18n
import com.armsx2.navigation.SettingsCategory
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class NetworkSettingsTest {
    /** The names players know it by, from older versions and from PCSX2. */
    @Test fun theNetworkModeIsFoundByItsOldNames() {
        val mode = SETTINGS_SEARCH_INDEX.single { it.text == "network.ps2Mode" }
        assertEquals(SettingsCategory.Network, mode.category)
        assertTrue(mode.available(Settings(), stopped = true))
        assertTrue(mode.available(Settings(), stopped = false))
        val words = (listOf(mode.text) + mode.aliases).joinToString(" ") { I18n.get(it) }
        for (name in listOf("Ethernet API", "Sockets", "DEV9", "LAN")) assertTrue(name, name in words)
    }

    @Test fun resetKnowsOnlyFieldsThatExist() {
        val stored = Settings().toJson()
        for (field in SETTINGS_CATEGORY_FIELDS.getValue(SettingsCategory.Network)) assertTrue(field, stored.has(field))
    }
}
