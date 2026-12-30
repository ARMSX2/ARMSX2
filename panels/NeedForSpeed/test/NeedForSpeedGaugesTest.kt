// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.util.Locale

class NeedForSpeedGaugesTest {
    private val underground = PanelGame.Underground2.gauges!!()
    private val wanted = PanelGame.MostWanted.gauges!!()

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }
    private fun GamePanelFrame.put(point: Int, vararg numbers: Int) = also { numbers.copyInto(it.values, Field.Points.ordinal + point) }

    // The marks and the table cross from C++ as bare numbers.
    @Test fun theEmulatorPutsItsValuesWhereThePageLooks() {
        val path = "pcsx2/GamePanels/NeedForSpeed.h"
        val header = File(generateSequence(File("").absoluteFile) { it.parentFile }.first { File(it, path).isFile }, path).readText()
        fun names(declaration: String) = header.substringAfter(declaration).substringAfter('{').substringBefore('}').lines()
            .map { it.substringBefore("//").trim().trimEnd(',') }.filter { it.isNotEmpty() }
        fun value(name: String) = header.substringAfter(" $name = ").substringBefore(';').substringBefore(',')
        assertEquals(RoadMark.entries.map { it.name }, names("enum class RoadMark : u32"))
        assertTrue("its number has five bits", RoadMark.entries.size <= 32)
        assertEquals(listOf("ROAD_NO_CHASE", "ROAD_CHASE", "ROAD_COOLDOWN"), names("enum RoadChase : s32"))
        assertEquals(3, RoadChase.entries.size)
        assertEquals("${RoadSign.MAP.toInt()}", value("ROAD_MAP"))
        assertEquals("36", value("ROUTE_AT"))
        assertEquals("28", value("BOARD_AT"))
        assertEquals("6", value("BOARD_SIZE"))
        assertEquals(RoadMilestone.entries.map { it.name }, names("enum class RoadMilestone : u32"))
        assertEquals("3", value("MILESTONE_SIZE"))
        assertEquals("four rows at the end", 52, GamePanelFrame.POINT_COUNT - 3 * value("MILESTONE_ROWS").toInt())
        assertEquals("0x40", value("ROAD_GOAL"))
        assertEquals("0x20", value("ROAD_DONE"))
        assertEquals("INT32_MIN", value("BOARD_NO_GAP"))
        assertEquals("14", value("HEADING_AT"))
        assertEquals("a number for each mark, then the name", 21, 14 + RoadFrame.HEADINGS)
        assertEquals("course", NeedForSpeedUndergroundFrame(frame().put(21, 0x72756f63, 0x6573)).course)
        val board = RoadFrame(frame().put(28, 0x41).put(34, 0x42, 0, 0, 0, -10, 2))
        assertEquals("A", board.driver(0))
        assertEquals("B", board.driver(1))
        assertEquals(-10, board.gap(1))
        assertEquals(2, board.owner(1))
    }

    @Test fun aMarkHasItsPlaceItsColourAndItsKind() {
        val v = frame(Field.Nearby to 2).put(0, 0, 0, (-300 shl 16) or 40, 0x11223300 or 0x40 or RoadMark.Circuit.ordinal)
        val sign = RoadSign(v, 1)
        assertEquals(-300, sign.east)
        assertEquals(40, sign.north)
        assertEquals(0xff112233.toInt(), sign.color)
        assertEquals(RoadMark.Circuit, sign.kind)
        assertTrue(sign.goal)
        assertFalse(sign.done)
    }

    @Test fun aRowHasTheNameTheGapAndWhoItIs() {
        val v = frame(Field.Board to 2).put(28 + 6, 0x74746f63 xor 0, 0, 0, 0, -1500, 1).put(28, 0x6e6e41, 0, 0, 0, Int.MIN_VALUE, 0)
        assertEquals("cott", RoadRacer(v, 1).name)
        assertEquals(-1500, RoadRacer(v, 1).gap)
        assertTrue(RoadRacer(v, 1).own)
        assertEquals("Ann", RoadRacer(v, 0).name)
        assertNull("out of the race", RoadRacer(v, 0).gap)
        assertFalse(RoadRacer(v, 0).own)
    }

    @Test fun numbersLookLikeTheGames() {
        val before = Locale.getDefault()
        try {
            for (language in listOf("en", "ar", "de")) {
                Locale.setDefault(Locale.forLanguageTag(language))
                assertEquals("0.00", NeedForSpeedGauges.time(0))
                assertEquals("21.69", NeedForSpeedGauges.time(21_694))
                assertEquals("1:00.00", NeedForSpeedGauges.time(60_000))
                assertEquals("3:14.83", NeedForSpeedGauges.time(194_830))
                assertEquals("--:--.--", NeedForSpeedGauges.time(-1))
                assertEquals("-0.37", NeedForSpeedGauges.gap(-370))
                assertEquals("+12.05", NeedForSpeedGauges.gap(12_059))
                assertEquals("$1,234,567", NeedForSpeedGauges.money(1_234_567))
            }
        } finally {
            Locale.setDefault(before)
        }
        assertEquals("one who is behind has a minus there", "-12 m", NeedForSpeedGauges.distance(12, false))
        assertEquals("+340 ft", NeedForSpeedGauges.distance(-340, true))
        assertEquals("+0 m", NeedForSpeedGauges.distance(0, false))
        assertEquals("R", NeedForSpeedGauges.gear(0))
        assertEquals("N", NeedForSpeedGauges.gear(-1))
        assertEquals("4", NeedForSpeedGauges.gear(4))
    }

    @Test fun aMilestoneSaysHowFarHeIs() {
        val v = frame(Field.Milestones to 2).put(52, RoadMilestone.Infractions.ordinal or 0x20, 12, 12,
            RoadMilestone.Evasion.ordinal, 235_810, 240_000)
        assertTrue(RoadGoal(v, 0).done)
        assertEquals("12 / 12", NeedForSpeedGauges.progress(RoadGoal(v, 0)))
        assertFalse(RoadGoal(v, 1).done)
        assertEquals("3:55.81 / 4:00.00", NeedForSpeedGauges.progress(RoadGoal(v, 1)))
    }

    @Test fun aRaceWithoutAMapHasTheDialInTheMiddle() {
        assertTrue(NeedForSpeedGauges.withoutMap(frame(Field.Shown to 5)))
        assertFalse("not a race", NeedForSpeedGauges.withoutMap(frame(Field.Shown to 0)))
        assertFalse(NeedForSpeedGauges.withoutMap(frame(Field.Shown to 5, Field.Scene to 4001)))
        assertFalse("its table has a place next to the map", NeedForSpeedGauges.withoutMap(frame(Field.Shown to 5, Field.Board to 4)))
        assertFalse(NeedForSpeedGauges.withoutMap(frame(Field.Shown to 5, Field.Chase to 1)))
    }

    @Test fun aTapOnTheMapZooms() {
        for (gauges in listOf(underground, wanted)) {
            val withMap = frame(Field.Scene to 4000)
            assertTrue(gauges.tapped(withMap, 300f, 400f))
            assertFalse("on the dial", gauges.tapped(withMap, 1000f, 400f))
            assertFalse("without a map", gauges.tapped(frame(), 300f, 400f))
        }
    }

    @Test fun theMapAroundHimTurnsAndTheWholeCityDoesNot() {
        for ((gauges, name) in listOf(underground to "Underground 2", wanted to "Most Wanted")) {
            fun page(turned: Int) = NotingPen(896f).also {
                val v = frame(Field.Scene to 4000, Field.Turned to turned, Field.Nearby to 1).put(0, (1000 shl 16) or 2000, RoadMark.SafeHouse.ordinal)
                it.page(gauges, v)
            }
            for (view in listOf("the first", "the second")) {
                assertEquals("$name, $view", 2, movedAroundTheMiddle(::page))
                gauges.tapped(frame(Field.Scene to 4000), 300f, 400f)
            }
            assertEquals("$name, all of it", page(0).shapes.map { it.toString() }, page(-900).shapes.map { it.toString() })
        }
    }

    @Test fun theSmallMapStaysUntilThereIsAnotherOne() {
        val none = Pictures(emptyMap())
        assertEquals(setOf(Item.Speed, Item.Rank, Item.Lap, Item.Times, Item.Money), underground.draws(none))
        assertEquals(setOf(Item.Speed, Item.Rank, Item.Lap, Item.Times, Item.Heat, Item.Wanted), wanted.draws(none))
    }
}
