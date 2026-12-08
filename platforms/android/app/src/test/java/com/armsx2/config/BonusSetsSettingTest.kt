package com.armsx2.config

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * Achievements/BonusSets, off by default: the core leaves a game's bonus sets out when it loads the
 * game (rc_client_set_bonus_sets_enabled) unless the player turns them on. The switch takes every
 * path an RA option takes: the native INI, the stored JSON and the per-game override blob. A missed
 * path fails silently (the switch just turns itself back off), so each one is pinned here.
 */
class BonusSetsSettingTest {
    private val iniKey = "Achievements/BonusSets"

    private fun withBonusSets(on: Boolean, base: Settings = Settings()): Settings =
        base.copy(emuCore = base.emuCore.copy(achievements = base.emuCore.achievements.copy(bonusSets = on)))

    @Test
    fun offByDefaultLikeTheCore() {
        assertFalse(Settings().emuCore.achievements.bonusSets)
    }

    @Test
    fun writesAndReadsTheCoreKey() {
        assertEquals("true", withBonusSets(true).emittedKeys()[iniKey])
        assertEquals("false", withBonusSets(false).emittedKeys()[iniKey])
        assertTrue(Settings().readFromIni(mapOf(iniKey to "true")).emuCore.achievements.bonusSets)
        // A key the INI does not have leaves the current value alone.
        assertTrue(withBonusSets(true).readFromIni(emptyMap()).emuCore.achievements.bonusSets)
    }

    @Test
    fun roundTripsThroughStoredJson() {
        assertTrue(Settings.fromJson(withBonusSets(true).toJson()).emuCore.achievements.bonusSets)
        // Settings stored before the switch existed read as off, the default.
        val stored = Settings().toJson().apply { remove("achievementsBonusSets") }
        assertFalse(Settings.fromJson(stored).emuCore.achievements.bonusSets)
    }

    @Test
    fun perGameOverrideRoundTrips() {
        val global = Settings()
        val overrides = Settings.diff(global, withBonusSets(true, global))
        assertEquals(setOf("achievementsBonusSets"), overrides.keys().asSequence().toSet())
        assertTrue(Settings.merge(global, overrides).emuCore.achievements.bonusSets)
        // Putting a game back on the global RetroAchievements settings clears these keys.
        assertTrue("achievementsBonusSets" in Settings.ACHIEVEMENTS_KEYS)
    }
}
