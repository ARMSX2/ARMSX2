// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class WipeoutFusionGaugesTest {
    private val duo = 896f
    private val thor = 1016f

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { v ->
        val race = arrayOf(
            Field.Speed to 812, Field.DialEnd to 1086, Field.Health to 40, Field.Capacity to 51, Field.Shown to 23, Field.Rank to 9, Field.Cars to 14,
            Field.Lap to 2, Field.Laps to 3, Field.LapTime to 29650, Field.LastLap to 39536, Field.BestLap to 39536, Field.Event to 4,
            Field.Scene to 1, Field.Nearby to 1,
        )
        for ((f, value) in race + values) v.values[f.ordinal] = value
    }

    /** The times of the first three laps, -1 for one that is not over. */
    private fun GamePanelFrame.laps(vararg ms: Int) = also { ms.copyInto(it.values, Field.Points.ordinal + 48) }

    private fun drawn(v: GamePanelFrame, height: Float = duo) = NotingPen(height).also { it.page(PanelGame.WipeoutFusion.gauges!!(), v) }

    // They cross from C++ as bare numbers.
    @Test fun theEmulatorPutsItsValuesWhereThePageLooks() {
        val path = "pcsx2/GamePanels/GamePanels.h"
        val header = File(generateSequence(File("").absoluteFile) { it.parentFile }.first { File(it, path).isFile }, path).readText()
        fun names(declaration: String) = header.substringAfter(declaration).substringAfter('{').substringBefore('}').lines()
            .map { it.substringBefore("//").trim().trimEnd(',') }.filter { it.isNotEmpty() }
        fun value(name: String) = header.substringAfter(" $name = ").substringBefore(';').substringBefore(',')
        assertEquals("48", value("WIPEOUT_LAPS"))
        assertEquals("3", value("WIPEOUT_MOST_LAPS"))
        assertEquals("101", value("WIPEOUT_GAUGE"))
        assertEquals("1 << 16", value("WIPEOUT_OUT"))
        assertEquals(listOf("None", "Place", "LapTime", "Ships", "Win", "Laps", "Time"), names("enum class WipeoutAim : s32"))
        assertEquals(listOf("Arcade = 1", "TimeTrial = 2", "Challenge = 3", "League = 4", "Zone = 9"), names("enum class WipeoutEvent : s32"))
        assertEquals(listOf("WIPEOUT_EAST", "WIPEOUT_NORTH", "WIPEOUT_WHO", "WIPEOUT_SHIP_SIZE"), names("enum WipeoutShip : u32"))
    }

    @Test fun aRaceHasPlaceLapAndTimes() {
        val pen = drawn(frame().laps(39536, -1, -1), thor)
        for (text in listOf("9", "14", "2", "3", "0:29.6", "lap 1", "0:39.53", "lap 2", "lap 3", "812", "40", "no weapon")) assertTrue(text, pen.has(text))
        assertFalse("the pilot is there before the start only", pen.has("carlos"))
        val start = drawn(frame(Field.Lap to 0, Field.LapTime to 0, Field.Pilot to 1).laps(-1, -1, -1))
        assertTrue(start.has("carlos"))
        assertFalse(start.has("lap 1"))
    }

    @Test fun theLatestLapsAreThere() {
        fun rows(height: Float, laps: Int, lap: Int, last: Int, vararg times: Int) =
            drawn(frame(Field.Laps to laps, Field.Lap to lap, Field.LastLap to last).laps(*times), height).texts.map { it.text }.filter { it.startsWith("lap ") }
        assertEquals(listOf("lap 1", "lap 2"), rows(duo, 3, 2, 39536, 39536, -1, -1))
        assertEquals("two are done, and there is room for two", listOf("lap 1", "lap 2"), rows(duo, 3, 3, 40000, 39536, 40000, -1))
        assertEquals(listOf("lap 2", "lap 3"), rows(duo, 4, 4, 41000, 39536, 40000, 41000))
        // The game has places for three, and the last one.
        assertEquals(listOf("lap 3", "lap 4"), rows(duo, 5, 5, 42000, 39536, 40000, 41000))
        assertEquals(listOf("lap 2", "lap 3", "lap 4"), rows(thor, 5, 5, 42000, 39536, 40000, 41000))
        assertEquals(listOf("lap 1", "lap 2"), rows(thor, 2, 1, -1, -1, -1, -1))
        assertTrue(drawn(frame(Field.Laps to 5, Field.Lap to 5, Field.LastLap to 42000).laps(39536, 40000, 41000)).has("0:42.00"))
    }

    @Test fun aTimeTrialHasTheNextMedal() {
        val trial = arrayOf(
            Field.Event to 2, Field.Shown to 20, Field.Laps to 0, Field.LapRecord to 38000, Field.BronzeTime to 45000, Field.SilverTime to 42000,
            Field.GoldTime to 39000,
        )
        fun medal(best: Int) = drawn(frame(*trial, Field.BestLap to best)).let { pen -> listOf("bronze", "silver", "gold").single(pen::has) }
        assertEquals("bronze", medal(-1))
        assertEquals("bronze", medal(45001))
        assertEquals("silver", medal(44000))
        assertEquals("gold", medal(39001))
        assertEquals("he has them all", "gold", medal(38500))
        val pen = drawn(frame(*trial, Field.BestLap to 44000))
        for (text in listOf("next medal", "0:42.0", "record", "0:38.00", "best", "0:44.00", "last")) assertTrue(text, pen.has(text))
        assertFalse(pen.has("position"))
    }

    @Test fun theZoneHasLevelScoreAndTimeLeft() {
        val pen = drawn(frame(Field.Event to 9, Field.Shown to 2, Field.Level to 7, Field.Score to 123456, Field.Factor to 4, Field.TimeLeft to 1847, Field.Lap to 3))
        for (text in listOf("level", "7", "score", "123456", "x4", "18.4", "2")) assertTrue(text, pen.has(text))
        assertFalse("there are none", pen.has("no weapon"))
    }

    @Test fun aChallengeSaysWhatItTakes() {
        fun challenge(aim: Int, medal: Int, count: Int, shown: Int = 23, laps: Int = 5) =
            drawn(frame(Field.Event to 3, Field.Aim to aim, Field.Medal to medal, Field.AimCount to count, Field.Shown to shown, Field.Laps to laps, Field.Lap to 0,
                Field.Eliminated to 6).laps(-1, -1, -1))
        fun has(pen: NotingPen, vararg texts: String) = texts.forEach { assertTrue(it, pen.has(it)) }
        has(challenge(1, 0, 5), "position", "bronze", "finish 5th")
        has(challenge(1, 1, 3), "silver", "finish 3rd")
        has(challenge(1, 2, 2), "gold", "finish 2nd")
        has(challenge(4, 2, 1), "gold", "finish 1st")
        has(challenge(2, 0, 41000, 20, 1), "next medal", "bronze", "0:41.0")
        has(challenge(3, 0, 1, 22), "eliminations", "6", "bronze", "1 ship")
        has(challenge(3, 1, 3, 22), "3 ships")
        has(challenge(5, 0, 1, 21, 0), "position", "1 lap")
        has(challenge(5, 2, 5, 21, 0), "gold", "5 laps")
        has(challenge(6, 1, 60000, 20, 0), "next medal", "silver", "1:00.0")
        assertFalse(challenge(3, 0, 1, 22).has("position"))
        for (aim in listOf(2, 6)) for (text in listOf("position", "laps", "lap")) assertFalse(text, challenge(aim, 0, 41000, 20, 1).has(text))
        assertFalse("without the game's display he has to see it before the start too", challenge(1, 0, 5).has("carlos"))
    }

    @Test fun aWeaponHasItsNameAndItsRounds() {
        val pen = drawn(frame(Field.Held to 5, Field.Clip to 3))
        assertFalse(pen.has("no weapon"))
        assertTrue(pen.has("3"))
        for (weapon in 1..27) assertFalse("$weapon", drawn(frame(Field.Held to weapon)).has("no weapon"))
        assertTrue("the last one in the game's list has no name", drawn(frame(Field.Held to 28)).has("no weapon"))
    }

    @Test fun theShieldWarns() {
        assertTrue(drawn(frame(Field.Health to 4)).has("critical"))
        assertTrue(drawn(frame(Field.Health to 6)).has("shield"))
    }

    @Test fun aTapOnTheCourseChangesTheView() {
        val gauges = PanelGame.WipeoutFusion.gauges!!()
        assertTrue(gauges.tapped(frame(), 400f, 400f))
        assertFalse("on the gauges", gauges.tapped(frame(), 1000f, 700f))
    }

    @Test fun theGamesDisplayStaysUntilItsShapesAreHere() {
        assertEquals(emptySet<Item>(), PanelGame.WipeoutFusion.gauges!!().draws(Pictures(emptyMap())))
    }
}
