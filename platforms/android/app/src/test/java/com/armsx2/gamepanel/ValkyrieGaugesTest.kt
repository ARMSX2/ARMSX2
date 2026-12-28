// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ValkyrieGaugesTest {
    private val gauges = ValkyrieGauges()

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().apply { for ((field, value) in values) this.values[field.ordinal] = value }
    private fun GamePanelFrame.put(at: Int, vararg numbers: Int) = also { numbers.copyInto(it.values, Field.Points.ordinal + at) }

    /** Rows of a table of texts. */
    private fun texts(vararg lines: String) = lines.map { line ->
        FloatArray(14).also { row ->
            for (part in 0 until 11) row[3 + part] = line.drop(part * 3).take(3).foldIndexed(0) { i, all, c -> all or (c.code shl i * 8) }.toFloat()
        }
    }.reduce(FloatArray::plus)

    /** Two rooms with a way between them, and one more that he has not seen. */
    private val rooms = floatArrayOf(5f, 2f) + FloatArray(10) +
        floatArrayOf(70f, 0f, 0f, 0f, 8f, 8f, 0f, 0f, 800f, 800f, 0f, 0f) +
        floatArrayOf(71f, 1f, 8f, 0f, 16f, 8f, 0f, -500f, 1600f, 0f, 900f, 0f) +
        floatArrayOf(72f, 0f, 8f, 0f, 16f, 8f, 0f, 0f, 90000f, 90000f, 9000f, 0f)
    private val exits = floatArrayOf(0f, 790f, 500f, 1f, 1f, 10f, -20f, 1f, 10f, -20f, 0f, 0f, 790f, 500f, 1f, 700f, -20f, 5f, -1f, 0f, 0f)

    private fun outfit(button: Int, items: IntArray, skills: Map<Int, Int>, vararg attacks: Int) =
        FloatArray(69).also { row ->
            row[0] = button.toFloat()
            for (i in 0 until 5) row[1 + i] = (11 * (i + 1)).toFloat()
            for ((i, item) in items.withIndex()) row[6 + i] = item.toFloat()
            for ((skill, progress) in skills) row[15 + skill] = progress.toFloat()
            for ((i, attack) in attacks.withIndex()) row[66 + i] = attack.toFloat()
        }

    private val tables = mapOf(
        "people" to texts("nobody", "Silmeria", "Rufus"),
        "effects" to texts("nothing", "Fire Attack 150%", "Ice Attack 1/2"),
        "places" to texts(*Array(71) { "" }, "Palace"),
        "items" to texts("none", "Long Sword", "Robe", "Ring"),
        "skills" to texts("Regenerate", "Survival", "Purifier", *Array(48) { "S$it" }),
        "foes" to texts("Troll", "Ice Troll"),
        "rooms" to rooms,
        "exits" to exits,
        "attacks" to texts("Bash", "Stab", "Double Swing"),
        "outfits" to FloatArray(69).also { it[0] = 9f } + outfit(0, intArrayOf(1, 0, 2, 0, 0, 3), mapOf(0 to 2625, 1 to 3000, 2 to 30), 3, 0, 1) +
            outfit(1, IntArray(9), (0 until 51).associateWith { 1000 }) + outfit(2, IntArray(9), emptyMap()) + outfit(3, IntArray(9), emptyMap()),
        "field" to floatArrayOf(8f, 50f, 10f, 200f, 250f),
    )
    private val pictures = numbers(tables)

    private fun numbers(tables: Map<String, FloatArray>) = Pictures(emptyMap(), known = tables)

    private fun page(v: GamePanelFrame, with: Pictures = pictures) = NotingPen(896f, with).also { gauges.sample(v, 0); it.page(gauges, v) }

    private fun who(name: Int, level: Int, button: Int, ill: Int = 0) = name or (level shl 8) or (button shl 16) or (ill shl 24)

    private val town = frame(
        Field.ValkyriePlace to 1, Field.Room to 71, Field.Money to 148115, Field.Crystals to 1210, Field.Members to 2, Field.Outfit to 9,
    ).put(0, 637, 1720, 86004, who(1, 23, 0), 0, 1106, 25000, who(2, 7, 1)).put(16, 1 or (2 shl 8))

    private val dungeon = frame(
        Field.ValkyriePlace to 2, Field.Room to 71, Field.Members to 1, Field.Outfit to 9, Field.Mapped to 5, Field.East to 300, Field.North to -40,
        Field.Treasures to 21, Field.Explored to 35, Field.Nearby to 1,
    ).put(0, 5, 10, 1, who(1, 23, 0)).put(18, 2).put(22, 3).put(24, 500 shl 16, 60 shl 16 or 170)

    @Test fun thePartyAndSomebodysEquipmentAreThereInATown() {
        val page = page(town)
        for (text in listOf("Palace", "148,115", "1,210", "Silmeria", "637", "1720", "86,004", "LV 23", "Rufus", "LV 7", "Fire Attack 150%", "Ice Attack 1/2", "None"))
            assertTrue("$text: ${page.texts}", page.has(text))
        for (text in listOf("STR", "11", "Long Sword", "Robe", "Ring", "Regenerate", "62%", "Purifier", "3%", "Survival")) assertTrue("$text: ${page.texts}", page.has(text))
        assertFalse("there is no map to go back to", page.has("Map"))
        assertTrue(page.tapOn("Rufus"))
        val second = page(town)
        assertFalse(second.has("Long Sword"))
        assertTrue("all of them do not fit: ${second.texts}", second.texts.any { it.text.startsWith("+") })
        val more = second.texts.first { it.text.startsWith("+") }.text
        assertTrue(second.tapOn(more))
        val all = page(town)
        assertTrue("${all.texts}", (0 until 48).all { all.has("S$it") } && all.has("Survival"))
        assertTrue(all.tapOn("S47"))
        assertTrue(page(town).has(more))
        assertTrue("another tap changes nothing here", page(town).tapOn("Rufus"))
        assertFalse(page(town).has("Long Sword"))
    }

    @Test fun poisonIsThereAlsoBeforeTheFirstFight() {
        val healthy = page(town).shapes.size
        town.put(3, who(1, 23, 0, 8))
        assertEquals("five bubbles", healthy + 5, page(town).shapes.size)
        town.put(3, who(1, 23, 0, 4))
        assertEquals("the others have a picture only", healthy, page(town).shapes.size)
    }

    @Test fun somebodysEquipmentWaitsForTheRightTable() {
        town.values[Field.Outfit.ordinal] = 10
        val page = page(town)
        assertTrue(page.has("Silmeria"))
        assertFalse("what they had on before", page.has("Long Sword"))
    }

    @Test fun aDungeonHasItsMapAndATapShowsTheEquipment() {
        val first = page(dungeon)
        for (text in listOf("Treasure", "21%", "Map", "35%", "S", "Ice Attack 1/2")) assertTrue("$text: ${first.texts}", first.has(text))
        assertFalse(first.has("Long Sword"))
        assertTrue(first.tapOn("Silmeria"))
        val open = page(dungeon)
        assertTrue(open.has("Long Sword"))
        assertFalse(open.has("Treasure"))
        assertFalse("all of the skills are there already", open.tapOn("Regenerate"))
        assertTrue(open.tapOn("Map"))
        assertTrue(page(dungeon).has("Treasure"))
        assertTrue(page(dungeon).tapOn("Silmeria"))
        assertTrue("on the one that is open", page(dungeon).tapOn("Silmeria"))
        assertTrue(page(dungeon).has("Treasure"))
        dungeon.values[Field.Mapped.ordinal] = 0
        assertFalse("between two rooms", page(dungeon).has("Long Sword"))
        dungeon.values[Field.Mapped.ordinal] = 5
        dungeon.values[Field.Treasures.ordinal] = -1
        assertFalse("there is none to find", page(dungeon).has("Treasure"))
    }

    @Test fun aTapShowsAllThatTheSealstonesDo() {
        assertFalse("there is nothing more", page(town).places.any { it.left < 100 })
        dungeon.put(18, 0x01010101, 0x01010101, 0x02020202, 0x02020202)
        val first = page(dungeon)
        assertTrue("${first.texts}", first.texts.any { it.text.startsWith("+") })
        assertTrue(first.tapOn("Area Effect"))
        val open = page(dungeon)
        assertEquals("all of them", 16, open.texts.count { "Attack" in it.text })
        assertFalse(open.has("Treasure"))
        assertEquals("its place is taken", emptySet<Item>(), gauges.draws(pictures))
        assertTrue(open.tapOn("Area Effect"))
        assertTrue(page(dungeon).has("Treasure"))
    }

    private val fight = frame(
        Field.ValkyriePlace to 3, Field.Members to 2, Field.Outfit to 9, Field.Mapped to 8, Field.ActionPoints to 64, Field.HeatLeft to 81, Field.Leading to 1,
        Field.Nearby to 2, Field.Selected to 1,
    ).put(0, 298, 1720, 5, who(1, 23, 0, 0x80), 979, 1106, 5, who(2, 7, 3, 1 or 0x20)).put(22, 1687 shl 16 or 3447, 0, 1500 shl 16 or 2000, 270)
        .put(30, 1265 shl 16 or 1792, 180 or (60 shl 9), 300 shl 16 or 50, 1000 shl 16, 1700 shl 16 or 1000, 200, 0, 300 shl 16 or 1)

    @Test fun japaneseNamesStayOnTheGameScreen() {
        val page = ValkyrieGauges(japanese = true)
        page.sample(fight, 0)
        assertEquals(setOf(Item.Heat, Item.Energy, Item.Map), page.draws(pictures))
        val pen = NotingPen(896f, Pictures(emptyMap()))
        pen.page(page, fight)
        for (text in listOf("LV 23", "298 / 1720", "Next", "30%")) assertTrue(text, pen.has(text))
    }

    @Test fun aFightHasThePartyAndTheFoes() {
        val page = page(fight)
        for (text in listOf("AP", "64", "Heat", "81", "Silmeria", "298", "Rufus", "979", "Troll", "Ice Troll")) assertTrue("$text: ${page.texts}", page.has(text))
        assertFalse("not in a fight", page.has("LV 23"))
        for (text in listOf("Double Swing", "Bash")) assertTrue("$text: ${page.texts}", page.has(text))
        assertFalse(page.has("Stab"))
        fight.values[Field.Outfit.ordinal] = 10
        assertFalse("the attacks from before", page(fight).has("Bash"))
        assertTrue(page.places.isEmpty())
    }

    @Test fun whatIsOnThePageLeavesTheScreen() {
        fun drawn(v: GamePanelFrame, with: Pictures = pictures) = gauges.apply { sample(v, 0) }.draws(with)
        val gaugesOfAFight = setOf(Item.Health, Item.Foe, Item.Heat, Item.Energy)
        assertEquals(emptySet<Item>(), drawn(town))
        assertEquals(setOf(Item.Map), drawn(dungeon))
        assertEquals("before the map is there", emptySet<Item>(), drawn(dungeon, Pictures(emptyMap())))
        assertEquals("the one of the dungeon before", emptySet<Item>(), drawn(dungeon, numbers(tables + ("rooms" to rooms.copyOf().also { it[0] = 6f }))))
        assertTrue(page(dungeon).tapOn("Silmeria"))
        assertEquals("the equipment has its place", emptySet<Item>(), drawn(dungeon))
        assertTrue(page(dungeon).tapOn("Map"))
        assertEquals(setOf(Item.Map), drawn(dungeon))
        assertEquals(gaugesOfAFight + Item.Map, drawn(fight))
        assertEquals("the battlefield of the fight before", gaugesOfAFight, drawn(fight, numbers(tables + ("field" to floatArrayOf(7f, 0f, 0f, 9f, 9f)))))
        fight.values[Field.Mapped.ordinal] = 0
        assertEquals(gaugesOfAFight, drawn(fight))
        gauges.reset()
        assertEquals(emptySet<Item>(), gauges.draws(pictures))
    }

    @Test fun aNewMapAndNewEquipmentAreLoadedAgain() {
        assertEquals(14 * GamePanelNative.DISC_PART, gauges.changing)
        val before = gauges.painted(dungeon)
        dungeon.values[Field.Mapped.ordinal]++
        val other = gauges.painted(dungeon)
        dungeon.values[Field.Outfit.ordinal]++
        assertEquals(3, setOf(before, other, gauges.painted(dungeon)).size)
        dungeon.values[Field.East.ordinal]++
        val moved = gauges.painted(dungeon)
        dungeon.values[Field.North.ordinal]++
        assertEquals("not for each step", moved, gauges.painted(dungeon))
    }
}
