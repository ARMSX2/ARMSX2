// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class UndercoverGaugesTest {
    private val gauges = PanelGame.Undercover.gauges!!()

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }
    private fun page(v: GamePanelFrame) = NotingPen(GamePanelFit.HEIGHT).also { it.page(gauges, v) }

    private fun GamePanelFrame.put(point: Int, text: String) = also {
        text.forEachIndexed { i, c -> it.values[Field.Points.ordinal + point + i / 4] += c.code shl i % 4 * 8 }
    }

    private val driving = arrayOf(
        Field.Speed to 107, Field.Miles to 1, Field.Gear to 4, Field.Revs to 4927, Field.DialEnd to 8000, Field.Nitrous to 1000, Field.SlowMotion to 500,
        Field.Covered to -1, Field.Money to -1, Field.Scene to 1,
    )

    private fun has(pen: NotingPen, vararg texts: String) = texts.forEach { assertTrue(it, pen.has(it)) }
    private fun hasNot(pen: NotingPen, vararg texts: String) = texts.forEach { assertFalse(it, pen.has(it)) }

    @Test fun aRaceHasItsTimeHisPlaceAndTheLaps() {
        val pen = page(frame(*driving, Field.Shown to 7, Field.Rank to 3, Field.Cars to 4, Field.Lap to 1, Field.Laps to 2, Field.LapTime to 32_916))
        has(pen, "32.91", "3/4", "LAP 1/2", "4", "107", "mph")
        hasNot(pen, "COMPLETE -1%", "Bounty -1", "Busted", "x0")
        val sprint = frame(*driving, Field.Shown to 5, Field.Rank to 4, Field.Cars to 4, Field.LapTime to 1633, Field.Covered to 0, Field.Miles to 0)
        has(page(sprint), "1.63", "4/4", "COMPLETE 0%", "km/h")
    }

    @Test fun aTimedCircuitHasTheDistance() {
        val pen = page(frame(*driving, Field.Shown to 7, Field.Rank to 1, Field.Cars to 4, Field.Lap to 2, Field.LapTime to 105_000, Field.Driven to 1355))
        has(pen, "1:45.00", "1/4", "LAP 2", "1,355ft")
        has(page(frame(*driving, Field.Shown to 2, Field.Lap to 1, Field.Driven to 413, Field.Miles to 0)), "LAP 1", "413m")
    }

    @Test fun aRaceAgainstTheClockCountsItsGates() {
        val pen = page(frame(*driving, Field.Shown to 4, Field.Gate to 0, Field.Gates to 5, Field.LapTime to 85_134))
        has(pen, "1:25.13", "CHECKPOINT 0/5")
        hasNot(pen, "0/0", "LAP 0/0")
    }

    @Test fun aChaseHasThePoliceAndTheHeat() {
        val chase = arrayOf(Field.Chase to 1, Field.ChaseTime to 18_000, Field.Police to 7, Field.Wrecked to 12, Field.Caught to -794, Field.Heat to 2075)
        var pen = page(frame(*driving, *chase, Field.Money to 12_345))
        has(pen, "18.00", "7", "12", "Busted", "Evade", "x2", "Bounty 12,345")
        hasNot(pen, "Cooldown", "Backup")
        pen = page(frame(*driving, *chase, Field.Backup to 12_000, Field.Shown to 4, Field.LapTime to 61_000))
        has(pen, "Backup", "12.00", "1:01.00")
        hasNot(pen, "18.00")
        pen = page(frame(*driving, *chase, Field.Chase to 2, Field.Caught to -1000, Field.Hidden to 400, Field.Heat to 750))
        has(pen, "Cooldown")
        hasNot(pen, "Busted", "Evade", "x0")
    }

    @Test fun theDialHasTheFactorForHisDriving() {
        has(page(frame(*driving, Field.Factor to 2)), "x1.0")
        has(page(frame(*driving, Field.Factor to 21, Field.Experience to 386, Field.ExperienceCap to 1000)), "x10.5")
    }

    @Test fun whatHeHasDoneWellIsAboveTheMap() {
        val v = frame(*driving, Field.Board to 2)
        v.put(28, "3rd Position +30").put(34, "0 SP")
        has(page(v), "3rd Position +300 SP")
    }

    @Test fun drivingAroundHasOnlyTheDialAndTheMap() {
        val pen = page(frame(*driving))
        has(pen, "107", "mph")
        hasNot(pen, "0.00", "0/0", "x0", "x0.0", "Busted")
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
        assertTrue(page(without).has("No map"))
    }

    @Test fun theSmallMapStaysUntilThereIsAnotherOne() {
        assertEquals(setOf(Item.Speed, Item.Rank, Item.Lap, Item.Times, Item.Wanted, Item.Heat), gauges.draws(Pictures(emptyMap())))
    }

    @Test fun theMarksAndTheCourseAreTheFirstPictures() {
        // The reader has them first among its textures, which the parts to load again go by.
        val path = "panels/NeedForSpeedUndercover/NeedForSpeedUndercover.cpp"
        val reader = File(generateSequence(File("").absoluteFile) { it.parentFile }.first { File(it, path).isFile }, path).readText()
        val names = Regex("Drawn\\(\"(\\w+)\"").findAll(reader.substringAfter("Texture TEXTURES[] =").substringBefore("};")).map { it.groupValues[1] }.toList()
        assertEquals(listOf("places", "course", "signs", "letters", "titles"), names)
        assertTrue(names.drop(2).all(gauges::stays))
        assertFalse(names.take(2).any(gauges::stays))
        assertEquals(6, gauges.changing)
        assertEquals(77, gauges.painted(frame(Field.Painted to 77)))
        // As many signs as in its list, for the other half of the picture has their shapes.
        val signs = Regex("\\{0x\\w+, \"(\\w+)\"").findAll(reader.substringAfter(" SIGN_LIST[] =").substringBefore("};")).map { it.groupValues[1] }.toList()
        assertEquals(18, signs.size)
        assertEquals(listOf("HEAT_ICON", "TIMER_ICON", "COPS_INVOLVED", "COPS_DESTROYED"), signs.drop(14))
        assertEquals(listOf("MINIMAP_ICON_CHECKPOINT", "MINIMAP_ICON_FINISHLINE", "MINIMAP_ICON_ROADBLOCK"), signs.subList(8, 11))
    }
}
