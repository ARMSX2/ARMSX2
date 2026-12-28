// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertTrue
import org.junit.Test

class CityGaugesTest {
    private fun frame(east: Int) = GamePanelFrame().also { it.values[Field.East.ordinal] = east }

    /** It filled the map in the end, and the games have nothing like it. */
    @Test fun theWayTakenIsNotDrawn() {
        val gauges = CityGauges(PanelGame.ViceCity)
        assertTrue("a page changes only with its reading", (0 until 50).none { gauges.sample(frame(20 * it), 50L * it) })
        val pen = NotingPen(896f).also { it.page(gauges, frame(1000)) }
        assertTrue(pen.texts.none { "TRAIL" in it.text })
    }
}
