// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class DawnGaugesTest {
    private val items = setOf(Item.Health, Item.Magic, Item.Energy, Item.Party, Item.Money, Item.Crew)

    /** Soki with Ohatsu, on a map, with three things. */
    private fun playing(vararg values: Pair<Field, Int>) = GamePanelFrame().also { v ->
        for ((field, value) in listOf(
            Field.Health to 3000, Field.Capacity to 4000, Field.Money to 1234, Field.Orbs to 41, Field.Experience to 690, Field.Style to 1,
            Field.Destination to 0xa06, Field.Scene to scene(7, 0, 2), *values,
        )) v.values[field.ordinal] = value
        v.points(0 to 0b1100, 3 to -1)
        v.points(32 to of(3000, 4000), 33 to of(700, 1000), 34 to of(500, 2000), 35 to (42 or (9 shl 8) or (3 shl 16)), 36 to place(100, 200, 90), 37 to 348250)
        v.points(38 to of(900, 1000), 39 to of(501, 502), 40 to 0, 41 to (100 or (10 shl 8)), 42 to place(106, 206, 0), 43 to 0)
        v.points(44 to of(15 shl 8, 3 shl 8 or 1), 45 to (30 shl 8 or 0x50))
    }

    private fun of(low: Int, high: Int) = low or (high shl 16)
    private fun place(x: Int, y: Int, angle: Int) = 1 or (angle shl 1) or (x * 4 shl 10) or (y * 4 shl 21)
    private fun scene(map: Int, one: Int, other: Int) = map or ((one or (29 shl 3)) shl 6) or ((other or (3 shl 3)) shl 15)
    private fun GamePanelFrame.points(vararg points: Pair<Int, Int>) = also { for ((place, value) in points) it.values[Field.Points.ordinal + place] = value }

    private val known = mapOf(
        "ground" to FloatArray(0), "nameplaces" to floatArrayOf(2304f, 50f, 2566f, 90f, 4097f, 70f), "thingnumbers" to floatArrayOf(2304f, 2305f),
    )

    private fun drawn(v: GamePanelFrame, known: Map<String, FloatArray> = this.known, gauges: DawnGauges = DawnGauges(), height: Float = 896f): NotingPen {
        for (now in listOf(1000L, 1000L + DawnGauges.WAIT_MS)) gauges.sample(v, now)
        return NotingPen(height, Pictures(emptyMap(), known = known)).also { it.page(gauges, v) }
    }

    // They cross from C++ as bare numbers.
    @Test fun theEmulatorPutsItsValuesWhereThePageLooks() {
        val path = "pcsx2/GamePanels/GamePanels.h"
        val header = File(generateSequence(File("").absoluteFile) { it.parentFile }.first { File(it, path).isFile }, path).readText()
        fun value(name: String) = header.substringAfter(" $name = ").substringBefore(';').substringBefore(',')
        assertEquals(
            listOf("32", "32", "2", "6", "DAWN_HERO + DAWN_HEROES * DAWN_HERO_SIZE", "40", "63", "6", "9", "5", "4", "0x1000"),
            listOf("ROWS", "HERO", "HEROES", "HERO_SIZE", "THING", "THINGS", "NO_MAP", "WHO_SHIFT", "WHO_BITS", "NOBODY", "ORDERS", "ORDER_NAMES").map { value("DAWN_$it") },
        )
    }

    @Test fun thePageWaitsForTheGamesPictures() {
        val gauges = DawnGauges()
        val none = Pictures(emptyMap())
        val v = playing()
        assertFalse(gauges.sample(v, 1000))
        assertEquals("until then the game shows its own", emptySet<Item>(), gauges.draws(none))
        assertTrue("and the page nothing", NotingPen(896f).also { it.page(gauges, v) }.let { it.texts.isEmpty() && it.shapes.isEmpty() })
        assertEquals("they are there", items, gauges.draws(Pictures(emptyMap(), known = mapOf("signs" to FloatArray(0)))))
        assertFalse(gauges.sample(v, 1000 + DawnGauges.WAIT_MS - 1))
        assertTrue("the page does without them", gauges.sample(v, 1000 + DawnGauges.WAIT_MS))
        assertEquals(items, gauges.draws(none))
        gauges.reset()
        assertEquals(emptySet<Item>(), gauges.draws(none))
    }

    @Test fun thePageHasBothHeroes() {
        val pen = drawn(playing())
        for (text in listOf("3000", "700", "500", "LV 42", "NEXT 348250", "LV 9", "900", "501", "41", "1234", "15", "3", "30")) assertTrue(text, pen.has(text))
        assertEquals("the hero and the weapon", 2, pen.texts.count { it.text == "LV MAX" })
        assertFalse("who cannot change has no power", pen.has("0"))
        assertEquals("no level comes after the last", 1, pen.texts.count { it.text.startsWith("NEXT") })
        val alone = drawn(playing(Field.Scene to scene(7, 0, 5)))
        assertTrue(alone.has("3000"))
        for (text in listOf("900", "501", "LV MAX")) assertFalse(text, alone.has(text))
        // The numbers of the heroes come in the order in which they are played, and the scene has them as they stand in the game.
        assertTrue(drawn(playing(Field.Scene to scene(7, 5, 2), Field.Held to 1)).let { it.has("3000") && !it.has("900") })
    }

    @Test fun theBarsAreAsLongAsWhatIsLeft() {
        fun lines(v: GamePanelFrame) = drawn(v).shapes.filter { it.left > 830f && it.bottom - it.top in 8f..25f && it.right < 1200f }.groupBy { it.top }.values
            .filter { it.size == 2 }.map { (whole, some) -> (some.right - some.left) / (whole.right - whole.left) }
        val bars = lines(playing())
        assertEquals("three of the first, two of the second", 5, bars.size)
        for ((bar, part) in bars.zip(listOf(.75f, .7f, .25f, .9f, 501f / 502))) assertEquals(part, bar, .001f)
        assertEquals("more than there can be", 1f, lines(playing().points(32 to of(5000, 4000)))[0], .001f)
    }

    @Test fun aTapOnTheMapBringsItNear() {
        val gauges = DawnGauges()
        val v = playing()
        val pen = drawn(v, gauges = gauges)
        assertFalse(pen.has("NO MAP"))
        assertTrue(pen.tap(300f, 400f, false))
        pen.page(gauges, v)
        assertTrue("and another one back", pen.tap(300f, 400f, false))
        for (none in listOf(drawn(playing(Field.Scene to scene(63, 0, 2))), drawn(v, emptyMap()))) {
            assertTrue(none.has("NO MAP"))
            assertFalse(none.tap(300f, 400f, false))
        }
    }

    @Test fun manyThingsComeOneAfterTheOther() {
        val gauges = DawnGauges()
        val v = playing().also { v -> for (i in 0 until 7) v.points(44 + i to of(60 + 2 * i shl 8 or 2 * i, 61 + 2 * i shl 8 or 2 * i + 1)) }
        val pen = drawn(v, gauges = gauges)
        fun counts() = pen.texts.mapNotNull { it.text.toIntOrNull() }.filter { it in 60..79 }
        assertEquals((60..65).toList(), counts())
        for (next in listOf(66..71, 72..73, 60..65, 66..71, 72..73)) {
            assertTrue(pen.tap(600f, 800f, false))
            pen.page(gauges, v)
            assertEquals(next.toList(), counts())
        }
        pen.page(gauges, playing())
        assertTrue("fewer than before", pen.has("15"))
        assertFalse("all have room", pen.tap(600f, 800f, false))
    }

    @Test fun nothingOutOfTheOrdinaryBreaksThePage() {
        for (height in listOf(896f, 1048f)) {
            for (known in listOf(emptyMap(), known, mapOf("ground" to FloatArray(0), "nameplaces" to floatArrayOf(1f), "thingnumbers" to FloatArray(0)))) {
                for (near in listOf(false, true)) {
                    val gauges = DawnGauges()
                    if (near) drawn(playing(), gauges = gauges).tap(300f, 400f, false)
                    drawn(GamePanelFrame(), known, gauges, height)
                    for (value in listOf(-1, 1000, Int.MIN_VALUE, Int.MAX_VALUE)) drawn(GamePanelFrame().also { it.values.fill(value) }, known, gauges, height)
                }
            }
        }
    }
}
