// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class JakXGaugesTest {
    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { v ->
        val race = arrayOf(
            Field.Event to 1, Field.Shown to 135, Field.Rank to 2, Field.Cars to 6, Field.Lap to 1, Field.Laps to 3, Field.LapTime to 83427, Field.Health to 800,
            Field.Clip to -1, Field.Reserve to -1, Field.Scene to 0x194, Field.MapSide to 3489,
        )
        for ((f, value) in race + values) v.values[f.ordinal] = value
    }

    /** Adds a driver behind the ones that are there. The place on the course is in its pixels. */
    private fun GamePanelFrame.car(
        name: String, driver: Int = 1, color: Int = 1, own: Boolean = false, out: Boolean = false, x: Int = 100, y: Int = 100, heading: Int = 0, score: Int = 0,
    ) = also { v ->
        val index = v[Field.Nearby]
        val at = Field.Points.ordinal + index * 6
        v.values[at] = if (out) -1 else x * 16 shl 16 or y * 16
        v.values[at + 1] = index + 1 or (driver shl 5) or (if (own) 0x400 else 0) or (if (out) 0x800 else 0) or (color shl 12) or (heading shl 16)
        v.values[at + 2] = score
        name.forEachIndexed { i, c -> v.values[at + 3 + i / 4] += c.code shl i % 4 * 8 }
        v.values[Field.Nearby.ordinal]++
    }

    private fun race(vararg values: Pair<Field, Int>) = frame(*values).car("Shiv", 6, 2).car("Jak", own = true, x = 500, y = 300, heading = 90).car("Sig", 11, 3, out = true)

    private val road = mapOf("ground" to floatArrayOf(0f, 0f, 1024f, 600f), "course" to floatArrayOf(0f))
    private fun pictures(vararg names: String) = Pictures(emptyMap(), known = road + names.associateWith { floatArrayOf(0f) })
    private fun drawn(v: GamePanelFrame, pictures: Pictures = pictures(), height: Float = 896f, gauges: GameGauges = PanelGame.JakX.gauges!!()) =
        NotingPen(height, pictures).also { it.page(gauges, v) }

    // They cross from C++ as bare numbers.
    @Test fun theEmulatorPutsItsValuesWhereThePageLooks() {
        val path = "pcsx2/GamePanels/GamePanels.h"
        val header = File(generateSequence(File("").absoluteFile) { it.parentFile }.first { File(it, path).isFile }, path).readText()
        fun value(name: String) = header.substringAfter("$name = ").substringBefore(';').substringBefore(',')
        assertEquals("6", value("JAKX_CARS"))
        assertEquals("6", value("JAKX_CAR_SIZE"))
        assertEquals("JAKX_CAR_SIZE - JAKX_NAME_AT", value("JAKX_NAME"))
        assertEquals("16", value("JAKX_PIXEL"))
        assertEquals("1 << 10", value("JAKX_OWN"))
        assertEquals("1 << 11", value("JAKX_OUT"))
        assertEquals("JAKX_CARS * JAKX_CAR_SIZE", value("JAKX_MARKS"))
        assertEquals("0x100", value("JAKX_YELLOW"))
        assertEquals("128", value("JAKX_SHOWS_RACERS"))
        assertEquals("256", value("JAKX_SHOWS_SCORES"))
        assertEquals("512", value("JAKX_LAST_SECONDS"))
        assertEquals("1024", value("JAKX_SHOWS_BONUS"))
        val aims = header.substringAfter("enum JakXAim : s32").substringAfter('{').substringBefore('}').lines().map { it.substringBefore("//").trim().trimEnd(',') }
        assertEquals(listOf("JAKX_POINTS = 1", "JAKX_SECONDS", "JAKX_LEADER", "JAKX_SECOND", "JAKX_TEAMS"), aims.filter { it.isNotEmpty() })
        val order = header.substringAfter("enum JakXCar : u32").substringAfter('{').substringBefore('}').lines().map { it.substringBefore("//").trim().trimEnd(',') }
        assertEquals(listOf("JAKX_PLACE", "JAKX_WHO", "JAKX_SCORE", "JAKX_NAME_AT", "JAKX_CAR_SIZE = 6"), order.filter { it.isNotEmpty() })
    }

    @Test fun aRaceHasPlaceLapTimeAndDrivers() {
        val pen = drawn(race())
        for (text in listOf("2", "ND", "Lap", "1", "/3", "Time", "1:23", ":42", "Shiv", "Jak", "Sig", "Health", "Turbo")) assertTrue(text, pen.has(text))
        assertFalse(pen.has("Score"))
        assertEquals(listOf("ST", "ND", "RD", "TH", "TH", "TH"), (1..6).map(JakXGauges::suffix))
    }

    @Test fun anArenaHasPointsAndTheTimeThatIsLeft() {
        val v = frame(Field.Event to 5, Field.Shown to 772, Field.LapTime to 9990).car("Jak", own = true, score = 7).car("Razer", score = 12)
        val pen = drawn(v)
        for (text in listOf("0:09", ":99", "7", "12")) assertTrue(text, pen.has(text))
        for (text in listOf("Lap", "ND")) assertFalse(text, pen.has(text))
        val points = drawn(frame(Field.Event to 2, Field.Shown to 34, Field.Score to 1250, Field.Laps to 0).car("Jak", own = true))
        assertTrue(points.has("Score") && points.has("1250") && points.has("Lap"))
        for (text in listOf("Time", "/0", "Jak")) assertFalse(text, points.has(text))
    }

    @Test fun anEventWithAMedalNamesTheNextOne() {
        fun medal(aim: Int, medal: Int, count: Int) =
            drawn(frame(Field.Shown to 38, Field.Aim to aim, Field.Medal to medal, Field.AimCount to count).car("Jak", own = true))
        assertTrue(medal(1, 0, 180).run { has("Bronze") && has("180") })
        assertTrue(medal(1, 2, 310).run { has("Gold") && has("310") })
        assertTrue(medal(2, 1, 100).run { has("Silver") && has("1:40") })
        assertFalse(drawn(race()).has("Bronze"))
    }

    @Test fun anEventForPointsHasTheBestOfTheOthers() {
        fun best(aim: Int) = drawn(frame(Field.Shown to 1062, Field.Lap to 2, Field.Laps to 0, Field.Aim to aim, Field.Medal to 2, Field.AimCount to 41).car("Jak", own = true))
        assertTrue(best(3).run { has("Leader") && has("41") && has("Lap Bonus") && has("x2") })
        assertTrue(best(4).run { has("2nd Place") && has("41") && !has("Silver") })
    }

    @Test fun twoTeamsHaveTheirPointsAndNobodyIsListed() {
        val pen = drawn(frame(Field.Event to 8, Field.Shown to 4, Field.Aim to 5, Field.Medal to 1, Field.Score to 31, Field.AimCount to 47).car("Jak", own = true))
        for (text in listOf("31", "47", "Time")) assertTrue(text, pen.has(text))
        for (text in listOf("Jak", "Leader", "2nd Place", "Score", "Bronze")) assertFalse(text, pen.has(text))
    }

    @Test fun againstABossTheRoundDisplaysHaveTheRoom() {
        fun top(shown: Int) = drawn(frame(Field.Event to 18, Field.Shown to shown).car("Jak", own = true)).texts.single { it.text == "Health" }.y
        assertTrue(top(0) < 500 && top(4) > 800)
    }

    @Test fun roundsShowOnlyWhereTheyCount() {
        assertTrue(drawn(race(Field.Held to 3, Field.Clip to 40)).has("40"))
        assertTrue(drawn(race(Field.Equipped to 13, Field.Reserve to 0)).has("0"))
        assertFalse(drawn(race(Field.Held to 3)).has("-1"))
    }

    @Test fun aTapOnTheCourseChangesTheView() {
        val gauges = PanelGame.JakX.gauges!!()
        val v = race()
        val hint = drawn(v, gauges = gauges).texts.last { "ZOOM" in it.text.uppercase() }.text
        assertTrue(gauges.tapped(v, 400f, 400f, pictures = pictures()))
        assertFalse("he knows it now", drawn(v, gauges = gauges).has(hint))
        assertFalse("on the gauges", gauges.tapped(v, 1000f, 700f, pictures = pictures()))
        val empty = PanelGame.JakX.gauges!!()
        assertFalse("without a course", empty.tapped(v, 400f, 400f))
        assertFalse(empty.tapped(race(Field.Scene to 0), 400f, 400f, pictures = pictures()))
        assertTrue(drawn(race(Field.Scene to 0)).has("No map"))
        assertFalse("it may still come", drawn(v, Pictures(emptyMap())).has("No map"))
    }

    /** The marks of the cars are the only dots and forms on the course. The view must not go by them. */
    @Test fun theCourseStaysWhileTheCarsMove() {
        assertEquals(.5f, JakXGauges.fit(floatArrayOf(0f, 0f, 1000f, 600f), 500f, 700f), .001f)
        assertEquals(1f, JakXGauges.fit(floatArrayOf(90f, 80f, 100f, 700f), 500f, 700f), .001f)
        val gauges = PanelGame.JakX.gauges!!()
        fun dot(x: Int, mark: Int) = drawn(race(Field.Others to 1).also { v ->
            v.values[Field.Points.ordinal + 7 - 1] = x * 16 shl 16 or 300 * 16
            v.values[Field.Points.ordinal + 36] = mark
        }, gauges = gauges).shapes.map { it.toString() }
        assertEquals(dot(500, 0x91f401f), dot(900, 0x91f401f))
    }

    @Test fun theGamesDisplayStaysUntilThePicturesAreHere() {
        val gauges = PanelGame.JakX.gauges!!()
        val written = setOf(Item.Rank, Item.Lap, Item.Clock, Item.Score, Item.Party, Item.Goal)
        val round = setOf(Item.Health, Item.Energy, Item.Magic, Item.Weapon, Item.Ammunition)
        assertEquals(written, gauges.draws(Pictures(emptyMap())))
        assertEquals(written + Item.Map, gauges.draws(pictures()))
        assertEquals(written + Item.Map + round, gauges.draws(pictures("field")))
        for (name in listOf("course", "ground", "face3")) assertFalse(name, gauges.stays(name))
        for (name in listOf("weapon3", "large letters", "medal0", "yellow")) assertTrue(name, gauges.stays(name))
    }

    @Test fun aLongNameIsCutOff() {
        val measure = { s: String -> s.length * 10f }
        assertEquals("Shiv", JakXGauges.shortened("Shiv", 40f, measure))
        assertEquals("Klei", JakXGauges.shortened("Kleiver", 45f, measure))
        assertEquals("UR", JakXGauges.shortened("UR 86", 30f, measure))
        assertEquals("", JakXGauges.shortened("Sig", 5f, measure))
    }

    @Test fun aClockIsCutOffAndNotRounded() {
        assertEquals("1:23", JakXGauges.minutes(83999))
        assertEquals(":99", JakXGauges.hundredths(83999))
        assertEquals("0:00", JakXGauges.minutes(0))
        assertEquals("12:00", JakXGauges.minutes(720000))
    }

    @Test fun theLettersStandInALine() {
        // A sheet with a full cell for each letter, but for its first and last rows.
        val pixels = IntArray(256 * 416) { i ->
            val x = i % 256
            val y = i / 256
            if (x < 240 && x % 24 in 4..18 && y % 32 in 8..26) 0xff shl 24 else 0
        }
        val large = JakXGauges.enlarged(pixels, 256, 416)
        assertEquals(256 * 3 * 13 * 40 * 3, large.size)
        fun rows(letter: Char): IntRange {
            val cell = letter.code - 6
            val left = (cell % 10 * 24 + 12) * 3
            val top = cell / 10 * 40 * 3
            val inked = (0 until 40 * 3).filter { large[(top + it) * 768 + left] ushr 24 > 128 }
            return inked.first() / 3..inked.last() / 3
        }
        assertEquals(8..26, rows('a'))
        assertEquals(8..26, rows('A'))
        for (letter in "gpqy") assertEquals("$letter", 15..33, rows(letter))
        for (letter in "Aa0/:zZ9") assertEquals("$letter", letter.code - 6, JakXGauges.SHEET.characters.indexOf(letter))
        assertFalse("a sign of the game's own", '<' in JakXGauges.SHEET.characters)
    }
}
