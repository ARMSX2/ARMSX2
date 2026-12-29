// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class DevilSagaGaugesTest {
    private val gauges = DevilSagaGauges()

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().apply { for ((field, value) in values) this.values[field.ordinal] = value }
    private fun GamePanelFrame.put(at: Int, vararg numbers: Int) = also { numbers.copyInto(it.values, Field.Points.ordinal + at) }
    private fun GamePanelFrame.text(at: Int, text: String) = also {
        for ((i, c) in text.withIndex()) it.values[Field.Points.ordinal + at + i / 4] = it.values[Field.Points.ordinal + at + i / 4] or (c.code shl i % 4 * 8)
    }

    /** A text with three characters to each of so many numbers. */
    private fun letters(text: String, size: Int) =
        FloatArray(size) { part -> text.drop(part * 3).take(3).foldIndexed(0) { i, all, c -> all or (c.code shl i * 8) }.toFloat() }

    private fun entry(name: String, number: Int = 0) = floatArrayOf(number.toFloat()) + letters(name, 7)

    /** Two floors of an area. Of the lower one three cells in a row have been seen, and of the upper one two that lie apart. */
    private fun seen(area: Int = 26, parts: Int = 3, lower: String = "B27"): FloatArray {
        val groups = FloatArray(64 * 5).also { it[2 * 5] = parts.toFloat() }
        fun floor(x: Float, z: Float, columns: Int, rows: Int, name: String) = floatArrayOf(x, z, 500f, columns.toFloat(), rows.toFloat()) + letters(name, 10)
        fun row(vararg bits: Int) = FloatArray(5) { bits.getOrElse(it) { 0 }.toFloat() }
        return floatArrayOf(99f, 2f, area.toFloat(), 0f, 0f) + groups + floor(0f, 1000f, 16, 2, lower) + floor(-1000f, 0f, 40, 2, "B13") +
            row(0, 0) + row(7) + row(1) + row(0, 0, 0x80)
    }

    private fun triangle(group: Int, part: Int, floor: Int) = floatArrayOf(group.toFloat(), part.toFloat(), floor.toFloat(), 1f, 0f, 0f, 500f, 0f, 0f, 500f)
    private val map = floatArrayOf(26f, 0f, 0f, 0f, 0f, 0f, 0f, 0f, 0f, 0f) + triangle(2, 0, 0) + triangle(2, 1, 1) + triangle(2, 5, 1)
    private val tables = mapOf(
        "mantras" to entry("nothing") + entry("Priestess", 4000),
        "skills" to entry("nothing") + entry("Elec Amp") + entry("Dia") + entry("Devour"),
        "seen" to seen(), "map" to map, "stops" to floatArrayOf(),
    )

    private fun numbers(tables: Map<String, FloatArray>) = Pictures(emptyMap(), known = tables)
    private val pictures = numbers(tables)

    private fun page(v: GamePanelFrame, with: Pictures = pictures) = NotingPen(896f, with).also { gauges.sample(v, 0); it.page(gauges, v) }

    private val gale = intArrayOf(334 shl 16 or 334, 292 shl 16 or 356, 5 shl 16 or (44 shl 20) or (1 shl 28), 7322, 1, 1000)
    private val sera = intArrayOf(80 shl 16 or 322, 287 shl 16 or 384, 0x80 or (2 shl 16) or (43 shl 20) or (1 shl 28), 1523, 0, 0)

    private val place = frame(Field.SagaPlace to 1, Field.Members to 2, Field.Money to 492611, Field.SolarNoise to 13, Field.Selected to -1)
        .put(0, *gale).put(6, *sera).text(30, "Underground City").text(36, "Alley")
    private val dungeon = frame(
        Field.SagaPlace to 2, Field.Members to 1, Field.Scene to 26, Field.Mapped to 99, Field.Storey to 1, Field.East to 200, Field.North to 100, Field.Selected to -1,
    ).put(0, *gale)

    @Test fun aPlaceWithoutAMapShowsWhatTheyLearn() {
        val page = page(place)
        for (text in listOf("Underground City", "Alley", "492,611", "Gale", "334", "/356", "44", "7,322", "Priestess", "1,000/4,000", "3/8", "Poison"))
            assertTrue("$text: ${page.texts}", page.has(text))
        assertFalse("she learns nothing", page.has("nothing"))
        assertFalse("what is the matter with her is in the place of her name", page.has("Sera"))
        place.put(8, 0x82 or (2 shl 16) or (43 shl 20))
        assertTrue(page(place).has("Shock Poison"))
        place.put(8, 2 shl 16 or (43 shl 20))
        assertTrue(page(place).has("Sera"))
    }

    @Test fun theSolarNoiseHasItsWords() {
        val words = listOf("MIN", "1/8", "2/8", "3/8", "HALF", "5/8", "6/8", "7/8", "MAX", "7/8", "6/8", "5/8", "HALF", "3/8", "2/8", "1/8")
        for ((noise, word) in words.withIndex()) {
            place.values[Field.SolarNoise.ordinal] = noise
            assertTrue("$noise", page(place).has(word))
        }
    }

    @Test fun aNameThatIsThatOfTheAreaIsThereOnce() {
        val v = frame(Field.SagaPlace to 1).text(30, "Sala Park").text(36, "Sala Park")
        assertEquals(1, page(v).texts.count { it.text == "Sala Park" })
    }

    @Test fun theMapHasTheFloorsHeHasBeenOn() {
        assertFalse("where he is stands above the map", page(dungeon).has("B13"))
        assertTrue("the way to the other one", page(dungeon).tapOn("B27"))
        assertTrue(page(dungeon).has("B27"))
        assertTrue("and back", page(dungeon).tapOn("B13"))
        assertTrue(page(dungeon).tapOn("B27"))
        dungeon.values[Field.Storey.ordinal] = 0
        val other = page(dungeon)
        assertEquals("where he goes the map goes too", 2, other.places.size - 1)
        val alone = seen().also { it[(1 + 64 + 6) * 5 + 5] = 0f }
        dungeon.values[Field.Storey.ordinal] = 1
        assertFalse("a floor he has not been on", page(dungeon, numbers(tables + ("seen" to alone))).has("B27"))
    }

    @Test fun aLongNameHasTwoLines() {
        val page = page(dungeon, numbers(tables + ("seen" to seen(lower = "Northern Tunnels 2"))))
        assertTrue("${page.texts}", page.has("Northern") && page.has("Tunnels 2"))
        assertTrue(page.tapOn("Tunnels 2"))
        assertTrue("above the map it has one", page(dungeon, numbers(tables + ("seen" to seen(lower = "Northern Tunnels 2")))).has("Northern Tunnels 2"))
    }

    @Test fun aFloorThatTheGameHasNoMapOfShowsWhatTheyLearn() {
        val lower = numbers(tables + ("map" to map.copyOf(20)))
        assertTrue(page(dungeon, lower).has("Priestess"))
        dungeon.values[Field.Storey.ordinal] = 0
        val page = page(dungeon, lower)
        assertFalse(page.has("Priestess"))
        assertFalse("and there is no way to it", page.has("B13"))
    }

    @Test fun whatTheyLearnIsThereUntilTheMapIs() {
        assertTrue(page(dungeon, numbers(tables - "map")).has("Priestess"))
        assertTrue(page(dungeon, numbers(tables - "seen")).has("Priestess"))
        assertFalse(page(dungeon).has("Priestess"))
    }

    @Test fun aTapOnThePartyShowsWhatTheyLearnAndAnotherTheMapAgain() {
        assertFalse(page(dungeon).has("Priestess"))
        assertTrue(page(dungeon).tapOn("Gale"))
        assertTrue(page(dungeon).has("Priestess"))
        assertTrue(page(dungeon).tapOn("44"))
        assertFalse(page(dungeon).has("Priestess"))
    }

    @Test fun theSkillsOfTheOneWhoseTurnItIs() {
        val v = frame(Field.SagaPlace to 3, Field.Members to 2, Field.Selected to 0).put(0, *gale).put(6, *sera)
            .put(43, 1, 2 or (3 shl 16), 3 or (16 shl 16) or (1 shl 30))
        val page = page(v)
        for (text in listOf("Elec Amp", "Dia", "3", "Devour", "16")) assertTrue("$text: ${page.texts}", page.has(text))
        v.values[Field.Selected.ordinal] = -1
        assertTrue("their turn has not begun", page(v).has("PLAYER"))
        v.values[Field.TurnIcons.ordinal] = 1 shl 16
        assertTrue(page(v).has("ENEMY"))
        assertFalse(page(v).has("Dia"))
    }

    @Test fun anIconForEachTurnThatIsLeft() {
        val v = frame(Field.SagaPlace to 3, Field.Members to 1, Field.Selected to 0).put(0, *gale)
        val none = page(v).shapes.size
        for (count in 1..8) {
            v.values[Field.TurnIcons.ordinal] = (0 until count).fold(0) { all, i -> all or (1 + i % 2 shl i * 2) }
            assertEquals(none + count, page(v).shapes.size)
        }
    }

    @Test fun theOrderOfTheTurnsAndThoseWhoDoNotFight() {
        val heat = intArrayOf(111 shl 16 or 400, 22 shl 16 or 50, 3 shl 16 or (40 shl 20), 0, 0, 0)
        val last = sera.copyOf().also { it[2] = it[2] or (3 shl 29) }
        val v = frame(Field.SagaPlace to 3, Field.Members to 3, Field.Selected to 0).put(0, *gale.copyOf().also { it[2] = it[2] or (1 shl 29) })
            .put(6, *last).put(12, *heat)
        val page = page(v)
        for (text in listOf("1", "3", "111", "/400", "22", "/50", "Poison")) assertTrue("$text: ${page.texts}", page.has(text))
        assertFalse("nobody taps in a fight", page.tap(1000f, 400f, false))
    }

    @Test fun theMapLeavesTheScreenOnlyWhenItIsOnThePage() {
        fun drawn(with: Pictures = pictures) = gauges.apply { sample(dungeon, 0) }.draws(with)
        gauges.sample(frame(Field.SagaPlace to 3), 0)
        assertEquals(setOf(Item.Party, Item.Clock, Item.Turns), gauges.draws(pictures))
        val all = setOf(Item.Party, Item.Clock, Item.Map)
        val others = setOf(Item.Party, Item.Clock)
        assertEquals(all, drawn())
        assertEquals("the area before", others, drawn(numbers(tables + ("seen" to seen(25)))))
        assertEquals("the area before", others, drawn(numbers(tables + ("map" to map.copyOf().also { it[0] = 25f }))))
        assertEquals("before they are there", others, drawn(Pictures(emptyMap())))
        assertTrue(page(dungeon).tapOn("Gale"))
        assertEquals("something else has its place", others, drawn())
        assertTrue(page(dungeon).tapOn("44"))
        assertEquals(all, drawn())
        dungeon.values[Field.Storey.ordinal] = 7
        assertEquals("a floor that is not on the map", others, drawn())
        gauges.reset()
        assertEquals(emptySet<Item>(), gauges.draws(pictures))
    }

    @Test fun onlyTheMapIsLoadedAgain() {
        assertEquals(listOf("map", "stops", "seen"), listOf("map", "stops", "seen", "mantras", "letters", "face2").filterNot(gauges::stays))
        assertEquals(GamePanelNative.DISC_PART, gauges.ofScene)
        assertEquals(2 * GamePanelNative.DISC_PART, gauges.changing)
        assertEquals(99, gauges.painted(dungeon))
    }
}
