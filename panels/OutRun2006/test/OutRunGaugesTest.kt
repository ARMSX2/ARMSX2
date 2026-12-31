// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import kotlin.math.abs

class OutRunGaugesTest {
    private val points = Field.Points.ordinal

    @Test fun theNextStageHasADialToo() {
        // The parts of the emulator's side in its order: the road is the first of them, the passenger the eighth and the dial the ninth.
        val gauges = OutRunGauges()
        for ((name, part) in listOf("road" to 1, "passengers" to 8, "dial" to 9)) {
            assertFalse(name, gauges.stays(name))
            assertTrue(name, gauges.ofScene and (1 shl part) != 0)
        }
        assertTrue(gauges.stays("words"))
    }

    /** A drive for points in the first of five stages. */
    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { v ->
        val drive = arrayOf(
            Field.Event to 1, Field.Speed to 184, Field.Gear to 5, Field.DialEnd to 5, Field.Revs to 5459, Field.TimeLeft to 54, Field.LapTime to 45083,
            Field.Score to 23020, Field.AimCount to -1, Field.Aim to -1, Field.Orbs to -1, Field.Pilot to -1, Field.Covered to -1, Field.Foe to -1,
            Field.Rank to 1, Field.Cars to 1, Field.Lap to 1, Field.Laps to 15, Field.Scene to 9, Field.Facing to 90,
        )
        for ((f, value) in drive + values) v.values[f.ordinal] = value
        var i = 0
        for (row in 0 until 5) for (column in 0..row) {
            v.values[points + i] = stage(row, column, if (row < 4) i + row + 1 else 15, if (row < 4) i + row + 2 else 15, i == 0)
            i++
        }
        v.values[points + CAR] = place(.5f, .5f)
        for (other in 1 until OutRunGauges.CARS) v.values[points + CAR + other] = -1
        for (stage in 0 until 5) v.values[points + WON + stage] = UNKNOWN
    }

    private fun stage(row: Int, column: Int, left: Int, right: Int, passed: Boolean) =
        3 or (row shl 5) or (column shl 9) or (left shl 13) or (right shl 17) or (if (passed) 1 shl 21 else 0)

    private fun place(east: Float, south: Float) = ((east * 65535).toInt() shl 16) or (south * 65535).toInt()

    /** Straight down the middle of the map. */
    private val road = mapOf("road" to FloatArray(200) { if (it % 2 == 0) .5f else 1 - it / 199f })

    private fun drawn(
        v: GamePanelFrame, height: Float = 896f, gauges: GameGauges = PanelGame.OutRun2006.gauges!!(), known: Map<String, FloatArray> = road,
    ) = NotingPen(height, Pictures(emptyMap(), known = known)).also { it.page(gauges, v) }

    private fun NotingPen.discs() = shapes.filter { abs((it.right - it.left) - (it.bottom - it.top)) < .01f }

    /** The stage diagram sits directly below the map, the first plate drawn. */
    private fun NotingPen.courseMarks() = discs().filter { it.right <= shapes.first().right && it.top > shapes.first().bottom }

    @Test fun drivingInstrumentsHaveMostOfTheScreen() {
        for (height in listOf(800f, 896f, 1049f)) for (gears in 5..6) {
            val page = drawn(frame(Field.DialEnd to gears, Field.Gear to gears), height)
            fun reading(text: String) = page.texts.single { it.text == text }
            val tach = page.discs().maxBy { it.right - it.left }
            val speed = reading("184")
            val gear = reading("$gears")
            assertTrue("tach starts in the first 40% of the page", tach.left < 512f)
            assertTrue("tach diameter", tach.right - tach.left >= 285f)
            assertTrue("speed beside the tach", speed.left > tach.right && speed.size >= 190f)
            assertTrue("time limit", reading("54").size >= 170f)
            assertTrue("current gear", gear.size >= 88f && gear.size > reading("4").size * 1.5f)
            assertTrue("score is secondary", gear.size > reading("0023020").size)
            assertEquals("route below the map", 31, page.courseMarks().size)
            assertTrue("gear below the tach", gear.top > tach.bottom)
        }
    }

    @Test fun theChoiceOnlyChangesTheMap() {
        val v = frame()
        val gauges = OutRunGauges()
        val usual = drawn(v, gauges = gauges)
        assertFalse(usual.has("A B C D"))
        v.values[points + 26] = 1
        val fork = drawn(v, gauges = gauges)
        assertEquals(2, fork.texts.count { it.text == "GOALS" })
        assertTrue(fork.has("A B C D"))
        assertTrue(fork.has("B C D E"))
        for (s in listOf("184", "km/h", "5", "54", "Total Time", "0023020")) {
            val before = usual.texts.first { it.text == s }
            val after = fork.texts.first { it.text == s }
            assertEquals(before.left, after.left, .01f)
            assertEquals(before.y, after.y, .01f)
        }
        val speed = fork.texts.first { it.text == "184" }
        assertTrue("speed centered in upper half", (speed.top + speed.y) / 2 < 400f)
        assertTrue("larger than the countdown", speed.size > fork.texts.first { it.text == "54" }.size)
        assertTrue(gauges.tapped(v, 320f, 410f))
        assertFalse(drawn(v, gauges = gauges).has("A B C D"))
        assertTrue(gauges.tapped(v, 320f, 410f))
        assertTrue(drawn(v, gauges = gauges).has("A B C D"))
    }

    @Test fun followTheActualRoadsToTheGoals() {
        val v = frame(Field.Room to 4, Field.Lap to 3)
        v.values[points + 26] = 1
        val middle = drawn(v)
        assertTrue(middle.has("B C") && middle.has("C D"))
        v.values[points + 4] = stage(2, 1, 8, 7, true)
        val swapped = drawn(v)
        assertTrue(swapped.texts.first { it.text == "C D" }.left < swapped.texts.first { it.text == "B C" }.left)
        for (next in listOf(4, 7, 15)) {
            v.values[points + 4] = stage(2, 1, 7, next, true)
            assertFalse(drawn(v).texts.any { it.text.startsWith("GOAL") })
        }
        v.values[points + 4] = stage(2, 1, 7, 8, true)
        v.values[points + 8] = stage(3, 2, 8, 13, false)
        assertFalse("never infer destinations from a broken route", drawn(v).texts.any { it.text.startsWith("GOAL") })
    }

    // They cross from C++ as bare numbers.
    @Test fun theEmulatorPutsItsValuesWhereThePageLooks() {
        val path = "panels/OutRun2006/Layout.h"
        val header = File(generateSequence(File("").absoluteFile) { it.parentFile }.first { File(it, path).isFile }, path).readText()
        assertTrue("OUTRUN_COURSE = 0, OUTRUN_STAGES = ${OutRunGauges.STAGES}, OUTRUN_CARS = OUTRUN_STAGES, OUTRUN_CARS_SHOWN = ${OutRunGauges.CARS};" in header)
        assertTrue("OUTRUN_WON = OUTRUN_CARS + OUTRUN_CARS_SHOWN, OUTRUN_WAY = 5;" in header)
        assertTrue("OUTRUN_UNKNOWN = $UNKNOWN;" in header)
        assertTrue("OUTRUN_NAMES = 30, OUTRUN_NOTHING = 15;" in header)
        assertTrue("OUTRUN_FOR_PLACE = 1, OUTRUN_FOR_POINTS = 2, OUTRUN_FOR_HEARTS = 3;" in header)
        fun readStage(value: Int) = OutRunStage(OutRun2006Frame(GamePanelFrame().also { it.values[points] = value }), 0)
        val stage = readStage(18 or (3 shl 5) or (2 shl 9) or (12 shl 13) or (13 shl 17) or (1 shl 21))
        assertEquals(listOf(18, 3, 2, 12, 13), listOf(stage.name, stage.row, stage.column, stage.left, stage.right))
        assertTrue(stage.passed)
        assertFalse(readStage(1 shl 20).passed)
    }

    @Test fun aDriveHasTimeAndPoints() {
        for (height in listOf(896f, 1016f)) {
            val pen = drawn(frame(), height)
            for (text in listOf("Time", "54", "Score", "0023020", "Total Time", "0'45\"083", "184", "km/h", "Stage", "1", "5")) assertTrue(text, pen.has(text))
            for (text in listOf("Hearts", "Position", "RIVAL", "YOU", "6")) assertFalse(text, pen.has(text))
        }
        val miles = drawn(frame(Field.Miles to 1, Field.Speed to 25, Field.DialEnd to 6, Field.TimeLeft to 7, Field.LapTime to 725004))
        for (text in listOf("mph", "025", "6", "07", "12'05\"004")) assertTrue(text, miles.has(text))
        val alone = drawn(frame(Field.Score to -1))
        assertTrue(alone.has("54") && !alone.has("Score"))
    }

    @Test fun aRaceHasThePlaceAndTheWay() {
        val race = arrayOf(Field.Event to 6, Field.Score to -1, Field.Cars to 6, Field.Rank to 4, Field.Covered to 250, Field.Foe to 500)
        val pen = drawn(frame(*race, Field.Aim to 1))
        for (text in listOf("Position", "4", "6", "YOU", "RIVAL")) assertTrue(text, pen.has(text))
        fun at(text: String) = pen.texts.first { it.text == text }.let { (it.left + it.right) / 2 }
        assertTrue("the rival is ahead", at("RIVAL") > at("YOU") + 80)
        assertFalse(drawn(frame(*race, Field.Aim to 1, Field.Foe to -1)).has("RIVAL"))
        val other = drawn(frame(*race, Field.Aim to 0))
        assertTrue(other.has("54") && !other.has("Position") && !other.has("Score"))
    }

    @Test fun aRaceForPointsOrHeartsHasBoth() {
        val race = arrayOf(Field.Event to 6, Field.Cars to 2, Field.Rank to 2, Field.Covered to 250, Field.Foe to -1, Field.Score to 1164, Field.AimCount to 1250)
        val forPoints = drawn(frame(*race, Field.Aim to 2))
        for (text in listOf("Score", "0001164", "RIVAL", "0001250")) assertTrue(text, forPoints.has(text))
        val forHearts = drawn(frame(*race, Field.Aim to 3))
        for (text in listOf("Score", "1164", "RIVAL", "1250")) assertTrue(text, forHearts.has(text))
        assertFalse(forHearts.has("Position"))
    }

    @Test fun heartsAreShownForEachStageToo() {
        val v = frame(Field.Event to 2, Field.Score to -1, Field.Orbs to 1234, Field.Pilot to 1, Field.Lap to 3).also {
            it.values[points + WON] = 200
            it.values[points + WON + 1] = 0
            it.values[points + WON + 2] = -15
        }
        val pen = drawn(v)
        for (text in listOf("Hearts", "1234", "200", "0", "-15")) assertTrue(text, pen.has(text))
        assertFalse(pen.texts.any { it.text == "$UNKNOWN" })
        assertFalse("only where hearts count", drawn(v.also { it.values[Field.Orbs.ordinal] = -1 }).has("200"))
    }

    @Test fun aTrialHasTheTimesOfTheStages() {
        val v = frame(Field.Event to 7, Field.Score to -1, Field.Lap to 2).also {
            it.values[points + WON] = 83456
            it.values[points + WON + 1] = 12043
        }
        val pen = drawn(v, known = emptyMap())
        for (text in listOf("Lap Time", "1'23\"456", "0'12\"043", "0'45\"083", "54")) assertTrue(text, pen.has(text))
        assertFalse(pen.texts.any { it.text.startsWith("-") })
        val times = pen.texts.filter { it.text == "1'23\"456" }.minOf { it.left }
        val course = pen.courseMarks()
        assertEquals(31, course.size)
        // A trial for one of the goals has only the stages on the way to it.
        for (i in 1 until 15) if (i !in listOf(1, 3, 6, 10)) v.values[points + i] = stage(0, 0, 15, 15, false)
        assertEquals(11, drawn(v, known = emptyMap()).courseMarks().size)
        assertTrue("the course has room beside them", course.maxOf { it.right } < times - 30)
    }

    @Test fun theCourseHasAllItsStages() {
        // Two rings for each of the fifteen, and one more around the one he is in.
        val page = drawn(frame(), known = emptyMap())
        val course = page.courseMarks()
        assertEquals(31, course.size)
        assertEquals("five on the way", 5, course.map { (it.left + it.right).toInt() }.distinct().size)
        // One without forks is laid in lines of five.
        val line = frame().also { v -> for (i in 0 until 15) v.values[points + i] = stage(i, 0, if (i < 14) i + 1 else 15, if (i < 14) i + 1 else 15, i == 0) }
        val folded = drawn(line, known = emptyMap()).courseMarks()
        assertEquals(31, folded.size)
        assertEquals(5, folded.map { (it.left + it.right).toInt() }.distinct().size)
        assertEquals(3, folded.map { (it.top + it.bottom).toInt() }.distinct().size)
        assertTrue(drawn(line.also { it.values[Field.Lap.ordinal] = 12 }).let { it.has("Stage") && it.has("12") })
        assertEquals("without a course", 0, drawn(frame(Field.Laps to 0), known = emptyMap()).courseMarks().size)
    }

    @Test fun aTapShowsWhatIsNear() {
        val gauges = PanelGame.OutRun2006.gauges!!()
        val v = frame(Field.Cars to 15).also {
            it.values[points + CAR + 1] = place(.5f, .4f)
            for (i in 2 until OutRunGauges.CARS) it.values[points + CAR + i] = -1
        }
        fun away(): Float {
            val page = drawn(v, gauges = gauges)
            val map = page.shapes.first()
            val cars = page.discs().filter { it.right <= map.right && it.bottom <= map.bottom }
            assertEquals("only the one that is near", 2, cars.size)
            return (map.top + map.bottom - cars[0].top - cars[0].bottom) / 2
        }
        val before = away()
        assertTrue(gauges.tapped(v, 300f, 400f))
        assertTrue(away() > before + 40)
        assertTrue(gauges.tapped(v, 300f, 400f))
        assertEquals(before, away(), .01f)
        assertFalse("without a road", gauges.tapped(frame(Field.Scene to 0), 300f, 400f))
    }

    @Test fun whatThePageDrawsLeavesTheGamesScreen() {
        val gauges = PanelGame.OutRun2006.gauges!!()
        assertEquals(setOf(Item.Map, Item.Speed, Item.Rank, Item.Clock, Item.Times, Item.Score, Item.Crew), gauges.draws(Pictures(emptyMap())))
        for (name in listOf("road", "dial", "passengers")) assertFalse(name, gauges.stays(name))
        for (name in listOf("large", "speed", "slipstream", "small", "words", "names")) assertTrue(name, gauges.stays(name))
    }

    private companion object {
        const val CAR = OutRunGauges.STAGES
        const val WON = CAR + OutRunGauges.CARS
        const val UNKNOWN = -1000000
    }
}
