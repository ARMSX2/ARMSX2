// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class RatchetGaugesTest {
    private val gauges = PanelGame.RatchetClank3.gauges!!()

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }

    @Test fun aTapOnTheMapZooms() {
        val withMap = frame(Field.Unexplored to 100)
        assertTrue(gauges.tapped(withMap, 300f, 500f))
        assertTrue("and back", gauges.tapped(withMap, 300f, 500f))
        assertFalse("on his health", gauges.tapped(withMap, 300f, 100f))
        assertFalse("on the weapons", gauges.tapped(withMap, 900f, 500f))
        assertFalse("where there is no map", gauges.tapped(frame(Field.Unexplored to -1), 300f, 500f))
    }

    // The emulator's side has the map as the first of the game's pictures in memory, and a test there says so too.
    @Test fun onlyTheMapIsLoadedAgainAsHeExploresIt() {
        assertEquals(2, gauges.changing)
        assertEquals(78, gauges.painted(frame(Field.Unexplored to 77, Field.Money to 5)))
        assertEquals("all of it seen", 1, gauges.painted(frame(Field.Unexplored to 0)))
        assertEquals("an area without a map", 0, gauges.painted(frame(Field.Unexplored to -1)))
        val repainting = setOf(PanelGame.RatchetClank3, PanelGame.RogueGalaxy, PanelGame.Sly3, PanelGame.Jak2, PanelGame.DirgeOfCerberus, PanelGame.SlyCooper, PanelGame.Persona4, PanelGame.ChampionsOfNorrath, PanelGame.DarkAlliance, PanelGame.DarkAlliance2, PanelGame.Carbon, PanelGame.Undercover, PanelGame.UltimateAlliance, PanelGame.ModernCombat, PanelGame.CallOfDuty3, PanelGame.ValkyrieProfile2, PanelGame.TalesOfTheAbyss, PanelGame.MidnightClub3, PanelGame.MidnightClub3Later, PanelGame.DigitalDevilSaga2, PanelGame.Godfather, PanelGame.BeyondGoodAndEvil, PanelGame.RatchetClank, PanelGame.KingdomHearts2)
        for (game in PanelGame.entries - PanelGame.None - repainting) assertEquals("$game", 0, game.gauges!!().changing)
    }

    @Test fun groundHeHasNotSeenIsDarker() {
        val map = intArrayOf(0, 0xffffffff.toInt(), 0xff808080.toInt())
        gauges.recolour("area", map)
        assertEquals("nothing there", 0, map[0])
        fun light(color: Int) = (color shr 16 and 255) + (color shr 8 and 255) + (color and 255)
        assertTrue("$map", light(map[1]) > light(map[2]) + 150)
        assertEquals(255, map[2] ushr 24)
    }

    @Test fun theCardKeepsTheWeaponWhileHeHoldsSomethingElse() {
        fun reading(held: Int, selected: Int) = frame(Field.Weapons to 2, Field.Held to held, Field.Selected to selected).also {
            it.values[Field.Points.ordinal + 1] = 39 shl 16
            it.values[Field.Points.ordinal + Gun.SIZE + 1] = 119 shl 16
        }
        fun card(held: Int, selected: Int = -1): List<Int?> {
            val v = reading(held, selected)
            gauges.sample(v, 0)
            val card = (gauges as RatchetGauges).card(v, List(2) { Gun(v, it) })
            return listOf(card.gun?.number, card.item)
        }
        assertEquals("the wrench alone", listOf(null, 9), card(9))
        assertEquals("a gadget alone", listOf(null, 11), card(11))
        assertEquals("something without a name", listOf(null, 9), card(25))
        assertEquals("a weapon", listOf(119, null), card(119, 1))
        assertEquals("the wrench after it", listOf(119, 9), card(9))
        assertEquals("a gadget after it", listOf(119, 20), card(20))
        assertEquals("something without a name after it", listOf(119, null), card(0))
        assertEquals("another weapon", listOf(39, null), card(39, 0))
        gauges.reset()
        assertEquals("another place", listOf(null, 9), card(9))
    }

    @Test fun iconsAreTwiceAsBright() {
        val icon = intArrayOf(0, 0xff404040.toInt(), 0x7f868686)
        gauges.recolour("39", icon)
        assertArrayEquals(intArrayOf(0, 0xff808080.toInt(), 0x7fffffff), icon)
    }
}
