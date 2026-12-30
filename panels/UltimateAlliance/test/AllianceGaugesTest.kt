// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.i18n.I18n
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import kotlin.math.abs

class AllianceGaugesTest {
    private val down = 1 shl 16
    private val led = 1 shl 17
    private val powers = 28
    private val goals = 32
    private val marks = 40

    private fun GamePanelFrame.put(at: Int, vararg values: Int) = also { values.copyInto(it.values, Field.Points.ordinal + at) }

    /** Three heroes, of whom the first player leads the second. Nobody is in the last place. */
    private fun playing(vararg values: Pair<Field, Int>) = GamePanelFrame().also { v ->
        for ((field, value) in listOf(
            Field.Scene to 12345, Field.Selected to 1, Field.Members to 3, Field.Money to 156752, Field.Goals to 1, Field.Unexplored to 77,
            Field.East to 400, Field.North to -1700, Field.Facing to 45, *values,
        )) v.values[field.ordinal] = value
        v.put(0, 1, (0 shl 16) or 51, (46 shl 16) or 46, 2760, 67, down, 0)
        v.put(7, 33 or (25 shl 8), (121 shl 16) or 259, (27 shl 16) or 207, 41621, 560, 45 or led, 0)
        v.put(14, 99, (259 shl 16) or 259, (207 shl 16) or 207, 0, 0, 100 or (50 shl 8), 0xcc3366)
        v.put(powers, (27 shl 8) or 3, 0, (80 shl 8) or 1, 1)
    }

    private fun GamePanelFrame.mark(index: Int, kind: Int, east: Int, north: Int) =
        put(marks + index, (kind shl 28) or ((east / 4 and 0x3fff) shl 14) or (north / 4 and 0x3fff))

    /** What [Pictures.numbers] gives for a picture that stands for these. */
    private fun numbers(vararg values: Int) = FloatArray(values.size) { Float.fromBits(values[it]) }

    private fun texts(size: Int, vararg texts: String) = numbers(
        *texts.flatMap { text -> text.padEnd(size, '\u0000').chunked(4).map { four -> four.foldIndexed(0) { i, sum, c -> sum or (c.code shl 8 * i) } } }.toIntArray(),
    )

    /** A map of 400 pixels each way, with its upper left corner at -200 and 1000. */
    private fun mapOf(perPixel: Float) = mapOf(
        "map" to FloatArray(0),
        "mapat" to numbers(*listOf(-200f, 1000f, perPixel, 400f, 400f).map { it.toRawBits() }.toIntArray()),
    )

    private val names = mapOf(
        "goals" to texts(164, "Stark Tower", "To Battle a God", "Defeat Dr. Doom.", "Find it", "2 of 5 found"),
        "heroes" to texts(32, "Blade", "Black Panther", "Silver Surfer", ""),
        "powers" to texts(32, "Stab", "", "", "", "Pounce", "", "Master Hunter", "Panther's Might", *Array(8) { "" }),
    )

    /** Without the game's sign a mark is a disc on a black one, of which this is the black one. */
    private fun isMark(shape: NotingPen.Shape) = abs(shape.right - shape.left - 46f * .64f) < .01f

    private fun drawn(
        v: GamePanelFrame, images: Map<String, FloatArray> = names, gauges: AllianceGauges = AllianceGauges(), height: Float = 896f,
    ) = NotingPen(height, Pictures(emptyMap(), known = images)).also { it.page(gauges, v) }

    // They cross from C++ as bare numbers.
    @Test fun theEmulatorPutsItsValuesWhereThePageLooks() {
        val path = "panels/UltimateAlliance/Layout.h"
        val header = File(generateSequence(File("").absoluteFile) { it.parentFile }.first { File(it, path).isFile }, path).readText()
        fun names(declaration: String) = header.substringAfter(declaration).substringAfter('{').substringBefore('}').lines()
            .map { it.substringBefore("//").trim().trimEnd(',') }.filter { it.isNotEmpty() }
        fun value(name: String) = header.substringAfter(" $name = ").substringBefore(';').substringBefore(',')
        assertEquals(
            listOf("ALLIANCE_LEVEL", "ALLIANCE_HEALTH", "ALLIANCE_ENERGY", "ALLIANCE_TO_NEXT", "ALLIANCE_PROGRESS", "ALLIANCE_GAUGES", "ALLIANCE_COLOUR", "ALLIANCE_HERO_SIZE"),
            names("enum AllianceHero : u32"),
        )
        assertEquals(listOf("ALLIANCE_DOWN = 1 << 16", "ALLIANCE_LED = 1 << 17"), names("enum AllianceState : u32"))
        assertEquals(listOf("POWER_THERE = 1", "POWER_READY = 2", "POWER_COST = 256"), names("enum AlliancePower : u32"))
        assertEquals(listOf("Goal", "Person", "Door", "Shield", "Case"), names("enum class AllianceMark : u32"))
        assertEquals(
            listOf("4", "ALLIANCE_TEAM * ALLIANCE_HERO_SIZE", "ALLIANCE_POWERS + ALLIANCE_POWER_COUNT", "ALLIANCE_GOALS + ALLIANCE_GOAL_COUNT"),
            listOf("ALLIANCE_TEAM", "ALLIANCE_POWERS", "ALLIANCE_GOALS", "ALLIANCE_MARKS").map(::value),
        )
        assertEquals(
            listOf("4", "8", "0x10000", "4", "32", "164"),
            listOf("ALLIANCE_POWER_COUNT", "ALLIANCE_GOAL_COUNT", "GOAL_EXTRA", "ALLIANCE_STEP", "ALLIANCE_NAME", "ALLIANCE_LINE").map(::value),
        )
    }

    @Test fun everyHeroHasGaugesAndNumbers() {
        for (height in listOf(800f, 896f, 1016f)) {
            val pen = drawn(playing(), height = height)
            for (text in listOf("BLADE", "BLACK PANTHER", "SILVER SURFER", "LV 1", "LV 33", "LV 99", "121/259", "27/207", "41,621 XP", "2,760 XP", "156,752", "KO", "+25"))
                assertTrue("$height: $text", pen.has(text))
            assertFalse("who is down has no number", pen.has("0/51"))
            assertFalse("the last level", pen.has("0 XP"))
            assertFalse("nobody", pen.has("LV 0") || pen.has("HERO 4"))
            assertFalse("no points", pen.has("+0"))
        }
        assertTrue("before the names are there", drawn(playing(), emptyMap()).has("HERO 2"))
    }

    @Test fun aGaugeIsAsLongAsWhatIsLeft() {
        fun bars(health: Int): List<Float> {
            val v = playing().put(8, (health shl 16) or 200)
            // The second card: its bars are the only shapes of that height that begin where they do.
            val pen = drawn(v)
            val frames = pen.shapes.filter { it.right - it.left in 180f..320f && it.bottom - it.top in 20f..35f }
            return pen.shapes.filter { bar -> frames.any { it !== bar && bar.left == it.left + 3 && bar.top == it.top + 3 && bar.bottom == it.bottom - 3 } }
                .map { it.right - it.left }
        }
        val full = bars(200)
        val half = bars(100)
        assertEquals("two for each, but none for who is down", 5, full.size)
        assertEquals(5, half.size)
        assertEquals(full[1] / 2, half[1], .01f)
        assertEquals("something is left", 6f, bars(1)[1], .01f)
        assertEquals("nothing", 4, bars(0).size)
    }

    @Test fun thePowersAreThoseOfWhoIsLed() {
        val pen = drawn(playing())
        for (text in listOf("Pounce", "27 Energy", "Master Hunter", "80 Energy", "Panther's Might", "45%")) assertTrue(text, pen.has(text) || pen.texts.any { text.startsWith(it.text) })
        assertFalse("another hero's", pen.has("Stab"))
        assertFalse("nothing on this button", pen.has("POWER 2"))

        val blade = drawn(playing(Field.Selected to 0).put(powers, (5 shl 8) or 3, 0, 0, 0))
        assertTrue(blade.has("Stab") && blade.has("5 Energy"))
        assertTrue("before the names are there", drawn(playing(), emptyMap()).has("POWER 1"))

        val full = playing()
        full.values[Field.Points.ordinal + 7 + 5] = 100 or led
        assertTrue(drawn(full).has("READY"))
    }

    @Test fun oneGoalIsBelowTheMapAndATapShowsAll() {
        val v = playing(Field.Goals to 2).put(goals, 0, 0x10000 or (2 shl 8) or 5)
        val gauges = AllianceGauges()
        val images = names + mapOf(5f)
        val pen = drawn(v, images, gauges)
        for (text in listOf("STARK TOWER", "To Battle a God", "Defeat Dr. Doom.", "ALL 2")) assertTrue(text, pen.has(text))
        assertFalse(pen.has("Find it") || pen.has("2/5"))

        assertTrue(pen.tapOn("ALL 2"))
        pen.page(gauges, v)
        for (text in listOf("To Battle a God", "Find it", "2 of 5 found", "2/5", "MAP")) assertTrue(text, pen.has(text))
        assertEquals("the map is not on the page", setOf(Item.Party, Item.Magic, Item.Money), gauges.draws(Pictures(emptyMap(), known = images)))
        assertTrue(pen.tapOn("MAP"))
        pen.page(gauges, v)
        assertFalse(pen.has("Find it"))
        assertEquals(setOf(Item.Party, Item.Magic, Item.Money, Item.Map), gauges.draws(Pictures(emptyMap(), known = images)))

        assertTrue(pen.tapOn("ALL 2"))
        gauges.reset()
        pen.page(gauges, v)
        assertFalse("another level", pen.has("Find it"))
    }

    @Test fun theGoalsTakeThePlaceOfAMapThatIsNotThere() {
        val v = playing(Field.Goals to 2).put(goals, 0, 0x10000 or (2 shl 8) or 5)
        assertTrue(drawn(v).has("Find it"))
        val none = drawn(playing(Field.Goals to 0))
        assertTrue(none.has("NONE"))
        assertTrue("nothing to tap", none.places.isEmpty())
        assertTrue("before the texts are there", drawn(playing(), emptyMap()).has("OBJECTIVE 1"))
    }

    @Test fun aTapOnTheMapShowsWhatIsNear() {
        val gauges = AllianceGauges()
        val v = playing(Field.Nearby to 1).mark(0, 2, 600, -2000)
        val images = names + mapOf(20f)
        fun door(): NotingPen.Shape = drawn(v, images, gauges).shapes.first { isMark(it) }
        val before = door()
        val hint = I18n.get("secondScreen.gauges.tapZoom")
        assertTrue(drawn(v, images, gauges).has(hint))
        assertTrue(drawn(v, images, gauges).tap(300f, 300f, false))
        assertFalse("it would lie on the walls", drawn(v, images, gauges).has(hint))
        val after = door()
        val middle = 16 + 650 / 2f
        assertTrue("it is farther from the middle", (after.left + after.right) / 2 - middle > ((before.left + before.right) / 2 - middle) + 20)
        assertTrue(drawn(v, images, gauges).tap(300f, 300f, false))
        assertEquals(before.left, door().left, .01f)
        assertFalse("a hold", drawn(v, images, gauges).tap(300f, 300f, true))
        assertFalse("a level that is small anyway", drawn(v, names + mapOf(1f)).tap(300f, 300f, false))
    }

    @Test fun whatIsNearTurnsWithTheCameraAndTheLevelStandsStill() {
        val gauges = AllianceGauges()
        fun page(turned: Int): NotingPen {
            val v = playing(Field.Nearby to 1, Field.Turned to turned).mark(0, 2, 600, -2000)
            gauges.sample(v, 0)
            return drawn(v, names + mapOf(20f), gauges)
        }
        assertEquals("the level and his arrow", listOf(0f, 45f), page(-300).turns)
        assertEquals(page(0).shapes.toString(), page(-900).shapes.toString())
        assertFalse(page(0).has("N"))
        assertTrue(page(0).tap(300f, 300f, false))
        assertEquals(listOf(-30f, 15f), page(-300).turns)
        assertTrue("the door", movedAroundTheMiddle(::page) >= 2)
        assertTrue("it belongs to the map that is on the page", Field.Turned in gauges.ofMap)
    }

    @Test fun aMarkIsWhereTheGameHasIt() {
        fun at(kind: Int, east: Int, north: Int): Pair<Float, Float>? {
            val with = drawn(playing(Field.Nearby to 1).mark(0, kind, east, north), names + mapOf(10f))
            return with.shapes.firstOrNull { isMark(it) }?.let { (it.left + it.right) / 2 to (it.top + it.bottom) / 2 }
        }
        val middle = at(0, 1800, -1000)!!
        assertEquals("the middle of the map", 16 + 650 / 2f, middle.first, .1f)
        val north = at(0, 1800, 0)!!
        assertEquals(middle.first, north.first, .1f)
        val east = at(0, 2800, -1000)!!
        assertEquals("north is up, and both ways are the same", middle.second - north.second, east.first - middle.first, .1f)
        assertTrue(east.first > middle.first)
        val far = at(0, 30000, -1000)!!
        assertEquals("a goal waits at the edge", 16 + 650 - 29f, far.first, .1f)
        assertEquals(16 + 29f, at(1, -30000, -1000)!!.first, .1f)
        assertTrue("a door does not", at(2, 30000, -1000)!!.first > 700)
        assertEquals("no such mark", null, at(7, 1800, -1000))
    }

    @Test fun theMapAndTheGoalsAreLoadedAgainWhenTheyChange() {
        val gauges = AllianceGauges()
        assertEquals(listOf(2 or 4, 2 or 4 or 8), listOf(gauges.changing, gauges.ofScene))
        assertEquals(77, gauges.painted(playing()))
        for (name in listOf("letters", "capitals", "display")) assertTrue(name, gauges.stays(name))
        for (name in listOf("map", "mapat", "goals", "heroes", "powers", "face0", "banner3", "power00")) assertFalse(name, gauges.stays(name))
    }

    @Test fun theGamesOwnStaysUntilThePageHasItsPictures() {
        assertEquals("the faces are there only after the game has drawn them", setOf(Item.Money), AllianceGauges().draws(Pictures(emptyMap())))
        assertEquals(setOf(Item.Party, Item.Magic, Item.Money), AllianceGauges().draws(Pictures(emptyMap(), known = names)))
        assertEquals(setOf(Item.Party, Item.Magic, Item.Money, Item.Map), AllianceGauges().draws(Pictures(emptyMap(), known = names + mapOf(5f))))
    }
}
