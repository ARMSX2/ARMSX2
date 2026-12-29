// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class OkamiGaugesTest {
    private val gauges = OkamiGauges()

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().apply { for ((field, value) in values) this.values[field.ordinal] = value }
    private fun GamePanelFrame.put(at: Int, vararg numbers: Int) = also { numbers.copyInto(it.values, Field.Points.ordinal + at) }

    private fun text(text: String, size: Int) =
        FloatArray(size) { part -> text.drop(part * 3).take(3).foldIndexed(0) { i, all, c -> all or (c.code shl i * 8) }.toFloat() }

    private val long = (1..400).joinToString(" ") { "w$it" }
    private val tables = mapOf(
        "names" to (0 until 0xd0 + 0x39).map { text(mapOf(0x10 to "Divine Retribution", 0x1a to "Tsumugari", 0xd1 to "Kamiki Village", 0xd3 to "Shinshu Field", 0xd4 to "Hana Valley")[it].orEmpty(), 12) }.reduce(FloatArray::plus),
        "goals" to text("Destroy the Boulder!", 12) + text("Who went and\nblocked the path?", 330) + text("Festival", 12) + text(long.take(990), 330),
        "area" to floatArrayOf(0f, 0f, 512f, 512f, 10f, 0f, 0f, 100f, 100f, 400f, 300f),
        "ways" to floatArrayOf(3f, 38f, -500f, -500f, 0f, 20f, 4f, 3f, 500f, 0f, -20f, 0f),
    )

    private fun page(v: GamePanelFrame, height: Float = 896f, streets: Boolean = true) =
        NotingPen(height, Pictures(emptyMap(), hasStreets = streets, known = tables)).also { gauges.sample(v, 0); it.page(gauges, v) }

    private val playing = frame(
        Field.Health to 1000, Field.Capacity to 1800, Field.Magic to 40000, Field.MagicCap to 61440, Field.Stamina to 150, Field.StaminaCap to 200,
        Field.Money to 168580, Field.Experience to 197, Field.Orbs to 12, Field.OrbsCap to 100, Field.Special to 14, Field.Held to 11, Field.Equipped to 1,
        Field.Scene to 3, Field.Chapter to 2, Field.Powers to 0x50, Field.Goals to 2,
    ).put(18, 0, 1)

    @Test fun whatHeHasIsThere() {
        val page = page(playing)
        for (text in listOf("168580", "14", "197", "12/100", "150", "Kamiki Village", "Tsumugari", "Divine", "Retribution", "Destroy the Boulder!", "Festival"))
            assertTrue("$text: ${page.texts}", page.has(text))
    }

    @Test fun onlyTheTechniquesThatHeKnowsAreThere() {
        val page = page(playing)
        assertTrue(page.has("Sunrise") && page.has("Power") && page.has("Slash"))
        assertFalse(page.has("Bloom"))
        playing.values[Field.Powers.ordinal] = 0x7fff
        val all = page(playing)
        assertEquals("each can be tapped", 15, all.places.count { it.left > 800f })
        playing.values[Field.Powers.ordinal] = 0
        assertTrue(page(playing).places.none { it.left > 800f })
    }

    @Test fun aTapShowsHowATechniqueIsDrawn() {
        assertTrue(page(playing).tapOn("Power"))
        val open = page(playing)
        assertTrue("above the lesson", open.has("Power Slash"))
        assertFalse(open.has("Kamiki Village"))
        assertTrue(open.tapOn("Sunrise"))
        val other = page(playing)
        assertEquals("in its place and above the lesson", 2, other.texts.count { it.text == "Sunrise" })
        // The same once more goes back to the map, and so does a tap on the lesson.
        assertTrue(other.places.first { it.left > 800f }.let { other.tap(it.left + 5f, it.top + 5f, false) })
        assertTrue(page(playing).has("Kamiki Village"))
        assertTrue(page(playing).tapOn("Power"))
        assertTrue(page(playing).tap(300f, 300f, false))
        assertTrue(page(playing).has("Kamiki Village"))
    }

    @Test fun aWayOutHasItsNameOnceHeHasBeenThere() {
        assertFalse(page(playing).has("Shinshu Field"))
        playing.put(24, 1 shl 6)
        assertTrue("${page(playing).texts}", page(playing).has("Shinshu Field"))
        assertFalse(page(playing).has("Hana Valley"))
        playing.put(23, 1 shl 3)
        assertTrue(page(playing).has("Hana Valley"))
        assertFalse("without the map", page(playing, streets = false).has("Hana Valley"))
    }

    @Test fun aLessonGoesWithItsTechnique() {
        assertTrue(page(playing).tapOn("Power"))
        playing.values[Field.Powers.ordinal] = 0x10
        assertTrue("an earlier state was loaded", page(playing).has("Kamiki Village"))
        playing.values[Field.Powers.ordinal] = 0x50
        assertTrue(page(playing).has("Kamiki Village"))
    }

    @Test fun theJournalIsReadTapByTap() {
        assertTrue(page(playing).tapOn("Festival"))
        val first = page(playing)
        assertTrue("${first.texts}", first.texts.any { it.text.startsWith("Who went and blocked") })
        assertFalse(first.has("Kamiki Village"))
        assertTrue(first.tap(300f, 300f, false))
        // The longest text takes more than one page, and all of it comes.
        val seen = ArrayList<String>()
        for (tap in 0 until 20) {
            val page = page(playing)
            if (page.has("Kamiki Village")) break
            page.texts.filter { it.text.startsWith("w") }.flatMapTo(seen) { it.text.split(' ') }
            assertTrue(page.tap(300f, 300f, false))
        }
        assertEquals(long.take(990).split(' '), seen)
        assertTrue(page(playing).has("Kamiki Village"))
        // A second tap on the row closes it too.
        assertTrue(page(playing).tapOn("Festival"))
        val row = page(playing).places.first { it.left < 100f && it.top > 600f }
        row.act(false)
        assertTrue(page(playing).has("Kamiki Village"))
    }

    @Test fun theJournalClosesWhenThereIsNothingToDo() {
        assertTrue(page(playing).tapOn("Festival"))
        playing.values[Field.Goals.ordinal] = 0
        val page = page(playing)
        assertTrue(page.has("Kamiki Village"))
        assertFalse(page.has("Festival"))
        playing.values[Field.Goals.ordinal] = 2
        playing.put(18, 200, -1)
        assertTrue("a number that is not in the journal", page(playing).texts.count { it.text == "Log Book" } >= 2)
    }

    @Test fun wildNumbersAreNoTrouble() {
        val wild = GamePanelFrame().also { v -> for (i in v.values.indices) v.values[i] = if (i % 2 == 0) -1 else Int.MAX_VALUE }
        for (height in listOf(800f, 896f, 1049f)) for (streets in listOf(true, false)) page(wild, height, streets)
        for (i in wild.values.indices) wild.values[i] = Int.MIN_VALUE
        page(wild)
    }

    @Test fun theMapOfAPlaceGoesWithIt() {
        assertEquals(GamePanelNative.DISC_PART, gauges.ofScene)
        for (name in listOf("map", "area", "floor0", "line8")) assertFalse(name, gauges.stays(name))
        for (name in listOf("paper", "strokes", "lesson4", "letters", "names", "goals")) assertTrue(name, gauges.stays(name))
        assertEquals(0, gauges.changing)
    }

    @Test fun onlyWhatThePageHasLeavesTheScreen() {
        assertEquals(setOf(Item.Health, Item.Magic, Item.Stamina, Item.Money, Item.HeroPoints), gauges.draws(Pictures(emptyMap())))
    }
}
