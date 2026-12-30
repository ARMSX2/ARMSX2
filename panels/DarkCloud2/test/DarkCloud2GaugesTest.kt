// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class DarkCloud2GaugesTest : FrameValues {
    @Test fun eachMapTileHasItsOwnBorderForFiltering() {
        val colours = IntArray(256 * 192) { if (it % 256 < 16 && it / 256 < 16) -1 else 0 }
        val atlas = Bitmap.createBitmap(colours, 256, 192, Bitmap.Config.ARGB_8888) ?: return
        val tiles = DarkCloud2Gauges().pictures(mapOf("floor" to atlas)).getValue("floor")
        val side = tiles.width / 16
        assertEquals(34, side)
        val pixels = IntArray((side + 1) * (side + 1))
        tiles.getPixels(pixels, 0, side + 1, 0, 0, side + 1, side + 1)
        for (i in pixels.indices)
            assertEquals(if (i % (side + 1) < side && i / (side + 1) < side) -1 else 0, pixels[i])
    }

    @Test fun theFontUsesTheGamesAlphabet() {
        val letters = (DarkCloud2Gauges().gameFont.places as GameFont.Grid).characters
        assertEquals('0', letters[16])
        assertEquals('M', letters[45])
        assertEquals('a', letters[64])
        assertEquals('z', letters[89])
    }

    @Test fun filteringCannotPickUpTheNextRowOfLetters() {
        val ink = IntArray(512 * 96) { -1 }
        val sheet = Bitmap.createBitmap(ink, 512, 96, Bitmap.Config.ARGB_8888) ?: return
        val page = DarkCloud2Gauges()
        val type = page.pictures(mapOf("type" to sheet)).getValue("type")
        val height = (page.gameFont.places as GameFont.Grid).height
        val column = IntArray(height * 3)
        type.getPixels(column, 0, 1, 0, 0, 1, column.size)
        for (i in column.indices)
            assertEquals(if (i % height in 1..20) 255 else 0, column[i] ushr 24)
    }

    @Test fun theUpperScreenKeepsAnythingThePanelCannotDraw() {
        val page = DarkCloud2Gauges()
        val v = DarkCloud2Frames.dungeon()
        val art = listOf("floor", "frame", "items", "weapons").associateWith { FloatArray(0) }
        val all = Pictures(emptyMap(), known = art)
        page.sample(v, 0)
        assertEquals(setOf(Item.Map), page.draws(Pictures(emptyMap(), known = art - "items")))
        assertEquals(setOf(Item.Map, Item.Health, Item.Weapon), page.draws(all))
        assertTrue(page.tapped(v, 305f, 50f))
        assertTrue(page.draws(all).isEmpty())
        page.reset()
        assertTrue(page.draws(all).isEmpty())
        page.sample(DarkCloud2Frames.bag(), 1)
        assertTrue(page.draws(all).isEmpty())
        page.sample(v.put(GamePanelFrame.POINT_COUNT + 185, -1), 2)
        assertEquals(setOf(Item.Map), page.draws(all))
    }

    @Test fun floorFollowsThePlayerAndTheBagIsOneTapAway() {
        val pen = NotingPen(896f)
        val page = DarkCloud2Gauges()
        val v = DarkCloud2Frames.dungeon()
        page.sample(v, 0)
        pen.page(page, v)
        assertTrue(pen.has("Test floor") && pen.has("Underground Channel"))
        assertTrue(pen.turns.contains(45f))
        assertTrue(pen.tap(640f, pen.at(320f), false))
        pen.page(page, v)
        assertTrue(pen.tap(305f, pen.at(80f), false))
        pen.page(page, v)
        assertTrue(pen.has("Key") && pen.tapOn("Map"))
        pen.page(page, v)
        assertTrue(pen.has("Test floor"))
        v.values[Field.Selected.ordinal] = 143
        page.sample(v, 1)
        pen.page(page, v)
        assertTrue(pen.has("Another item"))
        v.values[Field.Selected.ordinal] = -1
        page.sample(v, 2)
        pen.page(page, v)
        assertTrue(pen.has("Test floor"))
    }

    @Test fun goalsAndGaugesShareTheMapAndRespectTheStoryUnlock() {
        val pen = NotingPen(896f)
        val page = DarkCloud2Gauges()
        val v = DarkCloud2Frames.dungeon()
        pen.page(page, v)
        assertTrue(pen.has("Defeat all in 3 min") && pen.has("???") && pen.has("Max's right-hand weapon only"))
        assertTrue(pen.has("Maximilian") && pen.has("04") && pen.has("22/44") && pen.has("36/36"))
        v.put(GamePanelFrame.POINT_COUNT + 195, 160, 5, 1, 0x98)
        v.put(GamePanelFrame.POINT_COUNT + 185, 1)
        pen.page(page, v)
        assertTrue(pen.has("Defeat all in 2:40") && pen.has("Clear Spheda") && pen.has("Monica's magic only"))
        assertTrue(pen.has("Monica") && !pen.has("???"))
        v.put(GamePanelFrame.POINT_COUNT + 195, 0, 0, 0, 0)
        v.put(GamePanelFrame.POINT_COUNT + 185, -1)
        pen.page(page, v)
        assertTrue(pen.has("Test floor"))
        assertFalse(pen.has("Monica") || pen.has("Maximilian") || pen.has("Clear Spheda") || pen.has("22/44"))
    }

    @Test fun aGapDoesNotMoveLaterNamesOrMedalCounts() {
        val pen = NotingPen(896f)
        val page = DarkCloud2Gauges()
        val v = DarkCloud2Frames.bag()
        val data = DarkCloud2Frame(v)
        assertEquals(232, data.low(2))
        assertEquals(3, data.high(2))
        assertEquals(209, data.low(143))
        assertEquals(7, data.high(143))
        pen.page(page, v)
        assertTrue(pen.has("Case") && pen.has("0") && pen.has("999"))
        assertFalse(pen.has("Another item"))
        assertTrue(pen.tap(318f, pen.at(67f), false))
        pen.page(page, v)
        assertTrue(pen.has("Another item") && pen.has("2000"))
        assertFalse(pen.has("Key"))
        assertTrue(pen.tap(732f, pen.at(67f), false))
        pen.page(page, v)
        assertTrue(pen.has("Key"))
    }

    @Test fun onlyMovingTheGameCursorChangesThePageAfterATap() {
        val pen = NotingPen(1049f)
        val page = DarkCloud2Gauges()
        val v = DarkCloud2Frames.bag(143)
        assertTrue(page.sample(v, 0))
        pen.page(page, v)
        assertTrue(pen.has("2000"))
        assertTrue(pen.tap(732f, pen.at(67f), false))
        assertFalse(page.sample(v, 50))
        pen.page(page, v)
        assertTrue(pen.has("Key"))
        v.values[Field.Selected.ordinal] = 142
        assertTrue(page.sample(v, 100))
        pen.page(page, v)
        assertTrue(pen.has("2000"))
        page.reset()
        pen.page(page, DarkCloud2Frames.bag())
        assertTrue(pen.has("Key"))
    }
}
