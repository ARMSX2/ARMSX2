// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class AbyssGaugesTest {
    private fun GamePanelFrame.put(at: Int, vararg numbers: Int) = also { numbers.copyInto(it.values, Field.Points.ordinal + at) }

    private fun GamePanelFrame.put(at: Int, text: String) = also {
        text.forEachIndexed { i, c -> it.values[Field.Points.ordinal + at + i / 4] += c.code shl i % 4 * 8 }
    }

    /** Somebody of the party as the reader has them. */
    private fun GamePanelFrame.member(at: Int, who: Int, level: Int, health: Int, tech: Int, next: Int = 77, limit: Int = 50, states: Int = 0) =
        put(at * 4, health shl 16 or 3000, tech shl 16 or 400, next, states or (who shl 12) or (level shl 16) or (limit shl 24))

    private fun frame(place: Int, vararg values: Pair<Field, Int>) = GamePanelFrame().also { v ->
        for ((field, value) in listOf(
            Field.AbyssPlace to place, Field.Money to 308437, Field.Played to 94859, Field.Members to 2, Field.East to 12000, Field.North to 22000,
            Field.Scene to 1, Field.AbyssDiary to 0x301, Field.Selected to if (place == 3) 1 else 0, *values,
        )) v.values[field.ordinal] = value
        v.member(0, 1, 43, 2817, 202)
        v.member(1, 5, 42, 2530, 17)
    }

    /** At the foot of the map: a recipe whose second ingredient is not there. */
    private fun journey(place: Int = 1, vararg values: Pair<Field, Int>) = frame(place, *values).put(34, "Padamiya").put(46, 5, 0).put(48, 1 or (5 shl 8) or (1 shl 16))

    private fun fight(vararg values: Pair<Field, Int>) = frame(3, *values)
        .put(28, 16 or (3 shl 8)).put(33, 7).put(34, 1 or (2 shl 10) or (9 shl 20) or (5 shl 28), 0, 3 or (18 shl 20) or (5 shl 28))
        .put(42, "Primeval Cheagle").put(51, 1234, 5678, 1 or (2 shl 2))

    /** Text in numbers, three characters to each. */
    private fun letters(text: String, size: Int) = List(size) { i -> (0 until 3).sumOf { (text.getOrNull(i * 3 + it)?.code ?: 0) shl it * 8 }.toFloat() }

    private fun rows(vararg rows: Pair<List<Int>, String>) =
        rows.flatMap { (numbers, name) -> List(4) { (numbers.getOrNull(it) ?: 0).toFloat() } + letters(name, 10) }.toFloatArray()

    private val known = mapOf(
        "map" to FloatArray(0),
        "places" to rows(listOf(120, 225) to "Daath", listOf(300, 300) to "Belkend", listOf(110, 215) to "Mt. Zaleho"),
        "artes" to rows(listOf(0) to "", listOf(9, 0, 1) to "Rending Thrust", listOf(9, 1) to "Rending Quake", listOf(18) to "Havoc Strike"),
        "items" to rows(*Array(43) { listOf<Int>() to "Item $it" }),
        "recipes" to rows(listOf(0x801, 5) to "Pizza"),
        "kinds" to rows(listOf<Int>() to "Meat", listOf<Int>() to "Bread"),
        "diary" to (listOf(0x301.toFloat()) + letters("The Decisive Battle\tIt began.\n\nWe went on.\n\nLet us go.", 60)).toFloatArray(),
    )

    private fun drawn(v: GamePanelFrame, pictures: Pictures = Pictures(emptyMap(), known = known), gauges: AbyssGauges = AbyssGauges()) =
        NotingPen(896f, pictures).also {
            gauges.sample(v, 0)
            it.page(gauges, v)
        }

    @Test fun thePartyIsThereWithWhatTheMenuHas() {
        val pen = drawn(journey())
        for (text in listOf("Padamiya", "308,437", "26:20", "Luke", "Guy", "43", "42", "2817", "2530", "202", "17", "77")) assertTrue(text, pen.has(text))
    }

    @Test fun theRecipeSaysWhatIsThere() {
        val pen = drawn(journey())
        for (text in listOf("Pizza", "Bread", "Item 5")) assertTrue(text, pen.has(text))
        val none = drawn(journey().put(48, 0))
        assertFalse(none.has("Pizza"))
    }

    @Test fun aTapOnTheMapBringsItNearer() {
        val gauges = AbyssGauges()
        val far = drawn(journey(), gauges = gauges)
        assertFalse("the names would hide the whole map", far.has("Daath"))
        assertTrue(far.tap(300f, 300f, false))
        val near = drawn(journey(), gauges = gauges)
        assertTrue(near.has("Daath") && near.has("Mt. Zaleho"))
        assertFalse("it is on the other side of the world", near.has("Belkend"))
        assertTrue("the rest stays", near.has("Padamiya") && near.has("2817"))
        assertTrue(near.tap(300f, 300f, false))
        assertFalse(drawn(journey(), gauges = gauges).has("Daath"))
    }

    @Test fun onlyPlacesThatThePartyKnowsAreOnTheMap() {
        val gauges = AbyssGauges()
        drawn(journey(), gauges = gauges).tap(300f, 300f, false)
        val pen = drawn(journey().put(46, 4), gauges = gauges)
        assertTrue(pen.has("Mt. Zaleho"))
        assertFalse(pen.has("Daath"))
    }

    @Test fun withoutAPlaceTheMapStaysWhole() {
        val gauges = AbyssGauges()
        drawn(journey(), gauges = gauges).tap(300f, 300f, false)
        val pen = drawn(journey(2, Field.East to -1, Field.North to -1).put(46, 2), gauges = gauges)
        assertTrue("on the far side too", pen.has("Belkend"))
    }

    @Test fun theSynopsisOpensOverTheMap() {
        val gauges = AbyssGauges()
        val pen = drawn(journey(), gauges = gauges)
        assertTrue(pen.has("The Decisive Battle"))
        assertTrue("what there is to do stands at the end", pen.has("Let us go."))
        assertFalse(pen.has("It began."))
        assertTrue(pen.tapOn("The Decisive Battle"))
        val open = drawn(journey(), gauges = gauges)
        assertTrue(open.has("It began.") && open.has("Let us go."))
        assertFalse("the game's map is needed again", Item.Map in gauges.draws(open.pictures))
        assertTrue(open.tapOn("It began."))
        assertFalse(drawn(journey(), gauges = gauges).has("It began."))
        assertFalse("another page is still to come", drawn(journey(1, Field.AbyssDiary to 0x302)).has("The Decisive Battle"))
    }

    @Test fun aLongPageOfTheSynopsisHasSeveralParts() {
        val gauges = AbyssGauges()
        val long = (listOf(0x301.toFloat()) + letters("A title\t" + List(50) { "line $it" }.joinToString("\n"), 250)).toFloatArray()
        val pictures = Pictures(emptyMap(), known = known + ("diary" to long))
        assertTrue(drawn(journey(), pictures, gauges).tapOn("A title"))
        val first = drawn(journey(), pictures, gauges)
        assertTrue(first.has("line 0") && first.has("1/3"))
        assertFalse(first.has("line 40"))
        assertTrue(first.tapOn("line 0"))
        val second = drawn(journey(), pictures, gauges)
        assertTrue(second.has("2/3") && !second.has("line 0"))
        assertTrue(second.tap(300f, 300f, false))
        val third = drawn(journey(), pictures, gauges)
        assertTrue(third.has("3/3") && third.has("line 40"))
        assertTrue(third.tap(300f, 300f, false))
        assertFalse(drawn(journey(), pictures, gauges).has("3/3"))
        drawn(journey(), pictures, gauges).tapOn("A title")
        assertTrue("from the start again", drawn(journey(), pictures, gauges).has("1/3"))
    }

    @Test fun theNamesOnTheMapDoNotCoverEachOther() {
        val gauges = AbyssGauges()
        val near = known + ("places" to rows(*Array(59) { listOf(100 + it % 6 * 8, 200 + it / 6 * 8) to "Place $it" }))
        val v = journey().put(46, -1, 0x7ffffff)
        val pictures = Pictures(emptyMap(), known = near)
        drawn(v, pictures, gauges).tap(300f, 300f, false)
        val pen = drawn(v, pictures, gauges)
        for (town in 0 until 41) assertTrue("Place $town", pen.has("Place $town"))
        assertFalse("a point to search has no name without room", pen.has("Place 45"))
    }

    @Test fun theBagOpensOverTheMap() {
        val gauges = AbyssGauges()
        val v = journey().put(28, 16)
        val pen = drawn(v, gauges = gauges)
        assertFalse(pen.has("Item 1"))
        assertTrue(pen.tapOn("Luke"))
        val open = drawn(v, gauges = gauges)
        assertTrue(open.has("Item 1") && open.has("16"))
        assertFalse("there are none of these", open.has("Item 2"))
        assertTrue(open.tapOn("Item 1"))
        assertFalse(drawn(v, gauges = gauges).has("Item 1"))
    }

    @Test fun aFightHasTheArtesAndTheItems() {
        val pen = drawn(fight())
        for (text in listOf("Luke", "Guy", "2817", "/3000", "202", "/400", "Rending Thrust", "Rending Quake", "Havoc Strike", "9", "18", "Item 1", "16", "Item 2", "3", "Item 40", "7"))
            assertTrue(text, pen.has(text))
        assertFalse(pen.has("Padamiya") || pen.has("Pizza"))
    }

    @Test fun theFoeHasOnlyWhatTheReaderSays() {
        val pen = drawn(fight())
        assertTrue(pen.has("Primeval Cheagle") && pen.has("1234") && pen.has("/5678"))
        val hidden = drawn(fight().put(51, 0, 0, 0))
        assertTrue(hidden.has("Primeval Cheagle"))
        assertFalse(hidden.has("/0") || hidden.has("0"))
        val none = drawn(fight().put(42, *IntArray(12)))
        assertFalse(none.has("Primeval Cheagle"))
    }

    @Test fun theArtesOfTheOthersSayWhoDoesThem() {
        val pen = drawn(fight().put(38, 0, 3 or (18 shl 20) or (2 shl 28)))
        assertTrue(pen.has("Tear: Havoc Strike"))
    }

    @Test fun whatWasOpenGoesWithAFight() {
        val gauges = AbyssGauges()
        drawn(journey(), gauges = gauges).tapOn("The Decisive Battle")
        drawn(fight(), gauges = gauges)
        assertFalse(drawn(journey(), gauges = gauges).has("It began."))
    }

    @Test fun theGameKeepsWhatThePageDoesNotDraw() {
        val gauges = AbyssGauges()
        val pictures = Pictures(emptyMap(), known = known)
        gauges.sample(journey(), 0)
        assertEquals(setOf(Item.Map, Item.Compass), gauges.draws(pictures))
        assertEquals("without the map", emptySet<Item>(), gauges.draws(Pictures(emptyMap())))
        gauges.sample(journey(2), 0)
        assertEquals("there is none in a town", emptySet<Item>(), gauges.draws(pictures))
        gauges.sample(fight(), 0)
        assertEquals(setOf(Item.Party), gauges.draws(pictures))
        gauges.reset()
        assertEquals(emptySet<Item>(), gauges.draws(pictures))
    }

    @Test fun theMapGoesWithTheStoryAndTheDiaryWithItsPage() {
        val gauges = AbyssGauges()
        assertEquals(1, gauges.ofScene)
        assertEquals(2, gauges.changing)
        assertEquals(0x301, gauges.painted(journey()))
        assertTrue(gauges.stays("letters") && gauges.stays("artes"))
        assertFalse(gauges.stays("map") || gauges.stays("diary"))
    }

    @Test fun textIsBrokenBetweenWords() {
        val lines = AbyssGauges.lines("  One two three\n\n four", 7f) { it.length.toFloat() }
        assertEquals(listOf("One two", "three", "", "four"), lines)
        assertEquals("a word that is too long has a line of its own", listOf("a", "sesquipedalian", "b"), AbyssGauges.lines("a sesquipedalian b", 5f) { it.length.toFloat() })
        assertEquals(listOf(""), AbyssGauges.lines("", 5f) { it.length.toFloat() })
    }
}
