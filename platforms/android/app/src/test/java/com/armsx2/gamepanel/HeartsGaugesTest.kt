// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class HeartsGaugesTest {
    private val none = Pictures(emptyMap())

    private fun member(
        v: GamePanelFrame, place: Int, who: Int, health: Int, most: Int, level: Int, weapon: Int = 0, worn: List<Int> = emptyList(),
        items: List<Int> = emptyList(),
    ) {
        val at = Field.Points.ordinal + 9 + place * 11
        fun pack(list: List<Int>, i: Int) = (0 until 4).sumOf { (list.getOrNull(i * 4 + it) ?: 0) shl it * 8 }
        val values = listOf(
            health shl 16 or most, 3 shl 16 or 7, who or (level shl 16), 45, 2700 + place, 57 shl 16 or 44, weapon, pack(worn, 0), pack(worn, 1), pack(items, 0),
            pack(items, 1),
        )
        for ((i, value) in values.withIndex()) v.values[at + i] = value
        v.values[Field.Members.ordinal] = v.values[Field.Members.ordinal] or (1 shl place)
    }

    private fun playing(vararg values: Pair<Field, Int>, items: List<Int> = listOf(8, 8, 8, 1)) = GamePanelFrame().also { v ->
        for ((field, value) in listOf(Field.Money to 96117, Field.Secrets to 60, Field.SecretsCap to 99, *values)) v.values[field.ordinal] = value
        for ((i, c) in "Ship: Cabin".withIndex()) v.values[Field.Points.ordinal + i / 4] += c.code shl i % 4 * 8
        for ((i, spell) in listOf(20 or 0x10000, 0, 16).withIndex()) v.values[Field.Points.ordinal + 6 + i] = spell
        member(v, 0, 0, 61, 63, 40, 100, listOf(0x26, 0x29), items)
        member(v, 1, 1, 48, 48, 38, 109, items = listOf(5))
        member(v, 2, 9, 30, 72, 42)
        v.values[Field.Points.ordinal + 42] = 14 shl 16 or 17
        v.values[Field.Points.ordinal + 44] = 8 shl 16 or 9
    }

    private fun drawn(v: GamePanelFrame, gauges: HeartsGauges = HeartsGauges()) = NotingPen(896f).also { it.page(gauges, v) }

    @Test fun thePartyIsThereWithItsNumbers() {
        val pen = drawn(playing())
        for (text in listOf("Ship: Cabin", "Donald", "Beast", "61", "/63", "30", "/72", "40", "38", "42", "2700", "2701", "2702", "14/17", "8/9", "60/99")) {
            assertTrue(text, pen.has(text))
        }
        assertFalse("he has not learned that one", pen.has("0/0"))
    }

    @Test fun oneCanBeAlone() {
        val v = playing()
        v.values[Field.Members.ordinal] = 1
        val pen = drawn(v)
        assertTrue(pen.has("61"))
        assertFalse(pen.has("Donald") || pen.has("Beast"))
        v.values[Field.Members.ordinal] = 0
        assertTrue("nobody", drawn(v).texts.isEmpty())
    }

    @Test fun theSameThingIsThereOnce() {
        val pen = drawn(playing())
        assertTrue(pen.has("x3"))
        assertFalse(pen.has("x1"))
        assertFalse(drawn(playing(items = listOf(1, 2, 3))).texts.any { it.text.startsWith("x") })
    }

    @Test fun aTapShowsWhatAnotherOneHas() {
        val gauges = HeartsGauges()
        val v = playing()
        val pen = drawn(v, gauges)
        // His name is on his own card, and over both of the lists.
        fun named(name: String) = pen.texts.count { it.text == name }
        assertEquals(listOf(3, 1, 1), listOf("Sora", "Donald", "Beast").map(::named))
        assertTrue(pen.tapOn("Beast"))
        pen.page(gauges, v)
        assertEquals(listOf(1, 1, 3), listOf("Sora", "Donald", "Beast").map(::named))
        assertTrue("he has nothing", pen.texts.count { it.text == "---" } >= 2)
        v.values[Field.Members.ordinal] = 3
        pen.page(gauges, v)
        assertEquals("he is gone", listOf(3, 1, 0), listOf("Sora", "Donald", "Beast").map(::named))
    }

    @Test fun aLongListTakesTheRoomOfTheShortcuts() {
        val gauges = HeartsGauges()
        val v = playing(items = (1..8).toList())
        val pen = drawn(v, gauges)
        assertTrue("the shortcuts", pen.has("SHORTCUT"))
        assertTrue("how many more", pen.texts.any { it.text.startsWith("+ ") })
        assertTrue("a tap", pen.tapOn("ITEMS"))
        pen.page(gauges, v)
        assertFalse("all of them", pen.has("SHORTCUT") || pen.texts.any { it.text.startsWith("+ ") })
        assertTrue("another tap", pen.tapOn("ITEMS"))
        pen.page(gauges, v)
        assertTrue("and back", pen.has("SHORTCUT"))
        assertFalse("all of a short one is there", drawn(playing()).tapOn("ITEMS"))
    }

    @Test fun theFoesBarHasNoNumber() {
        val without = drawn(playing())
        for (health in listOf(0, 1, 299, 300, 301, 1500, 99999)) {
            val pen = drawn(playing(Field.FoeHealth to health, Field.FoeCapacity to 99999))
            assertTrue(pen.shapes.size > without.shapes.size)
            assertEquals("only HP", without.texts.size + 1, pen.texts.size)
        }
    }

    @Test fun onlyWhatComesFromTheDiscStaysInAnotherPlace() {
        val gauges = HeartsGauges()
        assertEquals(listOf("menu", "names", "letters", "marks", "words"), listOf("face0", "face1", "face2", "title", "menu", "names", "letters", "marks", "words").filter(gauges::stays))
        assertEquals(0, gauges.changing)
        assertEquals(setOf(Item.Health, Item.Magic, Item.Party, Item.Foe), gauges.draws(none))
    }
}
