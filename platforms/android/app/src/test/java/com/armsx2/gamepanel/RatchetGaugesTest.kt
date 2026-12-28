// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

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
    }

    @Test fun gamesThatReloadPicturesDuringPlay() {
        val repainting = setOf(
            PanelGame.RatchetClank3, PanelGame.RogueGalaxy, PanelGame.Jak2, PanelGame.DirgeOfCerberus,
            PanelGame.Sly3, PanelGame.Sly3Europe, PanelGame.SlyCooper, PanelGame.SlyRaccoon, PanelGame.Persona4,
            PanelGame.ChampionsOfNorrath, PanelGame.ChampionsOfNorrathEurope, PanelGame.ChampionsOfNorrathSpain,
            PanelGame.DarkAlliance, PanelGame.DarkAlliance2,
            PanelGame.Carbon, PanelGame.CarbonCollectors, PanelGame.CarbonEurope, PanelGame.CarbonEuropeCollectors,
            PanelGame.CarbonRussian, PanelGame.Undercover, PanelGame.UltimateAlliance,
            PanelGame.ModernCombat, PanelGame.ModernCombatEurope, PanelGame.CallOfDuty3, PanelGame.CallOfDuty3Europe,
            PanelGame.ValkyrieProfile2, PanelGame.ValkyrieProfile2Japan, PanelGame.TalesOfTheAbyss,
            PanelGame.MidnightClub3, PanelGame.MidnightClub3Later, PanelGame.MidnightClub3Remix, PanelGame.MidnightClub3RemixEurope,
            PanelGame.DigitalDevilSaga2, PanelGame.Godfather, PanelGame.GodfatherEurope, PanelGame.BeyondGoodAndEvil,
            PanelGame.RatchetClank, PanelGame.KingdomHearts2,
        )
        val games = PanelGame.entries - PanelGame.None
        assertEquals(repainting, games.filter { it.gauges!!().changing != 0 }.toSet())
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

    @Test fun iconsHaveTheGamesColour() {
        for (name in listOf("39", "bolt")) {
            val icon = intArrayOf(0, 0xff404040.toInt(), 0x7f868686)
            gauges.recolour(name, icon)
            assertEquals(name, listOf(0, 0xff806437.toInt(), 0x7fffc86e), icon.toList())
        }
        val numbers = intArrayOf(0xff004280.toInt(), 0xff000000.toInt())
        for (name in listOf("wide", "wide letters", "digits", "plates")) gauges.recolour(name, numbers)
        assertEquals("no colours", listOf(0xff004280.toInt(), 0xff000000.toInt()), numbers.toList())
    }

    // ---- The game's own gauges ----

    @Test fun nanotechHasTheGamesDigits() {
        val signs = Pictures(emptyMap(), known = mapOf("digits" to FloatArray(0)))
        fun digits(health: Int, most: Int) = NotingPen(896f, signs).also { it.page(gauges, frame(Field.Health to health, Field.Capacity to most)) }
            .letters.filter { it.color == 0xfffecb65.toInt() } // and not their shadows
        for ((expected, digits) in listOf(
            listOf(0, 4) to digits(4, 10), listOf(3, 7) to digits(37, 50), listOf(1, 2, 0) to digits(120, 200), listOf(0, 0) to digits(-5, 0),
        )) {
            assertEquals(expected, digits.map { it.left / 128 })
            assertTrue("one after the other", digits.zipWithNext().all { (a, b) -> a.at.right < b.at.left })
            assertTrue("in the bar and before the number for all of it", digits.first().at.left > 40 + 22 * K && digits.last().at.right < 40 + 105 * K)
        }
        val pen = NotingPen(896f)
        pen.page(gauges, frame(Field.Health to 4, Field.Capacity to 10))
        assertTrue("without the pictures", pen.has("04") && pen.has("/10") && pen.has("EXP"))
    }

    /** Notes the dark part of the bar. */
    private class Dark : Pen() {
        val dark = ArrayList<Pair<Float, Float>>()

        init {
            canvas = android.graphics.Canvas()
            pictures = Pictures(emptyMap())
            right = GamePanelFit.WIDTH
            top = -48f
            bottom = 848f
        }

        override fun box(x: Float, y: Float, w: Float, h: Float, color: Int, corner: Float) {
            if (color == 0xb2000000.toInt()) dark += x to x + w
        }
    }

    private fun dark(vararg values: Pair<Field, Int>) = Dark().also { with(gauges) { it.draw(frame(*values)) } }.dark.single()

    @Test fun theBarIsAsLongAsHisHealth() {
        fun empty(health: Int, most: Int = 10) = dark(Field.Health to health, Field.Capacity to most).let { (from, until) -> until - from }
        val all = empty(0)
        assertEquals(147.5f * K, all, .01f)
        assertEquals(0f, empty(10), .01f)
        assertEquals(all / 2, empty(5), .01f)
        assertEquals(all * .9f, empty(20, 200), .01f)
        assertEquals("more than there can be", 0f, empty(50), .01f)
        assertEquals("it ends where it did", dark(Field.Capacity to 10).second, dark(Field.Health to 7, Field.Capacity to 10).second, .01f)
    }

    /** The title above the weapon says what is in his hand, and the weapon's plate stays while that is the wrench. */
    @Test fun theWeaponStaysOnItsPlateWhileHeSwingsTheWrench() {
        val pen = NotingPen(896f)
        val shooting = frame(Field.Weapons to 1, Field.Held to 39, Field.Selected to 0, Field.Money to 1234567).also {
            it.values[Field.Points.ordinal] = 28 shl 16 or 30
            it.values[Field.Points.ordinal + 1] = 39 shl 16 or (3 shl 8) or 50
        }
        val swinging = GamePanelFrame().also { shooting.values.copyInto(it.values) }.also {
            it.values[Field.Held.ordinal] = 9
            it.values[Field.Selected.ordinal] = -1
        }
        gauges.sample(shooting, 0)
        pen.page(gauges, shooting)
        val plate = pen.texts.filter { it.text in listOf("28/30", "V3") }.map { it.toString() }
        assertEquals(2, plate.size)
        assertTrue(pen.has("SHOCK BLASTER V3") && pen.has("1234567"))
        gauges.sample(swinging, 100)
        pen.page(gauges, swinging)
        assertEquals("nothing moves", plate, pen.texts.filter { it.text in listOf("28/30", "V3") }.map { it.toString() })
        assertTrue(pen.has("OMNIWRENCH") && !pen.has("SHOCK BLASTER V3"))
    }

    @Test fun platesThatAreCutOffBreakNothing() {
        for (numbers in listOf(FloatArray(0), FloatArray(7) { 1f }, FloatArray(64) { it / 16 % 6f }, FloatArray(400) { Float.NaN })) {
            NotingPen(896f, Pictures(emptyMap(), known = mapOf("plates" to numbers))).page(PanelGame.RatchetClank3.gauges!!(), frame(Field.Health to 3, Field.Capacity to 10))
        }
    }

    private companion object {
        /** How large a pixel of the game's gauge is on the Duo's page. */
        const val K = 580 / 190f
    }
}
