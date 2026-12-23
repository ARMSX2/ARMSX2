// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.settings

import com.armsx2.config.Settings
import com.armsx2.i18n.EN
import com.armsx2.navigation.SettingsCategory
import com.armsx2.ui.settingshub.SETTINGS_CATEGORY_FIELDS
import com.armsx2.ui.settingshub.SETTINGS_SEARCH_INDEX
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** The game fixes a player switches by hand in the Fixes tab. */
class ManualFixesTest {
    private fun settings(gameDbFixes: Boolean) =
        Settings().let { it.copy(emuCore = it.emuCore.copy(enableGameFixes = gameDbFixes)) }

    /** The stored settings that differ between the two. */
    private fun changed(before: Settings, after: Settings): Set<String> {
        val a = before.toJson()
        val b = after.toJson()
        return b.keys().asSequence().filter { a.get(it).toString() != b.get(it).toString() }.toSet()
    }

    @Test fun switchingAFixChangesThatFixAndLeavesGameDbFixesAsThePlayerSetIt() {
        for (gameDbFixes in listOf(false, true)) for (fix in MANUAL_FIXES) {
            val before = settings(gameDbFixes)
            assertFalse(fix.field, fix.isOn(before.emuCore))
            val on = fix.set(before, true)
            assertTrue(fix.field, fix.isOn(on.emuCore))
            assertEquals(setOf(fix.field), changed(before, on))
            assertEquals(before, fix.set(on, false))
        }
    }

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
