// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class HunterGaugesTest {
    private val items = setOf(Item.Health, Item.Magic, Item.Weapon, Item.Money, Item.Foe, Item.Clock, Item.Style)

    /** Dante in the third mission. */
    private fun playing(vararg values: Pair<Field, Int>) = GamePanelFrame().also { v ->
        for ((field, value) in listOf(
            Field.Health to 4200, Field.Capacity to 5000, Field.Magic to 1800, Field.MagicCap to 3600, Field.Money to 987654, Field.Held to 2,
            Field.Equipped to 1, Field.Weapons to 0b1110111, Field.TimeLeft to -1, Field.Scene to 2, Field.Room to 0, *values,
        )) v.values[field.ordinal] = value
        v.things(1 to 99, 4 to 3, 8 to 5, 14 to 1, 19 to 1, 21 to 1)
        listOf(0, 3, 0, 0, 1, 5, 2, 1, 3, 4, 0, 2 or (1 shl 2)).forEachIndexed { i, value -> v.values[Field.Points.ordinal + 48 + i] = value }
    }

    private fun GamePanelFrame.things(vararg counts: Pair<Int, Int>) = also { for ((number, count) in counts) it.values[Field.Points.ordinal + number] = count }

    /** Two views. The first one has two parts of the map, 200 by 100 and 100 by 100 dots. */
    private val map = mapOf("pieces" to floatArrayOf(
        1f, 0f, 0f, 0f, 0f, 0f, 0f, 0f, 0f,
        0f, 0f, 0f, 0f, 0f, 200f, 100f, 100f, 100f,
        0f, 1f, 0f, 0f, 0f, 100f, 100f, 300f, 200f,
        1f, 2f, 1f, 0f, 0f, 50f, 300f, 0f, 0f,
    ))

    private fun drawn(v: GamePanelFrame, known: Map<String, FloatArray> = map, gauges: HunterGauges = HunterGauges(), height: Float = 896f): NotingPen {
        for (now in listOf(1000L, 1000L + HunterGauges.WAIT_MS)) gauges.sample(v, now)
        return NotingPen(height, Pictures(emptyMap(), known = known)).also { it.page(gauges, v) }
    }

    /** What is drawn letter by letter. */
    private fun NotingPen.letters() = texts.filter { it.text.length == 1 }.joinToString("") { it.text }

    // They cross from C++ as bare numbers.
    @Test fun theEmulatorPutsItsValuesWhereThePageLooks() {
        val path = "pcsx2/GamePanels/GamePanels.h"
        val header = File(generateSequence(File("").absoluteFile) { it.parentFile }.first { File(it, path).isFile }, path).readText()
        fun value(name: String) = header.substringAfter(" $name = ").substringBefore(';').substringBefore(',')
        assertEquals(
            listOf("48", "HUNTER_THINGS", "3", "HUNTER_HEART + HUNTER_HEARTS", "8", "HUNTER_LEVEL + HUNTER_LEVELS", "10", "8", "12"),
            listOf("HUNTER_THINGS", "HUNTER_HEART", "HUNTER_HEARTS", "HUNTER_LEVEL", "HUNTER_LEVELS", "HUNTER_AREA", "HUNTER_AREAS", "HUNTER_PERSON_SHIFT", "HUNTER_SWORDS_SHIFT").map(::value),
        )
    }

    @Test fun thePageWaitsForTheGamesPictures() {
        val gauges = HunterGauges()
        val none = Pictures(emptyMap())
        val v = playing()
        assertFalse(gauges.sample(v, 1000))
        assertEquals("until then the game shows its own", emptySet<Item>(), gauges.draws(none))
        assertTrue("and the page nothing", NotingPen(896f).also { it.page(gauges, v) }.let { it.texts.isEmpty() && it.shapes.isEmpty() })
        assertEquals("they are there", items, gauges.draws(Pictures(emptyMap(), known = mapOf("gauges" to FloatArray(0)))))
        assertFalse(gauges.sample(v, 1000 + HunterGauges.WAIT_MS - 1))
        assertTrue("the page does without them", gauges.sample(v, 1000 + HunterGauges.WAIT_MS))
        assertEquals(items, gauges.draws(none))
        gauges.sample(playing(Field.InMenu to 1), 9000)
        assertEquals("the game's menu has gauges of its own", emptySet<Item>(), gauges.draws(none))
        gauges.reset()
        assertEquals(emptySet<Item>(), gauges.draws(none))
    }

    @Test fun thePageHasWhatOneHas() {
        val pen = drawn(playing())
        assertTrue("987654" in pen.letters())
        for (text in listOf("MISSION 3", "Vendetta", "Submachine Guns", "LEVEL MAX", "LEVEL 2", "Rebellion", "Merciless", "Handguns", "Shotgun", "Electro Heart", "Vital Star S", "Gold Orb"))
            assertTrue(text, pen.has(text))
        for (text in listOf("Missile Launcher", "Vital Star L", "Quick Heart", "NO DATA")) assertFalse(text, pen.has(text))
        assertTrue("of a blue orb", "3/4" in pen.letters())
        assertTrue("a gun has only three", drawn(playing(Field.Held to 1, Field.Equipped to 3)).let { it.has("LEVEL 4") && it.has("LEVEL MAX") })
        assertEquals("no such level", 1, drawn(playing(Field.Equipped to 2)).texts.count { "LEVEL" in it.text })
    }

    @Test fun theBarsAreAsLongAsWhatIsLeft() {
        fun bars(v: GamePanelFrame) = drawn(v).shapes.filter { it.bottom - it.top in 8f..18f && it.right - it.left > 100 && it.top < 200 }.map { it.right - it.left }
        val bars = bars(playing())
        assertEquals("the ground of each and then the bar", 4, bars.size)
        assertEquals(.84f, bars[1] / bars[0], .001f)
        assertEquals(.5f, bars[3] / bars[2], .001f)
        assertEquals("nothing left", 2, bars(playing(Field.Health to 0, Field.Magic to 0)).size)
        assertEquals("more than there can be", 1f, bars(playing(Field.Health to 9000)).let { it[1] / it[0] }, .001f)
        bars(playing(Field.Capacity to 0, Field.MagicCap to 0))
    }

    @Test fun eachPersonHasOtherArms() {
        fun of(person: Int, swords: Int, map: Int = 2) = drawn(playing(Field.Scene to (map or (person shl 8) or (swords shl 12)), Field.Held to 0))
        assertTrue(of(1, 1, 22).let { it.has("Cutlaseer") && it.has("Darts") && it.has("MISSION 3") })
        assertTrue(of(2, 2).let { it.has("Sparda") && it.has("Nightmare") })
        assertTrue(of(0, 3).let { it.has("Force Edge") && it.has("Submachine Guns") })
        assertTrue("no person that there is not", of(9, 9).has("Force Edge"))
        assertFalse("no mission", drawn(playing(Field.Scene to 19)).texts.any { "MISSION" in it.text })
        assertTrue(drawn(playing(Field.Scene to 17)).has("MISSION 18"))
    }

    @Test fun aGreatFoeTakesThePlaceOfTheMission() {
        val pen = drawn(playing(Field.FoeHealth to 300, Field.FoeCapacity to 1200, Field.Foe to 4))
        assertTrue("ORANGGUERRA" in pen.letters())
        assertFalse(pen.has("MISSION 3"))
        val bars = pen.shapes.filter { it.left > 716f && it.top < 200 && it.right - it.left > 100 && it.bottom - it.top < 20 }.map { it.right - it.left }
        assertEquals("the ground and a quarter", 4f, bars[0] / bars[1], .001f)
        for (foe in listOf(0, 3, 57, 99)) drawn(playing(Field.FoeCapacity to 1200, Field.Foe to foe))
    }

    @Test fun theMapHasThePartsOfItsView() {
        fun parts(v: GamePanelFrame, known: Map<String, FloatArray> = map) =
            drawn(v, known).shapes.filter { it.left > 14f && it.right < 840f && it.bottom - it.top > 100 && it.top > 150f && it.bottom < 750f }
        val shown = parts(playing())
        assertEquals(2, shown.size)
        assertEquals("the first one is twice as wide", 2f, (shown[0].right - shown[0].left) / (shown[1].right - shown[1].left), .001f)
        assertEquals("beside each other", shown[0].right, shown[1].left, .01f)
        assertEquals("one below the other", shown[0].bottom, shown[1].top, .01f)
        assertEquals("in the middle", 430f, (shown[0].left + shown[1].right) / 2, .01f)
        assertEquals(1, parts(playing(Field.Room to 1)).size)
        assertTrue(drawn(playing()).has("GROUND VIEW"))
        for (v in listOf(playing(Field.Room to -1), playing(Field.Room to 5))) assertTrue(drawn(v).let { it.has("NO DATA") && !it.has("GROUND VIEW") })
        assertTrue("before the map is there", drawn(playing(), emptyMap()).has("NO DATA"))
        assertTrue("a part of it is missing", drawn(playing(), mapOf("pieces" to map["pieces"]!!.copyOf(14))).has("NO DATA"))
    }

    @Test fun theHeartsAreThereAndManyOfThemAfterATap() {
        fun NotingPen.hearts() = texts.map { it.text }.filter { "Heart" in it }.toSet()
        assertEquals("three have room", setOf("Aqua Heart", "Electro Heart", "Healing Heart"), drawn(playing()).hearts())
        val many = playing().things(15 to 1)
        val gauges = HunterGauges()
        val pen = drawn(many, gauges = gauges)
        assertEquals("the one in the amulet", setOf("Electro Heart"), pen.hearts())
        assertTrue(pen.tapOn("Electro Heart"))
        pen.page(gauges, many)
        assertEquals(setOf("Aqua Heart", "Aerial Heart", "Electro Heart", "Healing Heart"), pen.hearts())
        assertTrue(pen.tapOn("Electro Heart"))
        pen.page(gauges, many)
        assertEquals(setOf("Electro Heart"), pen.hearts())
        assertTrue("none at all", drawn(playing(Field.InMenu to 0).also { it.values.fill(0, Field.Points.ordinal, Field.Points.ordinal + 51) }).hearts().isEmpty())
    }

    @Test fun theClockAndTheWordComeWithTheGame() {
        assertFalse(drawn(playing()).letters().contains(":"))
        assertTrue("1:23:50" in drawn(playing(Field.TimeLeft to 8350)).letters())
        assertTrue("0:00:00" in drawn(playing(Field.TimeLeft to 0)).letters())
        val words = listOf("Show Time!!", "Are You Ready?", "Bingo!", "Come On!", "Don't Worry")
        for ((i, word) in words.withIndex()) assertEquals(listOf(word), drawn(playing(Field.Style to i + 1)).texts.map { it.text }.filter { it in words })
        for (style in listOf(0, 6)) assertTrue(drawn(playing(Field.Style to style)).texts.none { it.text in words })
    }

    @Test fun nothingOutOfTheOrdinaryBreaksThePage() {
        for (height in listOf(896f, 1048f)) {
            drawn(GamePanelFrame(), emptyMap(), height = height)
            drawn(GamePanelFrame().also { it.values.fill(-1) }, height = height)
            drawn(GamePanelFrame().also { it.values.fill(1000) }, height = height)
            drawn(GamePanelFrame().also { it.values.fill(Int.MIN_VALUE) }, height = height)
        }
    }
}
