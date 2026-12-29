// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class ThiefGaugesTest {
    private val hideout = 6
    private val open = 0x100
    private val everything = 0xe0 // what a level has to get: a key, a vault and a sprint

    /** In the first level of the second world, which has two more that are open. */
    private fun playing(vararg values: Pair<Field, Int>) = GamePanelFrame().also { v ->
        for ((field, value) in listOf(
            Field.Scene to 2, Field.Room to 0, Field.Lives to 12, Field.Charms to 1, Field.Money to 87, Field.Bottles to 25, Field.BottlesCap to 40,
            Field.Progress to 34, Field.Powers to 0b1000101, Field.Selected to 2, *values,
        )) v.values[field.ordinal] = value
        v.level(2, 0, 0xf or everything or open or (734 shl 16))
        v.level(2, 1, 1 or open)
        v.level(2, 2, everything or open)
        v.level(2, 3, everything)
        v.world(2, 1 or (4 shl 8) or (3 shl 16) or (1 shl 24))
        v.world(4, 1 or (6 shl 8))
        v.level(4, 0, 0x21 or open)
    }

    private fun GamePanelFrame.level(world: Int, level: Int, bits: Int) { values[Field.Points.ordinal + (world - 1) * 9 + level] = bits }
    private fun GamePanelFrame.world(world: Int, bits: Int) { values[Field.Points.ordinal + 45 + world - 1] = bits }

    private fun drawn(v: GamePanelFrame, gauges: ThiefGauges = ThiefGauges(), height: Float = 896f) = NotingPen(height).also { it.page(gauges, v) }

    // They cross from C++ as bare numbers.
    @Test fun theEmulatorPutsItsValuesWhereThePageLooks() {
        val path = "pcsx2/GamePanels/GamePanels.h"
        val header = File(generateSequence(File("").absoluteFile) { it.parentFile }.first { File(it, path).isFile }, path).readText()
        fun names(declaration: String) = header.substringAfter(declaration).substringAfter('{').substringBefore('}').lines()
            .map { it.substringBefore("//").trim().trimEnd(',') }.filter { it.isNotEmpty() }
        fun value(name: String) = header.substringAfter(" $name = ").substringBefore(';').substringBefore(',')
        assertEquals(listOf("5", "9", "THIEF_WORLDS + 1", "7", "24", "THIEF_LEVELS + 2"),
            listOf("THIEF_WORLDS", "THIEF_LEVELS", "THIEF_HIDEOUT", "THIEF_MOVES", "THIEF_NAME", "THIEF_PARTS").map(::value))
        assertEquals(listOf("THIEF_WORLDS_AT + THIEF_WORLDS", "4", "3", "'T'", "'z'", "'s'"),
            listOf("THIEF_EXTRAS_AT", "THIEF_EXTRAS", "THIEF_EXTRA_SIZE", "THIEF_CLOCK", "THIEF_BOSS", "THIEF_HEALTH").map(::value))
        assertEquals(
            listOf("THIEF_VISITED = 1", "THIEF_KEY = 2", "THIEF_VAULT = 4", "THIEF_SPRINT = 8", "THIEF_HAS = 16", "THIEF_OPEN = 256", "THIEF_BEST = 0x10000"),
            names("enum ThiefLevel : u32"),
        )
        assertEquals(listOf("THIEF_KNOWN = 1", "THIEF_GATE = 2"), names("enum ThiefWorld : u32"))
    }

    @Test fun aWorldHasItsCountersAndItsLevels() {
        for (height in listOf(800f, 896f, 1016f)) {
            val pen = drawn(playing(), height = height)
            for (text in listOf("WORLD 2", "87", "12", "25", "/40", "34%", "LEVEL 1", "LEVEL 2", "LEVEL 3")) assertTrue("$height: $text", pen.has(text))
            assertFalse("the game does not have it on its map yet", pen.has("LEVEL 4"))
            assertFalse("this level has clues", drawn(playing(Field.BottlesCap to 0, Field.Bottles to 0), height = height).has("CLUES"))
        }
    }

    private fun GamePanelFrame.extras(vararg numbers: Int) = also { numbers.copyInto(it.values, Field.Points.ordinal + 50) }

    @Test fun aLevelHasCountersOfItsOwn() {
        val none = arrayOf(Field.Bottles to 0, Field.BottlesCap to 0)
        val pen = drawn(playing(*none, Field.Money to -1).extras('N'.code, 17, 50, 'T'.code, 754, 0))
        for (text in listOf("12", "17", "/50", "1:15", "TIME")) assertTrue(text, pen.has(text))
        for (text in listOf("-1", "COINS", "CLUES", "BOSS")) assertFalse(text, pen.has(text))
        assertTrue("the last seconds with tenths", drawn(playing(*none).extras('T'.code, 94, 0)).has("9.4"))
        assertTrue(drawn(playing(*none).extras('T'.code, 100, 0)).has("0:10"))
        val alone = drawn(playing(*none).extras('F'.code, 3, 0))
        assertTrue(alone.has("3"))
        assertFalse(alone.has("/0"))
    }

    @Test fun aBossHasABar() {
        fun red(left: Int): Float {
            val pen = drawn(playing(Field.Bottles to 0, Field.BottlesCap to 0, Field.Money to -1).extras('z'.code, left, 4))
            assertTrue(pen.has("BOSS"))
            assertFalse(pen.has("$left"))
            val boxes = pen.shapes.filter { it.top > 700 && it.bottom - it.top < 60 && it.right - it.left < 400 }
            return (boxes.last().right - boxes.last().left) / boxes.maxOf { it.right - it.left }
        }
        assertEquals(1f, red(100), .001f)
        assertEquals(.35f, red(35), .001f)
    }

    @Test fun healthIsABarOfParts() {
        fun boxes(left: Int) = drawn(playing().extras('s'.code, left, 5)).shapes.size
        assertEquals(boxes(5), boxes(0))
        assertEquals("one for each part", 5, boxes(3) - drawn(playing()).shapes.size)
    }

    @Test fun aWorldCountsWhatThereIsToGet() {
        val pen = drawn(playing())
        for (text in listOf("4", "3", "1")) assertTrue(text, pen.has(text))
        assertEquals("a key, a vault and a sprint in three levels", 3, pen.texts.count { it.text == "/3" })
        val keys = drawn(playing(Field.Scene to 4))
        assertTrue(keys.has("6") && keys.has("/1"))
        assertEquals("nothing else there", 1, keys.texts.count { it.text.startsWith("/") && it.text != "/40" })
    }

    @Test fun theBestTimeIsThereWhileThereIsRoom() {
        assertTrue(drawn(playing()).has("1:13"))
        val v = playing()
        v.level(2, 0, 0x7 or everything or open or (734 shl 16))
        assertFalse("without the sprint it is none", drawn(v).has("1:13"))
        val many = playing()
        for (level in 2..6) many.level(2, level, everything or open)
        assertFalse(drawn(many).has("1:13"))
    }

    @Test fun theMovesAreThoseHeHas() {
        val pen = drawn(playing())
        for (move in listOf("Dive", "Slow", "Stun", "L2", "R2")) assertTrue(move, pen.has(move))
        for (move in listOf("Roll", "Mine", "Fast", "Decoy")) assertFalse(move, pen.has(move))
        assertEquals("beside the button too", 2, pen.texts.count { it.text == "Slow" })
        val none = drawn(playing(Field.Selected to -1))
        assertFalse("in a car", none.has("L2") || none.has("Dive"))
    }

    @Test fun aTapOnTheMapMakesItLarge() {
        val gauges = ThiefGauges()
        val v = playing()
        val pen = drawn(v, gauges)
        assertTrue(pen.tap(300f, 300f, false))
        pen.page(gauges, v)
        assertFalse("the list is gone", pen.has("LEVEL 3"))
        assertTrue(pen.tap(300f, 300f, false))
        pen.page(gauges, v)
        assertTrue(pen.has("LEVEL 3"))
        assertFalse("beside the map", pen.tap(1000f, 300f, false))
    }

    @Test fun theHideoutHasTheWorldsHeKnows() {
        val gauges = ThiefGauges()
        val v = playing(Field.Scene to hideout, Field.Room to 4, Field.BottlesCap to 0, Field.Bottles to 0)
        val pen = drawn(v, gauges)
        for (text in listOf("THE HIDEOUT", "WORLD 2", "WORLD 4", "87", "12", "34%")) assertTrue(text, pen.has(text))
        for (world in listOf(1, 3, 5)) assertFalse("$world", pen.has("WORLD $world"))
        assertEquals("only what he knows can be tapped", 2, pen.places.size)

        assertTrue(pen.tapOn("WORLD 4"))
        pen.page(gauges, v)
        assertTrue(pen.has("LEVEL 1"))
        assertFalse(pen.has("WORLD 2") || pen.has("LEVEL 2"))
        assertTrue("back to all of them", pen.tap(300f, 300f, false))
        pen.page(gauges, v)
        assertTrue(pen.has("THE HIDEOUT"))

        assertTrue(pen.tapOn("WORLD 4"))
        gauges.reset()
        pen.page(gauges, v)
        assertTrue("another scene", pen.has("THE HIDEOUT"))
    }

    @Test fun parisHasTheCountersOnly() {
        val pen = drawn(playing(Field.Scene to 0, Field.Room to 3, Field.BottlesCap to 0, Field.Bottles to 0, Field.Progress to 0))
        for (text in listOf("PARIS", "87", "12", "0%")) assertTrue(text, pen.has(text))
        assertFalse(pen.has("CLUES") || pen.has("LEVEL 1"))
        assertTrue(pen.places.isEmpty())
    }

    @Test fun thePageTakesTheColourOfItsWorld() {
        val gauges = ThiefGauges()
        assertTrue(gauges.sample(playing(), 0))
        assertFalse("still there", gauges.sample(playing(), 100))
        assertTrue(gauges.sample(playing(Field.Scene to 4), 200))
        assertTrue(gauges.sample(playing(Field.Scene to hideout), 300))
        assertFalse("the one of Paris", gauges.sample(playing(Field.Scene to 0), 400))
    }

    @Test fun theMapsAreLoadedForEachWorldAndTheIconsForEachLevel() {
        val gauges = ThiefGauges()
        assertEquals(listOf(2, 4), listOf(gauges.ofScene, gauges.changing))
        for (name in listOf("world2", "part2_10", "places2")) assertFalse(name, gauges.stays(name))
        for (name in listOf("letters", "digits", "gold", "sly", "mask", "names", "vault", "coin")) assertTrue(name, gauges.stays(name))
        val levels = (0..6).flatMap { world -> (0..8).map { gauges.painted(playing(Field.Scene to world, Field.Room to it)) } }
        assertEquals("another number for each level, and never 0", levels.filter { it != 0 }.toSet().size, levels.size)
        assertEquals(gauges.painted(playing()), gauges.painted(playing(Field.Money to 5, Field.Lives to 3)))
    }

    @Test fun allOfTheCountersLeaveTheGamesScreen() {
        val gauges = ThiefGauges()
        val all = setOf(Item.Health, Item.Goal, Item.Score, Item.Money, Item.Clock, Item.Foe)
        assertEquals(all, gauges.draws(Pictures(emptyMap())))
        val pen = drawn(playing(), gauges)
        assertTrue(pen.tap(300f, 300f, false))
        assertEquals("they are not on the large map", emptySet<Item>(), gauges.draws(Pictures(emptyMap())))
        gauges.reset()
        assertEquals(all, gauges.draws(Pictures(emptyMap())))
    }
}
