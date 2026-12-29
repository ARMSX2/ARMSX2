// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.RaceText.NO_GAP
import com.armsx2.gamepanel.RaceText.NO_TIME
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.util.Locale

class RaceTextTest {
    /** A race with the player's car first and the others this far from it, in hundredths of a metre. */
    private fun race(vararg gaps: Int) = GamePanelFrame().apply {
        values[Field.Nearby.ordinal] = gaps.size + 1
        gaps.forEachIndexed { i, gap -> values[Field.Points.ordinal + 2 * (i + 1) + 1] = gap }
    }

    @Test fun timesAreWrittenAsInTheGame() {
        assertEquals("0'00.000", RaceText.time(0))
        assertEquals("0'08.400", RaceText.time(8400))
        assertEquals("0'59.999", RaceText.time(59_999))
        assertEquals("1'00.000", RaceText.time(60_000))
        assertEquals("4'01.377", RaceText.time(241_377))
        assertEquals("61'01.001", RaceText.time(3_661_001))
    }

    @Test fun aTimeThatIsNotSetYetIsDashes() = assertEquals("-'--.---", RaceText.time(NO_TIME))

    @Test fun timesKeepTheirDigitsInEveryLanguage() {
        val before = Locale.getDefault()
        try {
            for (language in listOf("ar", "fa", "de")) {
                Locale.setDefault(Locale.forLanguageTag(language))
                assertEquals(language, "1'02.345", RaceText.time(62_345))
            }
        } finally {
            Locale.setDefault(before)
        }
    }

    @Test fun gapsAreToTheNearestMetre() {
        assertEquals("0 m", RaceText.gap(49))
        assertEquals("1 m", RaceText.gap(50))
        assertEquals("31 m", RaceText.gap(3149))
        assertEquals("32 m", RaceText.gap(-3150))
        assertEquals("1399 m", RaceText.gap(139_920))
        assertEquals("—", RaceText.gap(NO_GAP))
    }

    @Test fun theNearestCarOnEachSideCounts() {
        val v = race(12_000, -4_000, 500, -90_000)
        assertEquals(500, RaceText.ahead(v))
        assertEquals(-4_000, RaceText.behind(v))
    }

    @Test fun theFirstAndTheLastCarHaveNobodyOnOneSide() {
        assertEquals(NO_GAP, RaceText.ahead(race(-1, -200)))
        assertEquals(NO_GAP, RaceText.behind(race(1, 200)))
        assertEquals(NO_GAP, RaceText.ahead(race()))
        assertEquals(NO_GAP, RaceText.behind(race()))
    }

    @Test fun aCarWithoutAGapIsPassedOver() {
        assertEquals(700, RaceText.ahead(race(NO_GAP, 700)))
        assertEquals(NO_GAP, RaceText.behind(race(NO_GAP, 700)))
        assertEquals(NO_GAP, RaceText.ahead(race(NO_GAP, NO_GAP)))
    }

    @Test fun reverseIsALetter() {
        assertEquals("R", RaceText.gear(0))
        assertEquals("1", RaceText.gear(1))
        assertEquals("6", RaceText.gear(6))
    }

    @Test fun anEventShowsWhatItsBitsSay() {
        val v = GamePanelFrame()
        v.values[Field.Shown.ordinal] = RaceText.LAP or RaceText.BEST
        assertTrue(RaceText.shows(v, RaceText.LAP))
        assertTrue(RaceText.shows(v, RaceText.BEST))
        for (other in listOf(RaceText.RANK, RaceText.CLOCK, RaceText.LAST)) assertFalse(RaceText.shows(v, other))
    }

    @Test fun theBestTimeStillWithinReachIsKnown() {
        val v = GamePanelFrame()
        fun put(field: Field, value: Int) { v.values[field.ordinal] = value }
        assertEquals("a race", emptyList<Int>(), RaceText.toBeat(v))
        put(Field.GoldTime, 17_500)
        put(Field.SilverTime, 18_000)
        put(Field.BronzeTime, 19_500)
        val times = RaceText.toBeat(v)
        assertEquals(listOf(17_500, 18_000, 19_500), times)
        for ((clock, reach) in listOf(NO_TIME to 0, 0 to 0, 17_500 to 0, 17_501 to 1, 18_001 to 2, 19_501 to 3)) {
            put(Field.LapTime, clock)
            assertEquals("$clock", reach, RaceText.withinReach(v, times))
        }
        put(Field.Shown, RaceText.LAP)
        put(Field.Laps, 1)
        assertEquals("one lap is the whole test", 3, RaceText.withinReach(v, times))
        put(Field.Laps, 2)
        assertEquals(0, RaceText.withinReach(v, times))
    }
}
