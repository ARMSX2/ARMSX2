// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.settings

import com.armsx2.config.Settings
import com.armsx2.i18n.EN
import com.armsx2.navigation.SettingsCategory
import com.armsx2.ui.settingshub.SETTINGS_CATEGORY_FIELDS
import com.armsx2.ui.settingshub.SETTINGS_SEARCH_INDEX
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/** The game fixes a player switches by hand in the Fixes tab. */
class ManualFixesTest {
    @Test fun everyFixIsListedOnce() {
        val stored = Settings().toJson().keys().asSequence().filter { it.startsWith("gamefix") }.toSet()
        assertEquals(stored.sorted(), MANUAL_FIXES.map { it.field }.sorted())
    }

    @Test fun everyFixHasItsTextAndIsFoundBySearchAndReset() {
        for (fix in MANUAL_FIXES) {
            assertTrue(fix.label, fix.label in EN && "${fix.label}.desc" in EN)
            assertTrue(fix.label, SETTINGS_SEARCH_INDEX.any { it.text == fix.label && it.category == SettingsCategory.Advanced })
            assertTrue(fix.field, fix.field in SETTINGS_CATEGORY_FIELDS.getValue(SettingsCategory.Advanced))
        }
    }
}
