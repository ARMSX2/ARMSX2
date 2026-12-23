// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Rect
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** The pages in the least height, and in the heights that the lower screens of a Retroid Pocket Duo and of an Ayn Thor have below the bar. */
class PageHeightTest {
    private fun frame(vararg values: Pair<Field, Int>) =
        GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }

    private val driving = arrayOf(
        Field.Health to 176, Field.Armour to 150, Field.Money to 859176488, Field.Hour to 23, Field.Minute to 58, Field.Wanted to 6,
        Field.Vehicle to 1, Field.Speed to 288, Field.Condition to 1000, Field.Clip to -1,
    )
    private val walking = arrayOf(Field.Health to 9, Field.Money to 7, Field.Clip to 500, Field.Reserve to 10876)
    private val race = arrayOf(
        Field.Speed to 388, Field.Gear to 6, Field.Revs to 9000, Field.RedLine to 8500, Field.DialEnd to 10000, Field.Rank to 12, Field.Cars to 12,
        Field.Lap to 120, Field.Laps to 200, Field.LapTime to 1234567, Field.LastLap to 1234567, Field.BestLap to 1234567, Field.Shown to 31,
        Field.Throttle to 100, Field.Turbo to 1, Field.Boost to 120, Field.Fuel to 80, Field.Tank to 100,
    )
    private val licence = arrayOf(
        Field.Speed to 5, Field.Gear to 1, Field.DialEnd to 12000, Field.LapTime to 1000, Field.BestLap to -1, Field.Shown to 20,
        Field.GoldTime to 134400, Field.SilverTime to 138000, Field.BronzeTime to 148800,
    )
    private val leon = arrayOf(
        Field.Health to 2400, Field.Capacity to 2400, Field.PartnerHealth to 600, Field.PartnerCapacity to 1200, Field.Money to 99999999,
        Field.Weapons to 1, Field.Clip to 100, Field.Magazine to 100, Field.Reserve to 888, Field.CaseColumns to 15, Field.CaseRows to 8,
        Field.Room to -1, Field.Selected to 0, Field.Points to (47 or (100 shl 8)),
    )
    private val kratos = arrayOf(
        Field.Health to 200, Field.Capacity to 200, Field.Magic to 200, Field.MagicCap to 200, Field.Rage to 100, Field.Money to 9999999,
        Field.Eyes to 17, Field.Feathers to 17,
    )
    private val relics = arrayOf(*kratos, Field.Weapons to 6, Field.Keys to 1, Field.Trident to 1, Field.Spell to 1)

    /** Each page with the largest values it can have, and with others that change what is on it. */
    private val pages: List<Pair<PanelGame, GamePanelFrame>> = CITIES.flatMap { listOf(it to frame(*driving), it to frame(*walking), it to frame(Field.Clip to -1)) } + listOf(
        PanelGame.GranTurismo4 to frame(*race),
        PanelGame.GranTurismo4 to frame(*licence),
        PanelGame.ResidentEvil4 to frame(*leon),
        PanelGame.ResidentEvil4 to frame(Field.Room to -1, Field.Selected to -1, Field.CaseColumns to 10, Field.CaseRows to 6),
        PanelGame.GodOfWar2 to frame(*kratos),
        PanelGame.GodOfWar2 to frame(Field.Magic to -1, Field.Rage to -1),
        PanelGame.GodOfWar to frame(*relics).also { v ->
            for (i in 0 until 6) for ((j, value) in listOf(4, 11250, 12000).withIndex()) v.values[Field.Points.ordinal + 3 * i + j] = value
        },
        PanelGame.GodOfWar to frame(*kratos),
    )

    /** Draws every page in every height, and fails with all that [check] finds wrong. */
    private fun everyPage(check: (NotingPen) -> List<Any>) {
        val wrong = ArrayList<String>()
        for ((game, v) in pages) for (height in HEIGHTS) {
            val pen = NotingPen(height, Pictures(emptyMap(), track = Rect()))
            pen.page(game.gauges!!(), v)
            check(pen).mapTo(wrong) { "$game in $height: $it" }
        }
        assertTrue(wrong.joinToString("\n"), wrong.isEmpty())
    }

    @Test fun everythingIsInsideOfTheVisibleArea() = everyPage { pen ->
        pen.texts.filter { it.left < pen.left || it.right > pen.right || it.top < pen.top || it.bottom > pen.bottom } +
            pen.shapes.filter { it.left < pen.left || it.right > pen.right || it.top < pen.top || it.bottom > pen.bottom }
    }

    @Test fun allOfTheHeightIsUsed() = everyPage { pen ->
        val first = minOf(pen.texts.minOf { it.top }, pen.shapes.minOf { it.top })
        val last = maxOf(pen.texts.maxOf { it.bottom }, pen.shapes.maxOf { it.bottom })
        if (first - pen.top < 60 && pen.bottom - last < 60) emptyList() else listOf("from $first to $last")
    }

    /** On an Ayn Thor 26 units are 1.5 mm. What has a digit is more than a caption. */
    @Test fun aTextIsLargeEnoughToRead() = everyPage { pen ->
        pen.texts.filter { it.size < if (it.text.any(Char::isDigit)) 31.9f else 25.9f }
    }

    @Test fun noTextLiesOnAnother() = everyPage { pen ->
        pen.texts.flatMapIndexed { i, a ->
            // A shadow has the same text.
            pen.texts.drop(i + 1).filter { b ->
                a.text != b.text && a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom
            }.map { "$a and $it" }
        }
    }

    @Test fun aFingerFindsWhatCanBeTapped() = everyPage { pen ->
        pen.places.filter { p ->
            p.right - p.left < 100 || p.bottom - p.top < 100 ||
                p.left < pen.left || p.right > pen.right || p.top < pen.top || p.bottom > pen.bottom ||
                pen.places.any { it !== p && it.left < p.right && p.left < it.right && it.top < p.bottom && p.top < it.bottom }
        }.map { "a tap from ${it.left}, ${it.top} to ${it.right}, ${it.bottom}" }
    }

    // ---- What a tap does, where it is drawn ----

    @Test fun aCityZoomsAndTakesAPinOnItsMapAndChangesTheUnitBesideIt() {
        for (height in HEIGHTS) {
            val gauges = PanelGame.ViceCity.gauges!!()
            val v = frame(*driving)
            val pen = NotingPen(height)
            pen.page(gauges, v)
            assertTrue(pen.has("80 m"))
            assertTrue(pen.tapOn("N"))
            pen.page(gauges, v)
            assertTrue("$height", pen.has("160 m"))
            assertTrue(pen.tapOn("160 m"))
            pen.page(gauges, v)
            assertTrue("$height", pen.has("40 m"))

            assertTrue(pen.tapOn("N", held = true))
            v.values[Field.East.ordinal] = 1230
            pen.page(gauges, v)
            assertTrue("$height: how far it is to the pin", pen.has("123 m"))
            assertTrue(pen.tapOn("N", held = true))
            pen.page(gauges, v)
            assertFalse(pen.has("123 m"))

            val unit = if (pen.has("MPH")) "MPH" else "KM/H"
            assertTrue(pen.tapOn(unit))
            pen.page(gauges, v)
            assertFalse("$height", pen.has(unit))
            v.values[Field.Vehicle.ordinal] = 0
            pen.page(gauges, v)
            assertFalse("no unit on foot", pen.tapOn("ON FOOT"))
        }
    }

    @Test fun residentEvilZoomsOnItsMapOnly() {
        for (height in HEIGHTS) {
            val v = frame(*leon, Field.Room to 3)
            val pen = NotingPen(height)
            pen.page(PanelGame.ResidentEvil4.gauges!!(), v)
            val map = pen.places.single()
            assertTrue("$height", pen.tap(map.left + 5, map.top + 5, false) && pen.tap(map.right - 5, map.bottom - 5, false))
            assertFalse("on the gauges", pen.tapOn("LEON"))
            assertFalse("on the case", pen.tap(1000f, pen.at(400f), false))
            v.values[Field.Room.ordinal] = -1
            pen.page(PanelGame.ResidentEvil4.gauges!!(), v)
            assertFalse("where there is no map", pen.tapOn("NO MAP"))
        }
    }

    // ---- The height ----

    @Test fun aPlaceIsAsFarDownThePageInEveryHeight() {
        for (height in HEIGHTS) {
            val pen = NotingPen(height)
            assertEquals(pen.top, pen.at(0f), 0.01f)
            assertEquals(400f, pen.at(400f), 0.01f)
            assertEquals(pen.bottom, pen.at(800f), 0.01f)
            assertEquals(height / 800, pen.tall, 0.001f)
        }
        assertEquals(30f, NotingPen(800f).grow(30f, 50f), 0.01f)
        assertEquals(50f, NotingPen(1050f).grow(30f, 50f), 0.01f)
    }

    @Test fun aPageStaysInTheMiddleOfAViewThatIsHigher() {
        val pen = NotingPen(2000f)
        assertEquals(1050f, pen.at(800f) - pen.at(0f), 0.01f)
        assertEquals(400f, (pen.at(800f) + pen.at(0f)) / 2, 0.01f)
        assertEquals(50f, pen.grow(30f, 50f), 0.01f)
    }

    @Test fun aHighPageHasAnArrangementOfItsOwn() {
        assertEquals(listOf(30f, 30f, 30f, 50f, 50f), listOf(800f, 896f, 1000f, 1049f, 2000f).map { NotingPen(it).pick(30f, 50f) })
    }

    @Test fun whatIsEnlargedKeepsItsPlace() {
        val pen = NotingPen(800f)
        pen.enlarged(2f, 10f, 20f, 100f, 200f) { pen.box(10f, 20f, 5f, 5f, 0, 0f) }
        val shape = pen.shapes.single()
        assertEquals(listOf(100f, 200f, 110f, 210f), listOf(shape.left, shape.top, shape.right, shape.bottom))
    }

    @Test fun aTapFindsWhatWasDrawnThereLast() {
        val pen = NotingPen(800f)
        val done = ArrayList<String>()
        pen.onTap(100f, 100f, 400f, 400f) { held -> done += if (held) "hold" else "tap" }
        pen.onTap(300f, 300f, 200f, 200f) { done += "on top" }
        assertTrue(pen.tap(100f, 100f, false) && pen.tap(299f, 499f, true) && pen.tap(300f, 300f, false))
        assertFalse("beside it", pen.tap(500f, 300f, false) || pen.tap(300f, 99f, false))
        assertEquals(listOf("tap", "hold", "on top"), done)
    }

    @Test fun aHoldDoesNothingWhereThereAreOnlyTaps() {
        val pen = NotingPen(800f)
        var taps = 0
        pen.onTap(100f, 100f, 400f, 400f, holds = false) { taps++ }
        assertFalse(pen.tap(200f, 200f, true))
        assertTrue(pen.tap(200f, 200f, false))
        assertEquals(1, taps)
    }

    private companion object {
        val HEIGHTS = listOf(800f, 896f, 1049f)
        val CITIES = listOf(PanelGame.LibertyCity, PanelGame.ViceCity, PanelGame.SanAndreas, PanelGame.SanAndreas3, PanelGame.LibertyStories)
    }
}
