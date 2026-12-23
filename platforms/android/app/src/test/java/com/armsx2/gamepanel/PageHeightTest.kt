// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** The pages in the least height, and in the heights that the lower screens of a Retroid Pocket Duo and of an Ayn Thor have below the bar. */
class PageHeightTest {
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

    private companion object {
        val HEIGHTS = listOf(800f, 896f, 1049f)
    }
}
