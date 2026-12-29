// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.util.Locale

class UndergroundGaugesTest {
    private val gauges = PanelGame.Underground.gauges!!()

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }
    private fun GamePanelFrame.put(point: Int, vararg numbers: Int) = also { numbers.copyInto(it.values, Field.Points.ordinal + point) }
    private fun GamePanelFrame.put(point: Int, text: String) = also {
        text.forEachIndexed { i, c -> it.values[Field.Points.ordinal + point + i / 4] += c.code shl i % 4 * 8 }
    }
    private fun page(v: GamePanelFrame) = NotingPen(GamePanelFit.HEIGHT).also { it.page(gauges, v) }

    private val race = arrayOf(
        Field.Speed to 101, Field.Miles to 1, Field.Gear to 3, Field.Revs to 5000, Field.RedLine to 7000, Field.DialEnd to 8000, Field.Nitrous to -1,
        Field.Scene to 1003, Field.Rank to 2, Field.Cars to 4, Field.Lap to 1, Field.Laps to 3, Field.LapTime to 83_456, Field.BestLap to -1,
    )

    private fun board(v: GamePanelFrame) = v.put(28, "Scott").put(32, -1250, 0).put(34, "Me").put(38, 0, 1).put(40, "Ann").put(44, 370, 0)
        .put(46, "Lee").put(50, Int.MIN_VALUE, 0).also { it.values[Field.Board.ordinal] = 4 }

    @Test fun aRaceHasItsCourseItsTimesAndTheTable() {
        val pen = page(board(frame(*race, Field.Shown to 23)).put(RoadSign.COURSE_AT, "A Street"))
        for (text in listOf("A Street", "1", "/3", "Laps", "2", "nd", "/4", "1:23.45", "0:00.00", "1:", "Scott", "-1.25", "Me", "Ann", "+0.37", "Lee", "OUT", "101", "MPH", "3"))
            assertTrue(text, pen.has(text))
        assertFalse("no bottle", pen.has("N2O"))
        assertFalse("no turbo", pen.has("Turbo"))
        assertFalse("a gap to himself", pen.has("+0.00"))
    }

    @Test fun aDriftHasPointsInPlaceOfTimes() {
        val pen = page(board(frame(*race, Field.Shown to 35, Field.Score to 4321)))
        for (text in listOf("4321", "-1250", "0", "370")) assertTrue(text, pen.has(text))
        assertFalse(pen.has("Current:"))
        assertFalse(pen.has("1:23.45"))
    }

    @Test fun aDragHasNoMap() {
        val pen = page(frame(*race, Field.Shown to 7, Field.Scene to 0))
        for (text in listOf("2", "nd", "/4", "1:23.45", "101")) assertTrue(text, pen.has(text))
        assertFalse(pen.has("NO MAP"))
        assertFalse("nothing to zoom", pen.has("Tap to zoom"))
        assertTrue("a race whose map is not known", page(board(frame(*race, Field.Shown to 23, Field.Scene to 0))).has("NO MAP"))
    }

    @Test fun beforeTheStartThereIsNothingToCount() {
        val pen = page(frame(*race, Field.Shown to 0))
        for (text in listOf("Laps", "nd", "Current:", "Best:")) assertFalse(text, pen.has(text))
        assertTrue(pen.has("MPH"))
    }

    @Test fun theUnitAndTheGearAreTheGames() {
        val pen = page(frame(*race, Field.Miles to 0, Field.Gear to 0, Field.Nitrous to 500, Field.Turbo to 1))
        for (text in listOf("KM/H", "R", "N2O", "Turbo")) assertTrue(text, pen.has(text))
        assertTrue(page(frame(*race, Field.Gear to -1)).has("N"))
    }

    @Test fun aTapOnTheMapZooms() {
        val v = frame(*race)
        assertTrue(gauges.tapped(v, 300f, 400f))
        assertFalse("on the dial", gauges.tapped(v, 1000f, 600f))
        assertFalse("in a drag", gauges.tapped(frame(*race, Field.Shown to 7, Field.Scene to 0), 300f, 400f))
    }

    @Test fun whatIsNearTurnsWithTheCar() {
        val v = frame(*race, Field.Turned to -300, Field.Facing to 32, Field.Nearby to 1)
        v.put(0, (3000 shl 16) or 1000, RoadMark.Rival.ordinal).put(RoadSign.HEADING_AT, 100)
        assertEquals("all of the course", listOf(0f, 32f, 100f), page(v).turns.sorted())
        gauges.tapped(v, 300f, 400f)
        assertEquals("the streets, he and the other", listOf(-30f, 2f, 70f), page(v).turns.sorted())
    }

    @Test fun numbersLookLikeTheGames() {
        val before = Locale.getDefault()
        try {
            for (language in listOf("en", "ar")) {
                Locale.setDefault(Locale.forLanguageTag(language))
                assertEquals("0:00.00", UndergroundGauges.time(-1))
                assertEquals("0:47.38", UndergroundGauges.time(47_389))
                assertEquals("12:03.04", UndergroundGauges.time(723_045))
            }
        } finally {
            Locale.setDefault(before)
        }
        assertEquals(listOf("st", "nd", "rd", "th", "th", "st"), listOf(1, 2, 3, 4, 12, 21).map(UndergroundGauges::ordinal))
    }

    @Test fun theSmallMapStaysUntilThereIsAnotherOne() {
        assertEquals(setOf(Item.Speed, Item.Rank, Item.Lap, Item.Times), gauges.draws(Pictures(emptyMap())))
    }

    @Test fun theLettersAreInTheEmulatorsOrder() {
        val path = "pcsx2/GamePanels/NeedForSpeed.h"
        val header = File(generateSequence(File("").absoluteFile) { it.parentFile }.first { File(it, path).isFile }, path).readText()
        fun text(name: String) = header.substringAfter(" $name =").substringAfter('"').substringBefore("\";")
        assertEquals(RoadLettering.CHARACTERS, text("FONT_CHARACTERS"))
        assertEquals(RoadLettering.DIGITS, text("DIGIT_CHARACTERS"))
    }
}
