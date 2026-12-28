// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class CityGaugesTest {
    private val cities = listOf(PanelGame.LibertyCity, PanelGame.ViceCity, PanelGame.SanAndreas, PanelGame.SanAndreas3, PanelGame.LibertyStories)

    /** The player is 100 metres east and 200 north of the middle of the city. */
    private fun frame(turned: Int, vararg markers: Pair<Int, Int>) = GamePanelFrame().also { v ->
        v.values[Field.East.ordinal] = 1000
        v.values[Field.North.ordinal] = 2000
        v.values[Field.Turned.ordinal] = turned
        v.values[Field.Nearby.ordinal] = markers.size
        markers.forEachIndexed { i, (east, north) ->
            v.values[Field.Points.ordinal + 2 * i] = (1000 + east) shl 16 or (2000 + north and 0xffff)
            v.values[Field.Points.ordinal + 2 * i + 1] = 0xffff00 shl 8 or 5
        }
    }

    private fun map(city: PanelGame) = TurningMap(1, 317f) { CityGauges(city) }

    @Test fun northGoesAroundTheMapAsItTurns() {
        for (city in cities) map(city).northGoesAround(294f) { frame(it) }
    }

    @Test fun theStreetsAndThePlayersArrowTurnWithTheMap() {
        for (city in cities) map(city).streetsAndArrowTurn { turned, facing -> frame(turned).also { it.values[Field.Facing.ordinal] = facing } }
    }

    @Test fun aMarkerIsWhereTheRadarHasIt() {
        fun marker(turned: Int, east: Int, north: Int) = map(PanelGame.ViceCity).marker(frame(turned), frame(turned, east to north))
        // 280 units are 320 metres.
        assertWay("in the east, north up", 87.5f, 0f, marker(0, 1000, 0))
        assertWay("in the north, north up", 0f, -87.5f, marker(0, 0, 1000))
        assertWay("in the east, looking east", 0f, -87.5f, marker(-900, 1000, 0))
        assertWay("in the north, looking east", -87.5f, 0f, marker(-900, 0, 1000))
        assertWay("in the south-west, looking south", 43.75f, -87.5f, marker(1800, -500, -1000))
        assertWay("on the rim, 30 degrees above the right", 250.3f, -144.5f, marker(-300, 20000, 0))
    }

    @Test fun theMapStaysAsItIsWhileTheGameDoesNotSay() {
        val gauges = CityGauges(PanelGame.SanAndreas)
        gauges.sample(frame(-900), 0)
        gauges.sample(frame(MapTurn.KEEPS), 50)
        assertEquals(-90f, gauges.turn.degrees, 0f)
        gauges.reset()
        assertEquals("after a loading screen", -90f, gauges.turn.degrees, 0f)
        gauges.sample(frame(5), 100)
        assertEquals(.5f, gauges.turn.degrees, 0f)
    }

    /** It filled the map in the end, and the games have nothing like it. */
    @Test fun theWayTakenIsNotDrawn() {
        val gauges = CityGauges(PanelGame.ViceCity)
        assertTrue("a page changes only with its reading", (0 until 50).none { gauges.sample(frame(0).also { v -> v.values[Field.East.ordinal] = 20 * it }, 50L * it) })
        assertTrue(map(PanelGame.ViceCity).drawn(frame(0), page = gauges).texts.none { "TRAIL" in it.text || "NORTH UP" in it.text })
    }
}
