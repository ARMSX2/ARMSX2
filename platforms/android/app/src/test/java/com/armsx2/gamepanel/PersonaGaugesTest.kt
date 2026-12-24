// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class PersonaGaugesTest {
    private val gauges = PersonaGauges()

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().apply { for ((field, value) in values) this.values[field.ordinal] = value }
    private fun GamePanelFrame.put(at: Int, vararg numbers: Int) = also { numbers.copyInto(it.values, Field.Points.ordinal + at) }

    /** A row of a table of names. */
    private fun entry(name: String, vararg numbers: Int) = FloatArray(10).also { row ->
        numbers.forEachIndexed { i, number -> row[i] = number.toFloat() }
        for (part in 0 until 7) row[3 + part] = name.drop(part * 3).take(3).foldIndexed(0) { i, all, c -> all or (c.code shl i * 8) }.toFloat()
    }

    private fun cells(floor: Int) = FloatArray(25 * 16).also { it[0] = floor.toFloat() }

    private val tables = mapOf(
        "personas" to entry("nothing") + entry("Sylph", 15) + entry("Izanagi", 1),
        "skills" to entry("nothing") + entry("Garu", 2, 4) + entry("Skewer", 1, 5) + entry("Resist Ice"),
        "foes" to entry("nothing") + entry("Twenty letters at all", 5, 928, 100),
        "cells" to cells(7),
    )
    private val pictures = numbers(tables)

    /** Pictures that stand for numbers, as [Pictures.numbers] takes them. */
    private fun numbers(tables: Map<String, FloatArray>) = Pictures(tables.mapValues { (_, numbers) ->
        val pixels = IntArray(numbers.size * 2) { numbers[it / 2].toBits() ushr (if (it % 2 == 0) 16 else 0) and 0xffff or (255 shl 24) }
        Bitmap.createBitmap(pixels, pixels.size, 1, Bitmap.Config.ARGB_8888)
    })

    private fun page(v: GamePanelFrame, with: Pictures = pictures) = NotingPen(896f, with).also { gauges.sample(v, 0); it.page(gauges, v) }

    private val town = frame(
        Field.PersonaPlace to 1, Field.Members to 1, Field.Money to 48250, Field.Day to 30, Field.Weather to 2, Field.TimeOfDay to 4,
        Field.Scene to 1, Field.PersonaLevel to 11, Field.Missing to 1547,
    ).put(0, 171 shl 16 or 215, 88 shl 16 or 133, 1 shl 21 or (16 shl 25))
        .put(12, 1 or (2 shl 16), 3).put(16, 1 or (11 shl 9) or (1 shl 16), 0, 2 or (24 shl 9))
        .put(35, 0x12122, 1 or (4 shl 5) or (2 or (10 shl 5) shl 16), 3 or (1 shl 5) or 0x200 or (4 or (1 shl 5) or 0x400 shl 16))

    @Test fun theLinksAndTheVirtuesAreThereInTheTown() {
        val page = page(town)
        for (text in listOf("48,250", "171", "88", "Sylph", "11", "1547", "Fool", "Rank 4", "MAX", "Reverse", "Broken", "Courage"))
            assertTrue("$text: ${page.texts}", page.has(text))
        assertFalse("what the persona can do is behind a tap", page.has("Garu"))
    }

    @Test fun theDateIsThatOfTheYear() {
        for ((day, text) in listOf(0 to "4/1", 29 to "4/30", 30 to "5/1", 274 to "12/31", 275 to "1/1", 333 to "2/28", 334 to "3/1", 364 to "3/31")) {
            town.values[Field.Day.ordinal] = day
            assertTrue("$day", page(town).has(text))
        }
        for ((day, text) in listOf(0 to "F", 30 to "Su", 31 to "M", 52 to "M", 36 to "Sa")) {
            town.values[Field.Day.ordinal] = day
            assertTrue("$day", page(town).has(text))
        }
        town.values[Field.Day.ordinal] = -1
        assertFalse(page(town).texts.any { '/' in it.text && it.text.first() in '1'..'9' })
    }

    @Test fun aTapShowsThePersonasAndAnotherTheLinksAgain() {
        val first = page(town)
        val strip = first.places.single()
        assertTrue(first.tap(strip.left + 5, strip.top + 5, false))
        val open = page(town)
        for (text in listOf("Garu", "4 SP", "Skewer", "5% HP", "Resist Ice", "Izanagi", "24")) assertTrue("$text: ${open.texts}", open.has(text))
        assertFalse(open.has("Rank 4"))
        assertTrue(open.tapOn("S.LINK"))
        assertTrue(page(town).has("Rank 4"))
    }

    @Test fun withoutLinksThereIsNothingToGoBackTo() {
        val page = page(town.put(36, 0, 0))
        assertTrue(page.has("Garu"))
        assertTrue(page.places.isEmpty())
    }

    private val fight = frame(Field.PersonaPlace to 3, Field.Members to 1, Field.Scene to 2, Field.Nearby to 1)
        .put(0, 0, 0, 1 shl 21 or (16 shl 25)).put(12, 1).put(16, 2 or (16 shl 9) or (1 shl 16))

    @Test fun anEnemyHasWhatIsKnownAboutIt() {
        fun affinities(vararg kinds: Int) = kinds.foldIndexed(0) { i, all, kind -> all or (kind shl i * 3) }
        val page = page(fight.put(35, 1 or (24 shl 9), affinities(0, 1, 2, 3, 4, 5, 6), 1 shl 20))
        for (text in listOf("Twenty letters at all", "24", "-", "Wk", "Str", "Nul", "Rpl", "Drn", "?", "Down", "Garu"))
            assertTrue("$text: ${page.texts}", page.has(text))
        assertTrue("the way to all personas", page.tapOn("Garu"))
        assertTrue(page(fight).has("ENEMIES"))
        assertTrue(page(fight).tapOn("ENEMIES"))
        fight.values[Field.Nearby.ordinal] = 3
        val three = page(fight)
        assertFalse("there is no room for it", three.has("Garu"))
        assertTrue(three.has("Izanagi"))
        fight.values[Field.Nearby.ordinal] = 1
        assertEquals("its level is a secret, and so is all else", 8, page(fight.put(35, 1, affinities(6, 6, 6, 6, 6, 6, 6))).texts.count { it.text == "?" })
    }

    @Test fun theMapLeavesTheScreenOnlyWhenItIsOnThePage() {
        val v = frame(Field.PersonaPlace to 2, Field.Mapped to 7, Field.Members to 1, Field.East to 100, Field.North to -100)
        fun drawn(with: Pictures = pictures) = gauges.apply { sample(v, 0) }.draws(with)
        assertEquals(setOf(Item.Party, Item.Clock, Item.Map), drawn())
        assertEquals("the cells of the floor before", setOf(Item.Party, Item.Clock), drawn(numbers(tables + ("cells" to cells(8)))))
        assertEquals("before they are there", setOf(Item.Party, Item.Clock), drawn(Pictures(emptyMap())))
        assertEquals(7, gauges.painted(v))
        val strip = page(v).places.maxBy { it.top }
        assertTrue(page(v).tap(strip.left + 5, strip.top + 5, false))
        assertEquals("the personas have its place", setOf(Item.Party, Item.Clock), drawn())
        assertTrue(page(v).tapOn("MAP"))
        assertEquals(setOf(Item.Party, Item.Clock, Item.Map), drawn())
        v.values[Field.Mapped.ordinal] = 0
        assertEquals(setOf(Item.Party, Item.Clock), drawn())
        gauges.reset()
        assertEquals(emptySet<Item>(), gauges.draws(pictures))
    }

    @Test fun onlyThePersonaAndTheFloorAreLoadedAgain() {
        assertEquals(listOf("persona", "cells"), listOf("persona", "cells", "personas", "letters", "card1", "face2").filterNot(gauges::stays))
        assertEquals(GamePanelNative.DISC_PART, gauges.ofScene)
        assertEquals(2 * GamePanelNative.DISC_PART, gauges.changing)
    }
}
