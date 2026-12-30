// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class CarbonGaugesTest {
    private val gauges = PanelGame.Carbon.gauges!!()

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }
    private fun GamePanelFrame.put(point: Int, vararg numbers: Int) = also { numbers.copyInto(it.values, Field.Points.ordinal + point) }
    private fun GamePanelFrame.put(point: Int, text: String) = also {
        text.forEachIndexed { i, c -> it.values[Field.Points.ordinal + point + i / 4] += c.code shl i % 4 * 8 }
    }
    private fun page(v: GamePanelFrame) = NotingPen(GamePanelFit.HEIGHT).also { it.page(gauges, v) }

    private val driving = arrayOf(
        Field.Speed to 107, Field.Miles to 1, Field.Gear to 4, Field.Revs to 4927, Field.RedLine to 7105, Field.DialEnd to 10000, Field.Nitrous to 1000,
        Field.SlowMotion to 500, Field.Crew to -1, Field.Covered to -1, Field.Money to -1, Field.Scene to 1,
    )

    private fun board(v: GamePanelFrame, first: Int, second: Int) = v.put(28, "ANDERSON").put(32, first, 0).put(34, "NEVILLE").put(38, second, 2)
        .put(40, "PLAYER").put(44, 0, 1).put(46, "TYLER").put(50, Int.MIN_VALUE, 0).also { it.values[Field.Board.ordinal] = 4 }

    private fun has(pen: NotingPen, vararg texts: String) = texts.forEach { assertTrue(it, pen.has(it)) }
    private fun hasNot(pen: NotingPen, vararg texts: String) = texts.forEach { assertFalse(it, pen.has(it)) }

    @Test fun aRaceHasItsTimeItsLapsAndTheTable() {
        val pen = page(board(frame(*driving, Field.Shown to 7, Field.Lap to 1, Field.Laps to 2, Field.LapTime to 26_366), -2690, 2110))
        has(pen, "26.36", "LAP", "1:", "2", "ANDERSON", "-2.69", "NEVILLE", "+2.11", "PLAYER", "TYLER", "OUT", "3", "4", "107", "MPH")
        hasNot(pen, "COMPLETE", "CASH", "+0.00", "BUSTED", "x0")
    }

    @Test fun aRaceAgainstTheClockCountsItsGates() {
        val pen = page(frame(*driving, Field.Shown to 4, Field.Gate to 2, Field.Gates to 6, Field.LapTime to 85_134))
        has(pen, "1:25.13", "CHECKPOINT", "2:", "6")
        hasNot(pen, "LAP", "SPEEDTRAP")
    }

    @Test fun speedTrapsAddTheSpeeds() {
        val v = board(frame(*driving, Field.Shown to 69, Field.Gate to 1, Field.Gates to 6, Field.LapTime to 13_833), 144, 92)
        has(page(v), "SPEEDTRAP", "1:", "144 MPH", "92 MPH", "0 MPH", "OUT")
        v.values[Field.Miles.ordinal] = 0
        has(page(v), "144 KM/H", "KM/H")
    }

    @Test fun aDriftHasPointsInPlaceOfTimes() {
        val v = board(frame(*driving, Field.Shown to 33, Field.Score to 12345, Field.Covered to 6, Field.SlowMotion to -1), 23456, 9)
        has(page(v), "12,345", "COMPLETE", "6%", "23,456", "9 PTS")
        hasNot(page(v), "0.00", "LAP")
    }

    @Test fun aChaseHasThePoliceAndTheHeat() {
        val chase = arrayOf(Field.Chase to 1, Field.ChaseTime to 18_000, Field.Police to 7, Field.Wrecked to 12, Field.Caught to -794, Field.Heat to 2075)
        var pen = page(frame(*driving, *chase))
        has(pen, "18.00", "7", "12", "BUSTED", "EVADE", "x2")
        hasNot(pen, "COOLDOWN", "BACKUP")
        pen = page(frame(*driving, *chase, Field.Backup to 12_000))
        has(pen, "BACKUP", "12.00")
        pen = page(frame(*driving, *chase, Field.Chase to 2, Field.Caught to -1000, Field.Hidden to 400))
        has(pen, "COOLDOWN")
        hasNot(pen, "BUSTED", "EVADE")
    }

    @Test fun thePoliceInARaceLeaveRoomForHisPlaceOnly() {
        val v = board(frame(*driving, Field.Shown to 7, Field.Lap to 1, Field.Laps to 3, Field.LapTime to 26_366, Field.Rank to 2, Field.Cars to 4,
            Field.Chase to 1, Field.ChaseTime to 18_000, Field.Police to 7), -2690, 2110)
        has(page(v), "26.36", "LAP", "POSITION", "2:", "EVADE")
        hasNot(page(v), "18.00", "ANDERSON")
    }

    @Test fun drivingAroundHasWhatHeOwns() {
        val pen = page(frame(*driving, Field.Money to 99_164_519, Field.Heat to 1000))
        has(pen, "CASH", "99,164,519", "x1")
        hasNot(pen, "0.00", "LAP", "COMPLETE", "EVADE")
    }

    @Test fun whatIsNearTurnsWithTheCar() {
        // The finish and one road, and one place.
        val known = mapOf("course" to floatArrayOf(-3000f, 1000f, 45f, 1f, -3000f, 1000f, 2000f, 1000f), "places" to floatArrayOf(500f, -2500f, 1f, 255f))
        fun page(turned: Int, facing: Int = 0) = NotingPen(GamePanelFit.HEIGHT, Pictures(emptyMap(), known = known)).also { pen ->
            pen.page(gauges, frame(*driving, Field.Turned to turned, Field.Facing to facing, Field.Nearby to 1).also {
                it.values[Field.Points.ordinal] = (1000 shl 16) or 2000
                it.values[Field.Points.ordinal + 1] = RoadMark.Rival.ordinal
                it.values[Field.Points.ordinal + RoadSign.HEADING_AT] = 100
            })
        }
        assertEquals("all of the course", listOf(0f, 32f, 45f, 100f), page(-300, 32).turns.sorted())
        assertTrue(page(0).tap(300f, 400f, false))
        assertEquals("the streets, he, the finish and the other", listOf(-30f, 2f, 15f, 70f), page(-300, 32).turns.sorted())
        assertEquals("the finish, the place and the other", 6, movedAroundTheMiddle { page(it) })
    }

    @Test fun aTapOnTheMapZooms() {
        assertTrue(gauges.tapped(frame(*driving), 300f, 400f))
        assertFalse("on the dial", gauges.tapped(frame(*driving), 1000f, 600f))
        val without = frame(*driving, Field.Scene to 0)
        assertFalse("without a map", gauges.tapped(without, 300f, 400f))
        assertTrue(page(without).has("NO MAP"))
    }

    @Test fun theSmallMapStaysUntilThereIsAnotherOne() {
        assertEquals(setOf(Item.Speed, Item.Rank, Item.Lap, Item.Times, Item.Wanted, Item.Heat, Item.Crew), gauges.draws(Pictures(emptyMap())))
    }

    @Test fun theMarksAndTheCourseAreTheFirstPictures() {
        // The reader has them first among its textures, which the parts to load again go by.
        val path = "panels/NeedForSpeedCarbon/NeedForSpeedCarbon.cpp"
        val reader = File(generateSequence(File("").absoluteFile) { it.parentFile }.first { File(it, path).isFile }, path).readText()
        val names = Regex("Drawn\\(\"(\\w+)\"").findAll(reader.substringAfter("Texture TEXTURES[] =").substringBefore("};")).map { it.groupValues[1] }.toList()
        assertEquals(listOf("places", "course"), names.take(2))
        assertTrue(names.drop(2).all(gauges::stays))
        assertFalse(names.take(2).any(gauges::stays))
        assertEquals(6, gauges.changing)
        assertEquals(77, gauges.painted(frame(Field.Painted to 77)))
        // As many signs as in its lists, for the other half of each picture has their shapes.
        fun signs(name: String) = Regex("\\{0x\\w+, \"").findAll(reader.substringAfter(" $name[] =").substringBefore("};")).count()
        assertEquals(listOf(17, 7, 3), listOf("SIGN_LIST", "HUD_SIGN_LIST", "CREW_SIGN_LIST").map(::signs))
    }
}
