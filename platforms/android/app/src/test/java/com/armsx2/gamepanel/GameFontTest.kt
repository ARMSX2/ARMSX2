// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class GameFontTest {
    /**
     * A game's own table. Capitals are 10 high and stand on the line 12: an A of 8 columns, a narrow I, a g that goes 3 below the line, and
     * the digits 0 and 1.
     */
    private val table = floatArrayOf(
        'A'.code + 0f, 0f, 0f, 8f, 10f, 0f, 2f, 9f,
        'I'.code + 0f, 9f, 0f, 2f, 10f, 1f, 2f, 5f,
        'g'.code + 0f, 12f, 0f, 6f, 8f, -1f, 7f, 7f,
        '0'.code + 0f, 20f, 0f, 8f, 10f, 0f, 2f, 9f,
        '1'.code + 0f, 30f, 0f, 3f, 10f, 0f, 2f, 5f,
        ' '.code + 0f, 0f, 0f, 0f, 0f, 0f, 0f, 4f,
    )
    private val font = GameFont("face", GameFont.Table("table"), capital = 10f, base = 12f, gap = 1)
    private val there = Pictures(emptyMap(), known = mapOf("face" to FloatArray(0), "table" to table))

    private fun drawn(font: GameFont = this.font, pictures: Pictures = there, draw: NotingPen.() -> Unit) = NotingPen(800f, pictures).also {
        it.gameFont = font
        it.draw()
    }

    /** The size at which a pixel of the font is [k] units. */
    private fun size(k: Float) = k * 10f / GameFont.ANDROID

    private fun near(expected: Float, value: Float) = assertEquals(expected, value, .001f)

    @Test fun aCapitalIsAsHighAsAndroidsAndStandsOnTheSameLine() {
        val letter = drawn { label("A", 100f, 200f, 50f) }.letters.single()
        near(200f, letter.at.bottom)
        near(50f * .711f, letter.at.bottom - letter.at.top)
        near(100f, letter.at.left)
        assertEquals(listOf(0, 0, 8, 10), listOf(letter.left, letter.top, letter.right, letter.bottom))
        val deep = drawn { label("g", 100f, 200f, size(2f)) }.letters.single()
        near(200f + 3 * 2f, deep.at.bottom)
        near("from the left of its place".let { 100f - 2f }, deep.at.left)
    }

    @Test fun aTextGoesToItsSide() {
        // 9 + 5 + 4 + 9, and nothing after the last letter.
        val wide = (27 - 1) * 2f
        for ((align, from) in listOf(Pen.RIGHT to 500f - wide, Pen.CENTER to 500f - wide / 2, android.graphics.Paint.Align.LEFT to 500f)) {
            val pen = drawn { near(wide, label("AI A", 500f, 200f, size(2f), align = align)) }
            assertEquals(3, pen.letters.size)
            near(from, pen.letters[0].at.left)
            near(from + (9 + 1) * 2, pen.letters[1].at.left)
            near(from + (9 + 5 + 4) * 2, pen.letters[2].at.left)
            near(wide, pen.labelWidth("AI A", size(2f)))
        }
    }

    @Test fun aTextWithoutRoomGetsNarrowerAndThenSmaller() {
        fun letter(room: Float) = drawn { near(minOf(16f, room), label("A", 100f, 200f, size(2f), width = room)) }.letters.single().at
        val narrow = letter(16f * .9f)
        near(16f * .9f, narrow.right - narrow.left)
        near(20f, narrow.bottom - narrow.top)
        val small = letter(8f)
        near(8f, small.right - small.left)
        near(20f * .5f / .8f, small.bottom - small.top)
        near("on its line".let { 200f }, small.bottom)
        near(16f, letter(100f).let { it.right - it.left })
        val shaped = drawn(GameFont("face", font.places, 10f, 12f, 1, narrowest = 1f)) { label("A", 100f, 200f, size(2f), width = 12f) }.letters.single().at
        near(12f, shaped.right - shaped.left)
        near(15f, shaped.bottom - shaped.top)
    }

    @Test fun aNumberOfSteadyDigitsStaysInPlace() {
        fun last(text: String, font: GameFont) = drawn(font) { label(text, 100f, 200f, size(1f)) }.letters.last().at.left
        near(last("0A", font.steady()), last("1A", font.steady()))
        near(last("0A", font) - 4, last("1A", font))
        near("in the middle of its room".let { 100f + 2f }, last("1", font.steady()))
        // Everything else stays: the sign for two characters, and smaller and not narrower.
        val steady = GameFont("face", font.places, 10f, 12f, 1, signs = listOf("ft" to "g"), narrowest = 1f, least = 32f).steady()
        val pen = drawn(steady) { label("ft", 0f, 0f, size(1f), width = 3f) }
        near(8f * 3 / 6, pen.letters.single().at.let { it.bottom - it.top })
        assertEquals(32f, drawn(steady, Pictures(emptyMap())) { label("ft", 0f, 0f, 9f) }.texts.single().size)
    }

    @Test fun withoutALetterAllOfTheTextIsAndroids() {
        for (pen in listOf(
            drawn { label("AxI", 100f, 200f, 50f) },
            drawn { label("A\u4e00", 100f, 200f, 50f) },
            drawn(pictures = Pictures(emptyMap())) { label("AI", 100f, 200f, 50f) },
            drawn(pictures = Pictures(emptyMap(), known = mapOf("face" to FloatArray(0)))) { label("AI", 100f, 200f, 50f) },
        )) {
            assertTrue(pen.letters.isEmpty())
            assertEquals(1, pen.texts.size)
        }
        assertEquals(2, drawn { label("AI", 100f, 200f, 50f) }.letters.size)
        val least = GameFont("face", font.places, 10f, 12f, least = 32f)
        assertEquals(listOf(32f, 40f), drawn(least, Pictures(emptyMap())) { for (size in listOf(20f, 40f)) label("AI", 0f, 0f, size) }.texts.map { it.size })
        assertTrue("the page wants another font", drawn { label("AI", 100f, 200f, 50f, font = null) }.letters.isEmpty())
    }

    @Test fun whatIsBelowALetterComesFirst() {
        val shadow = GameFont("face", font.places, 10f, 12f, 1, under = GameFont.Under("edges", 0x40000000, 3f, 2f))
        val pen = drawn(shadow) { label("AI", 100f, 200f, size(2f), Pen.INK) }
        assertEquals(listOf("edges", "edges", "face", "face"), pen.letters.map { it.picture })
        assertEquals(listOf(0x40000000, 0x40000000, Pen.INK, Pen.INK), pen.letters.map { it.color })
        for (i in 0..1) {
            near(6f, pen.letters[i].at.left - pen.letters[i + 2].at.left)
            near(4f, pen.letters[i].at.top - pen.letters[i + 2].at.top)
        }
    }

    @Test fun aFontCanHaveOnlyCapitalsAndColoursOfItsOwn() {
        val title = GameFont("face", font.places, 10f, 12f, 1, stretch = .5f, capitals = true, coloured = true)
        val pen = drawn(title) { label("ai", 100f, 200f, size(2f), Pen.INK) }
        assertEquals(listOf(0, 0), pen.letters.map { it.color })
        assertEquals(listOf(0, 9), pen.letters.map { it.left })
        near(8f, pen.letters[0].at.let { it.right - it.left })
        near(20f, pen.letters[0].at.let { it.bottom - it.top })
        near((9f + 5 - 1) * 2 * .5f, pen.labelWidth("ai", size(2f)))
        assertTrue(pen.has("AI"))
        assertTrue("without the letters too", drawn(title, Pictures(emptyMap())) { label("ai", 0f, 0f, 9f) }.has("AI"))
    }

    @Test fun aSignCanStandForMoreThanOneCharacter() {
        val feet = GameFont("face", font.places, 10f, 12f, 1, signs = listOf("ft" to "g"))
        val pen = drawn(feet) { label("10ft", 0f, 0f, size(1f)) }
        assertEquals(listOf(30, 20, 12), pen.letters.map { it.left })
        near(5f + 9 + 7 - 1, pen.labelWidth("10ft", size(1f)))
        val androids = drawn(feet, Pictures(emptyMap())) { label("10ft", 0f, 0f, 9f) }
        assertTrue("written out", androids.has("10ft") && androids.letters.isEmpty())
        assertTrue("a letter that is missing beside it", drawn(feet) { label("10ft!", 0f, 0f, 9f) }.letters.isEmpty())
    }

    // ---- Where the letters are ----

    /** One row of cells 8 wide and 2 high. Each string has the inked columns of its character. */
    private fun grid(characters: String, vararg cells: String): Letters {
        val wide = cells.size * 8
        val pixels = IntArray(wide * 2)
        cells.forEachIndexed { i, cell -> cell.forEachIndexed { x, c -> if (c == '#') pixels[(x and 1) * wide + i * 8 + x] = 0x01ffffff } }
        val places = GameFont.Grid(characters, cells.size, 8, 2)
        return Letters.of(GameFont("sheet", places, 2f, 2f, gap = 1, space = 3), places, pixels, wide)
    }

    @Test fun inAGridALetterTakesTheRoomOfItsShape() {
        val letters = grid("IMx", " ##", " ######", "")
        assertEquals(listOf(1, 9), listOf('I', 'M').map { letters.left[letters.find(it)] })
        assertEquals(listOf(2, 6), listOf('I', 'M').map { letters.width[letters.find(it)] })
        near(2f + 1 + 6 + 1 + 2, letters.width("IMI"))
        near(2f + 1 + 3 + 2, letters.width("I I"))
        assertFalse("an empty cell", letters.has("x"))
        assertTrue(letters.has("I M"))
        near(0f, letters.width(""))
    }

    @Test fun rowsHaveTheEdgesOfEachLetter() {
        val places = GameFont.Rows(5, GameFont.Row(0, "ab", 1, 4, 6, 7), GameFont.Row(6, "0", 2, 9))
        val font = GameFont("sheet", places, 5f, 5f, gap = 2, space = 4, scale = 3)
        val letters = Letters.of(font, places)
        near(3f + 2 + 1 + 4 + 2 + 7, letters.width("ab 0"))
        val pen = drawn(font, Pictures(emptyMap(), known = mapOf("sheet" to FloatArray(0)))) { label("b0", 0f, 5f, 5f / GameFont.ANDROID) }
        assertEquals("in the larger picture", listOf(listOf(18, 0, 21, 15), listOf(6, 18, 27, 33)), pen.letters.map { listOf(it.left, it.top, it.right, it.bottom) })
        near(3f, pen.letters[1].at.left)
        near(7f, pen.letters[1].at.let { it.right - it.left })
    }

    @Test fun aLargerLetterHasSmoothEdgesInTheSamePlaces() {
        val places = GameFont.Rows(6, GameFont.Row(0, "ab", 0, 6, 6, 8))
        val letters = Letters.of(GameFont("sheet", places, 6f, 6f), places)
        // A block of 4 by 4 pixels in the middle of the a. The b is empty.
        val pixels = IntArray(8 * 6) { if (it % 8 in 1..4 && it / 8 in 1..4) -1 else 0 }
        val large = enlarged(pixels, 8, 6, letters, 4, .8f)
        fun alpha(x: Int, y: Int) = large[y * 32 + x] ushr 24
        assertEquals(8 * 4 * 6 * 4, large.size)
        assertEquals("in it", 255, alpha(12, 12))
        assertEquals("beside it", 0, alpha(1, 12))
        assertTrue("its edge is half a pixel wide at most", alpha(6, 12) > 200 && alpha(2, 12) < 60)
        assertTrue("nothing in the next letter", (24 until 32).all { x -> (0 until 24).all { y -> alpha(x, y) == 0 } })
        val beside = enlarged(IntArray(8 * 6) { if (it % 8 >= 6) -1 else 0 }, 8, 6, letters, 4, .8f)
        assertTrue("and nothing of the next letter in this one", (0 until 24).all { x -> (0 until 24).all { y -> beside[y * 32 + x] ushr 24 == 0 } })
    }

    // ---- Lines ----

    @Test fun linesAreCutBetweenWords() {
        fun cut(text: String, room: Float = 80f, most: Int = 9) = wrapped(text, room, most) { it.length * 10f }
        assertEquals(listOf("one two", "three", "seventeen"), cut("one two  three seventeen"))
        assertEquals(listOf("one", "two"), cut("one\ntwo", 50f))
        assertEquals("the rest", listOf("one two", "three seventeen"), cut("one two three seventeen", most = 2))
        assertEquals(emptyList<String>(), cut(" "))
        val pen = drawn {}
        assertEquals("in the game's letters", listOf("A A", "A"), pen.labelLines("A A A", size(1f), 23f))
        assertEquals(listOf("A A A"), pen.labelLines("A A A", size(1f), 34f))
        assertNull(pen.labelLines("", 9f, 9f).firstOrNull())
    }
}
