// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class FlatOutGaugesTest {
    private val names = listOf("JACK BENTON", "KATIE JACKSON", "SOFIA MARTINEZ", "SALLY TAYLOR", "JASON WALKER", "RAY CARTER", "FRANK MALCOV", "PLAYER")

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { v ->
        val race = arrayOf(
            Field.Speed to 93, Field.Gear to 4, Field.Revs to 6990, Field.Nitrous to 922, Field.Rank to 8, Field.Cars to 8, Field.Lap to 1, Field.Laps to 4,
            Field.Scene to 77, Field.Facing to 225,
        )
        for ((f, value) in race + values) v.values[f.ordinal] = value
        names.forEachIndexed { i, name -> v.driver(i, name, (i + 1) % 8, own = i == 7) }
    }

    /** One of the drivers, as the emulator packs them. */
    private fun GamePanelFrame.driver(
        row: Int, name: String, number: Int, own: Boolean = false, left: Int = 100, seen: Boolean = false, wrecked: Boolean = false,
    ) {
        val at = Field.Points.ordinal + row * FlatOut2Offsets.SIZE
        for (i in 0 until FlatOut2Offsets.SIZE) values[at + i] = 0
        name.forEachIndexed { i, c -> values[at + i / 4] += c.code shl i % 4 * 8 }
        values[at + 4] = (row * 8000 shl 16) or 30000
        values[at + 5] = (0xf01020 shl 8) or left
        values[at + 6] = (if (own) 1 else 0) or (if (wrecked) 2 else 0) or (if (seen) 8 else 0) or (number shl 8) or (if (own) 0 else number shl 12)
    }

    private fun drawn(v: GamePanelFrame, height: Float = 896f, gauges: GameGauges = PanelGame.FlatOut2.gauges!!()): NotingPen {
        gauges.sample(v, 1000)
        return NotingPen(height).also { it.page(gauges, v) }
    }

    // They cross from C++ as bare numbers.
    @Test fun theEmulatorPutsItsValuesWhereThePageLooks() {
        val path = "panels/FlatOut2/Layout.h"
        val header = File(generateSequence(File("").absoluteFile) { it.parentFile }.first { File(it, path).isFile }, path).readText()
        fun names(declaration: String) = header.substringAfter(declaration).substringAfter('{').substringBefore('}').lines()
            .map { it.substringBefore("//").trim().trimEnd(',') }.filter { it.isNotEmpty() }
        assertEquals(listOf("Race = 0", "Stunt = 2", "Derby = 3"), names("enum class FlatOutEvent : s32"))
        assertEquals(
            listOf(
                "FLATOUT_NAMED", "FLATOUT_NAME = 4", "FLATOUT_STANDS = FLATOUT_NAMED + FLATOUT_NAME", "FLATOUT_LOOKS", "FLATOUT_BEFORE = FLATOUT_STANDS",
                "FLATOUT_LAST", "FLATOUT_IS", "FLATOUT_DRIVER_SIZE",
            ),
            names("enum FlatOutDriver : u32"),
        )
        assertTrue("FLATOUT_DRIVERS = 8;" in header)
        assertTrue("FLATOUT_OWN = 1, FLATOUT_OUT = 2, FLATOUT_FINISHED = 4;" in header)
        assertTrue("FLATOUT_SEEN = 8;" in header)
    }

    @Test fun whatIsNearTurnsWithTheCarAndTheCourseStandsStill() {
        val gauges = PanelGame.FlatOut2.gauges!!()
        fun page(turned: Int) = drawn(frame(Field.Turned to turned), gauges = gauges)
        assertEquals("the course and his arrow", listOf(0f, 225f), page(-300).turns)
        assertEquals(page(0).shapes.toString(), page(-900).shapes.toString())
        assertFalse(page(0).has("N"))
        assertTrue(page(0).tap(200f, 500f, false))
        assertEquals(listOf(-30f, 195f), page(-300).turns)
        assertEquals("three discs for each of the others", 21, movedAroundTheMiddle(::page))
    }

    @Test fun aDriverIsReadAsItWasPacked() {
        val v = frame().also { it.driver(2, "SOFIA MARTINEZ", 3, left = 42, seen = true, wrecked = true) }
        val driver = FlatOutDriver(FlatOut2Frame(v), 2)
        assertEquals("SOFIA MARTINEZ", driver.name)
        assertEquals(16000 / 65535f, driver.east, 1e-6f)
        assertEquals(30000 / 65535f, driver.south, 1e-6f)
        assertEquals(0xfff01020.toInt(), driver.color)
        assertEquals(42, driver.left)
        assertEquals(3, driver.number)
        assertEquals(3, driver.face)
        assertTrue(driver.seen && driver.wrecked && !driver.own && !driver.finished)
        assertTrue(FlatOutDriver(FlatOut2Frame(v), 7).own)
    }

    @Test fun aRaceHasPositionLapAndEverybodyInOrder() {
        for (height in listOf(896f, 1016f)) {
            val pen = drawn(frame(), height)
            for (text in names + listOf("POSITION", "8", "/8", "LAP", "/4", "93", "KPH", "4")) assertTrue(text, pen.has(text))
            assertEquals(names, pen.texts.filter { it.text in names }.sortedBy { it.y }.map { it.text })
        }
        assertTrue(drawn(frame(Field.Miles to 1)).has("MPH"))
        assertTrue(drawn(frame(Field.Gear to 0)).has("R"))
        assertTrue(drawn(frame(Field.Gear to -1)).has("N"))
        assertFalse(drawn(frame()).has("OUT"))
    }

    @Test fun aWreckIsOutInTheTable() {
        val v = frame().also { it.driver(0, "JACK BENTON", 1, wrecked = true) }
        assertEquals(1, drawn(v).texts.count { it.text == "OUT" })
    }

    @Test fun theDamageStaysAsTheGameShowedItLast() {
        val gauges = PanelGame.FlatOut2.gauges!!()
        fun bars(v: GamePanelFrame) = drawn(v, gauges = gauges).shapes.count { it.right - it.left == 90f }
        assertEquals("nothing is known yet", 0, bars(frame()))
        assertEquals(1, bars(frame().also { it.driver(0, "JACK BENTON", 1, left = 60, seen = true) }))
        // He is behind another one now, and is in another place.
        assertEquals(1, bars(frame().also { it.driver(0, "KATIE JACKSON", 2); it.driver(1, "JACK BENTON", 1, left = 20) }))
        assertEquals("another race", 0, bars(frame(Field.Scene to 78)))
        val shown = frame(Field.LapTime to 60000).also { it.driver(0, "JACK BENTON", 1, left = 60, seen = true) }
        assertEquals(1, bars(shown))
        assertEquals("the race from the start", 0, bars(frame(Field.LapTime to 0)))
    }

    @Test fun aTapShowsWhatIsNear() {
        val gauges = PanelGame.FlatOut2.gauges!!()
        fun marks() = drawn(frame(), gauges = gauges).shapes.filter { it.right - it.left == it.bottom - it.top && it.right < 762f }
        val before = marks()
        assertTrue("another driver for each of the seven", before.size >= 21)
        assertTrue(gauges.tapped(frame(), 300f, 400f))
        val after = marks()
        assertTrue(after.maxOf { it.right - it.left } > before.maxOf { it.right - it.left })
        assertTrue(gauges.tapped(frame(), 300f, 400f))
        assertEquals(before.size, marks().size)
        val none = drawn(frame(Field.Scene to 0))
        assertTrue(none.has("NO MAP"))
        assertFalse(gauges.tapped(frame(Field.Scene to 0), 300f, 400f))
    }

    @Test fun aDerbyHasWhoIsLeftAndTheTimeForAHit() {
        val derby = arrayOf(Field.Event to 3, Field.Laps to 0, Field.Lap to 0)
        val v = frame(*derby, Field.TimeLeft to 27999).also {
            it.driver(5, "RAY CARTER", 6, wrecked = true)
            it.driver(6, "FRANK MALCOV", 7, wrecked = true)
        }
        val pen = drawn(v)
        for (text in listOf("REMAINING", "6", "/8", "CONTACT TIMER", "27")) assertTrue(text, pen.has(text))
        for (text in listOf("POSITION", "LAP")) assertFalse(text, pen.has(text))
        assertEquals(2, pen.texts.count { it.text == "OUT" })
    }

    @Test fun aStuntHasTheRoundAndWhatItBrought() {
        fun stunt(aim: Int, score: Int, vararg more: Pair<Field, Int>) =
            frame(Field.Event to 2, Field.Aim to aim, Field.Score to score, Field.Lap to 1, Field.Laps to 3, Field.Dial to 29, Field.Scene to 0, *more).also { v ->
                for (i in 0 until 8) v.reached(i, -1, -1)
            }
        val first = drawn(stunt(3, 2829))
        for (text in listOf("ROUND", "1", "/3", "HEIGHT", "28.29", "ANGLE", "29°", "93")) assertTrue(text, first.has(text))
        assertFalse("nobody has a result yet", first.has("JACK BENTON"))
        assertTrue(drawn(stunt(9, 10005)).let { it.has("DISTANCE") && it.has("100.05") })
        assertTrue(drawn(stunt(10, 1234)).let { it.has("TIME") && it.has("12.34") })
        assertTrue(drawn(stunt(2, 1234)).let { it.has("SCORE") && it.has("1234") })
        val third = drawn(stunt(3, 0, Field.Lap to 3).also { for (i in 0 until 8) it.reached(i, 13901 - i, 5000 + i) })
        for (text in names + listOf("139.01", "50.00", "138.94", "50.07", "R1", "R2")) assertTrue(text, third.has(text))
        val second = drawn(stunt(3, 0, Field.Lap to 2).also { for (i in 0 until 8) it.reached(i, -1, 5000 + i) })
        assertTrue(second.has("R1") && !second.has("R2"))
    }

    private fun GamePanelFrame.reached(row: Int, before: Int, last: Int) {
        values[Field.Points.ordinal + row * FlatOut2Offsets.SIZE + 4] = before
        values[Field.Points.ordinal + row * FlatOut2Offsets.SIZE + 5] = last
    }

    @Test fun whatThePageDrawsLeavesTheGamesScreen() {
        val gauges = PanelGame.FlatOut2.gauges!!()
        val all = setOf(Item.Map, Item.Speed, Item.Rank, Item.Lap, Item.Foe)
        assertEquals("the map stays while the page has none", all - Item.Map, gauges.draws(Pictures(emptyMap())))
        assertEquals(all, gauges.draws(Pictures(emptyMap(), known = mapOf("course" to FloatArray(4)))))
    }
}

private object FlatOut2Offsets {
    const val SIZE = 7
}
