// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals

/**
 * A round map that turns like the game's, as a [NotingPen] has it: the shape with the number [rim] is a disc of [radius] around its
 * middle, in the units that the map is drawn with before it is enlarged.
 */
internal class TurningMap(private val rim: Int, private val radius: Float, private val gauges: () -> GameGauges) {
    fun drawn(v: GamePanelFrame, height: Float = 896f, page: GameGauges = gauges()) = NotingPen(height).also {
        page.sample(v, 0)
        it.page(page, v)
    }

    /** The way from the middle of the map to a place on the page, to the right and down. */
    private fun way(pen: NotingPen, x: Float, y: Float): Pair<Float, Float> {
        val rim = pen.shapes[rim]
        val k = radius * 2 / (rim.right - rim.left)
        return (x - (rim.left + rim.right) / 2) * k to (y - (rim.top + rim.bottom) / 2) * k
    }

    /** Where the sign for north is. The letter stands on a line a little below the middle of the sign. */
    fun north(v: GamePanelFrame, height: Float = 896f): Pair<Float, Float> {
        val pen = drawn(v, height)
        val n = pen.texts.single { it.text == "N" }
        return way(pen, (n.left + n.right) / 2, n.y - n.size * 14 / 40)
    }

    /** Where the first shape is that only comes with a marker. */
    fun marker(without: GamePanelFrame, with: GamePanelFrame): Pair<Float, Float> {
        val before = drawn(without).shapes.map { it.toString() }
        val pen = drawn(with)
        val at = pen.shapes.first { it.toString() !in before }
        return way(pen, (at.left + at.right) / 2, (at.top + at.bottom) / 2)
    }

    /** Checks that north goes around the map as it turns, [far] from its middle. */
    fun northGoesAround(far: Float, frame: (turned: Int) -> GamePanelFrame) {
        for (height in listOf(896f, 1048f)) {
            for ((turned, way) in mapOf(0 to (0 to -1), -900 to (-1 to 0), 900 to (1 to 0), 1800 to (0 to 1))) {
                assertWay("north at $turned", far * way.first, far * way.second, north(frame(turned), height))
            }
        }
    }

    /** Checks that the streets turn with the map, and that the player's arrow shows the way he faces against what the map has on top. */
    fun streetsAndArrowTurn(frame: (turned: Int, facing: Int) -> GamePanelFrame) {
        for ((turned, facing) in listOf(-300 to 70, 0 to 40, 500 to 100)) {
            assertEquals("at $turned, facing $facing", listOf(turned / 10f, facing + turned / 10f), drawn(frame(turned, facing)).turns)
        }
    }
}

internal fun assertWay(what: String, right: Float, down: Float, way: Pair<Float, Float>) {
    assertEquals("$what, to the right", right, way.first, 1f)
    assertEquals("$what, down", down, way.second, 1f)
}
