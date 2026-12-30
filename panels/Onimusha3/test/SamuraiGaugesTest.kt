// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class SamuraiGaugesTest {
    private val items = setOf(Item.Health, Item.Magic, Item.Energy, Item.Ammunition, Item.Clock)

    /** Samanosuke with six weapons, two kinds of arrows and three things. */
    private fun playing(vararg values: Pair<Field, Int>) = GamePanelFrame().also { v ->
        for ((field, value) in listOf(
            Field.Health to 1100, Field.Capacity to 1600, Field.Magic to 700, Field.MagicCap to 1000, Field.Level to 41,
            Field.Experience to 250, Field.ExperienceCap to 1000, Field.Orbs to 3, Field.OrbsCap to 5, Field.Held to 1, Field.Special to 2, Field.Clip to 57, Field.TimeLeft to -1,
            Field.East to 100, Field.North to 50, Field.Facing to 90, Field.Scene to 1, *values,
        )) v.values[field.ordinal] = value
        v.points(0 to 0b1101, 1 to 1, 2 to (1 or (600 shl 4)), 3 to (1 or (300 shl 4)), 5 to (1 or (1 shl 1)), 6 to (1 or (2 shl 1)))
        v.points(22 to 99, 23 to 57, 28 to (0x160 shl 16 or 3), 29 to (0x161 shl 16 or 1), 30 to (0x162 shl 16 or 12))
    }

    private fun GamePanelFrame.points(vararg points: Pair<Int, Int>) = also { for ((place, value) in points) it.values[Field.Points.ordinal + place] = value }

    /** Two rooms side by side, and a sign that belongs to the second one. */
    private val map = mapOf(
        "rooms" to floatArrayOf(100f, 100f, .4f, .5f, 300f, 100f, .4f, .5f),
        "floors" to floatArrayOf(0f, 100f, 100f, 200f, 100f, 100f, 200f, 1f, 300f, 100f, 400f, 100f, 300f, 200f),
        "outlines" to floatArrayOf(0f, 100f, 100f, 200f, 200f, 1f, 300f, 100f, 400f, 200f),
        "pieces" to floatArrayOf(2f, 1f, 0f, 14f, 20f, 10f, 10f, 320f, 120f),
        "thingnumbers" to floatArrayOf(0x160.toFloat(), 0x161.toFloat(), 0x162.toFloat()),
    )

    private fun drawn(v: GamePanelFrame, known: Map<String, FloatArray> = map, gauges: SamuraiGauges = SamuraiGauges(), height: Float = 896f): NotingPen {
        for (now in listOf(1000L, 1000L + SamuraiGauges.WAIT_MS)) gauges.sample(v, now)
        return NotingPen(height, Pictures(emptyMap(), known = known)).also { it.page(gauges, v) }
    }

    // They cross from C++ as bare numbers.
    @Test fun theEmulatorPutsItsValuesWhereThePageLooks() {
        val path = "pcsx2/GamePanels/GamePanels.h"
        val header = File(generateSequence(File("").absoluteFile) { it.parentFile }.first { File(it, path).isFile }, path).readText()
        fun value(name: String) = header.substringAfter(" $name = ").substringBefore(';').substringBefore(',')
        assertEquals(
            listOf("0", "16", "1", "21", "SAMURAI_ARM + SAMURAI_ARMS", "6", "SAMURAI_SHOT + SAMURAI_GRENADES", "36", "5", "16", "8"),
            listOf("STATES", "ROOMS", "ARM", "ARMS", "SHOT", "GRENADES", "THING", "THINGS", "SOULS", "NO_MAP", "HERO_SHIFT").map { value("SAMURAI_$it") },
        )
    }

    @Test fun thePageWaitsForTheGamesPictures() {
        val gauges = SamuraiGauges()
        val none = Pictures(emptyMap())
        val v = playing()
        assertFalse(gauges.sample(v, 1000))
        assertEquals("until then the game shows its own", emptySet<Item>(), gauges.draws(none))
        assertTrue("and the page nothing", NotingPen(896f).also { it.page(gauges, v) }.let { it.texts.isEmpty() && it.shapes.isEmpty() })
        assertEquals("they are there", items, gauges.draws(Pictures(emptyMap(), known = mapOf("frame" to FloatArray(0)))))
        assertFalse(gauges.sample(v, 1000 + SamuraiGauges.WAIT_MS - 1))
        assertTrue("the page does without them", gauges.sample(v, 1000 + SamuraiGauges.WAIT_MS))
        assertEquals(items, gauges.draws(none))
        gauges.sample(playing(Field.InMenu to 1), 9000)
        assertEquals("the game's menu has the same gauge", emptySet<Item>(), gauges.draws(none))
        gauges.reset()
        assertEquals(emptySet<Item>(), gauges.draws(none))
    }

    @Test fun thePageHasWhatOneHas() {
        val pen = drawn(playing())
        for (text in listOf("41", "Lv2", "Lv3", "99", "57", "3", "12")) assertTrue(text, pen.has(text))
        assertFalse("only weapons that get better have a level", pen.has("Lv1"))
        assertFalse("one thing needs no number", pen.has("1"))
        assertEquals("arrows without an end", 1, drawn(playing(Field.Clip to -1)).texts.count { it.text == "-" })
        assertFalse(drawn(playing(Field.Special to 0)).let { it.has("99") || it.has("57") })
        // Only what the other hero has.
        val jacques = drawn(playing(Field.Scene to 0x101, Field.Held to 0x17, Field.Special to 0).points(13 to (1 or (1 shl 1) or (400 shl 4))))
        assertEquals(1, jacques.texts.count { it.text.startsWith("Lv") })
        assertEquals("grenades", 1, drawn(playing(Field.Scene to 0x201, Field.Held to 0x20, Field.Special to 6, Field.Clip to 7)).texts.count { it.text == "7" })
    }

    @Test fun theClockShowsWhileThereIsOne() {
        assertFalse(drawn(playing()).texts.any { ":" in it.text })
        assertTrue(drawn(playing(Field.TimeLeft to 8300)).has("1:23"))
        assertTrue(drawn(playing(Field.TimeLeft to 100)).has("0:01"))
    }

    @Test fun theMagicOfEachWeaponIsAsLongAsWhatIsLeft() {
        fun lines(v: GamePanelFrame) = drawn(v).shapes.filter { it.left > 830f && it.bottom - it.top in 6.9f..7.1f }.map { it.right - it.left }
        val held = lines(playing(Field.Held to 0x0d))
        assertEquals("of the one in hand it is in the gauge", .7f, held[1] / held[0], .001f)
        val others = lines(playing(Field.Held to 0))
        assertEquals(.6f, others[1] / others[0], .001f)
        assertEquals(.3f, others[3] / others[2], .001f)
        assertEquals("more than there can be", 1f, lines(playing(Field.Held to 0, Field.MagicCap to 100)).let { it[1] / it[0] }, .001f)
    }

    @Test fun aTapOnTheMapBringsItNear() {
        val gauges = SamuraiGauges()
        val v = playing()
        val pen = drawn(v, gauges = gauges)
        assertFalse(pen.has("NO MAP"))
        assertTrue(pen.tap(400f, 500f, false))
        pen.page(gauges, v)
        assertTrue("and another one back", pen.tap(400f, 500f, false))
        for (scene in listOf(16, 0x110)) {
            val none = drawn(playing(Field.Scene to scene).points(0 to 0))
            assertTrue(none.has("NO MAP"))
            assertFalse(none.tap(400f, 500f, false))
        }
        assertTrue("before the map is there", drawn(v, emptyMap()).has("NO MAP"))
        assertFalse("rooms that the map does not show", drawn(playing().points(0 to 1)).has("NO MAP"))
    }

    @Test fun manyThingsComeOneAfterTheOther() {
        val gauges = SamuraiGauges()
        val v = playing().also { v -> for (i in 0 until 20) v.points(28 + i to (0x160 + i shl 16 or 60 + i)) }
        val pen = drawn(v, gauges = gauges)
        fun counts() = pen.texts.mapNotNull { it.text.toIntOrNull() }.filter { it in 60..79 }
        assertEquals((60..68).toList(), counts())
        for (next in listOf(69..77, 78..79, 60..68)) {
            assertTrue(pen.tap(600f, 800f, false))
            pen.page(gauges, v)
            assertEquals(next.toList(), counts())
        }
        pen.tap(600f, 800f, false)
        pen.page(gauges, playing())
        assertTrue("fewer than before", pen.has("12"))
        assertFalse("all have room", pen.tap(600f, 800f, false))
    }

    @Test fun nothingOutOfTheOrdinaryBreaksThePage() {
        for (height in listOf(896f, 1048f)) {
            for (known in listOf(emptyMap(), map)) {
                drawn(GamePanelFrame(), known, height = height)
                for (value in listOf(-1, 1000, Int.MIN_VALUE, Int.MAX_VALUE)) drawn(GamePanelFrame().also { it.values.fill(value) }, known, height = height)
            }
        }
        val broken = mapOf("rooms" to floatArrayOf(1f, 2f, 3f, 4f), "floors" to floatArrayOf(7f, 1f, 1f, 1f, 1f, 1f, 1f), "outlines" to floatArrayOf(-1f, 1f, 1f, 1f, 1f))
        drawn(playing(), broken)
    }
}
