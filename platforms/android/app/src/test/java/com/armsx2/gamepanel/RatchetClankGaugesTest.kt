// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class RatchetClankGaugesTest {
    private val gauges = RatchetClankGauges()

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }

    /** With a weapon for each of [rounds]: what is left of 40 rounds, or null for one that needs none. */
    private fun reading(vararg rounds: Int?, selected: Int = 0, scene: Int = 3) = frame(
        Field.Health to 3, Field.Capacity to 4, Field.Money to 1234567, Field.Scene to scene, Field.Weapons to rounds.size,
        Field.Selected to selected, Field.Held to if (rounds.isEmpty()) 0 else 10,
    ).also { v ->
        for ((i, left) in rounds.withIndex()) {
            v.values[Field.Points.ordinal + i * Gun.SIZE] = if (left == null) 0 else left shl 16 or 40
            v.values[Field.Points.ordinal + i * Gun.SIZE + 1] = 10 + i shl 16
        }
    }

    private fun texts(v: GamePanelFrame, height: Float = 800f) =
        NotingPen(height).also { it.page(gauges, v) }.texts.map { it.text }.filter { "zoom" !in it.lowercase() && "." !in it }

    @Test fun showsWhatHeHas() {
        assertEquals(listOf("Planet Kerwan", "1,234,567", "8", "/ 40", "8", "0"), texts(reading(8, null, 0)))
        assertEquals("a weapon without rounds", listOf("Planet Kerwan", "1,234,567", "8", "0"), texts(reading(8, null, 0, selected = 1)))
        assertEquals("a gadget", listOf("Planet Kerwan", "1,234,567", "8"), texts(reading(8, selected = -1)))
        assertEquals("Clank", listOf("Planet Orxon", "1,234,567"), texts(reading(selected = -1, scene = 10)))
    }

    @Test fun namesEveryLevel() {
        for (scene in 0..18) assertTrue("$scene", texts(reading(8, scene = scene))[0].length > 5)
        assertEquals("Blarg Station", texts(reading(8, scene = 6))[0])
        assertEquals("Planet Veldin", texts(reading(8, scene = 18))[0])
    }

    @Test fun aTapOnTheMapZooms() {
        val v = reading(8)
        assertTrue(gauges.tapped(v, 300f, 500f))
        assertTrue("and back", gauges.tapped(v, 300f, 500f))
        assertFalse("on the planet's name", gauges.tapped(v, 300f, 60f))
        assertFalse("on the weapons", gauges.tapped(v, 900f, 600f))
    }

    @Test fun theMapIsLoadedAgainAsHeExploresIt() {
        assertEquals(2, gauges.changing)
        assertEquals(78, gauges.painted(frame(Field.Unexplored to 77, Field.Money to 5)))
    }

    @Test fun groundHeHasNotSeenIsDarker() {
        val map = intArrayOf(0, 0xffffffff.toInt(), 0xff808080.toInt())
        val icon = map.clone()
        gauges.recolour("area", map)
        gauges.recolour("10", icon)
        assertEquals("nothing there", 0, map[0])
        fun light(color: Int) = (color shr 16 and 255) + (color shr 8 and 255) + (color and 255)
        assertTrue(light(map[1]) > light(map[2]) + 150)
        assertEquals(255, map[2] ushr 24)
        assertEquals("another picture", 0xff808080.toInt(), icon[2])
    }

    @Test fun theGameKeepsWhatThePageHasNoPictureFor() {
        val pictures = listOf("full", "empty", "bolt", "10").associateWith { Bitmap.createBitmap(8, 8, Bitmap.Config.ARGB_8888) }
        fun without(name: String) = gauges.draws(Pictures(pictures - name))
        assertEquals(setOf(Item.Health, Item.Money, Item.Weapon), without(""))
        assertEquals(setOf(Item.Money, Item.Weapon), without("full"))
        assertEquals(setOf(Item.Money, Item.Weapon), without("empty"))
        assertEquals(setOf(Item.Health, Item.Weapon), without("bolt"))
        assertEquals(setOf(Item.Health, Item.Money), without("10"))
    }
}
