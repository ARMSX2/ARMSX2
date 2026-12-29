// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class SonsOfLibertyGaugesTest {
    private val gauges = PanelGame.SonsOfLiberty.gauges!!()

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }

    private fun GamePanelFrame.put(index: Int, vararg values: Int) = values.copyInto(this.values, Field.Points.ordinal + index)

    // The emulator's side has the walls as the first of the game's pictures in memory, and a test there says so too.
    @Test fun onlyTheWallsBelongToAnArea() {
        for (game in listOf(PanelGame.SonsOfLiberty, PanelGame.SonsOfLibertyEurope, PanelGame.Substance)) {
            val page = game.gauges!!() as SonsOfLibertyGauges
            assertEquals(2, page.ofScene)
            assertEquals(if (game == PanelGame.SonsOfLibertyEurope) 20000f else 17671f, page.radarDepth, 0f)
        }
        assertFalse(gauges.stays("walls"))
        for (name in listOf("type", "gear", "noise")) assertTrue(name, gauges.stays(name))
    }

    @Test fun aWeaponHasItsNameAndItsCount() {
        val v = frame()
        // "CHAFF.G", 4 of 20.
        v.put(0, 0x46414843, 0x00472e46, 0, 4 shl 16 or 20)
        val weapon = InUse(v, 0)
        assertEquals("CHAFF.G", weapon.name)
        assertEquals(4, weapon.left)
        assertEquals(20, weapon.most)
        assertEquals("nothing in use", "", InUse(v, 1).name)
    }

    @Test fun anotherGaugeHasItsNameAndHowFullItIs() {
        val v = frame(Field.Others to 2)
        v.put(14, 0x50495247, 0x31764c20, 0, 450, 0x0d4ea7, 0x0e9aaf)
        assertEquals("GRIP Lv1", OtherGauge(v, 1).name)
        assertEquals(450, OtherGauge(v, 1).level)
        assertEquals(0xff0d4ea7.toInt(), OtherGauge(v, 1).from)
        assertEquals(0xff0e9aaf.toInt(), OtherGauge(v, 1).to)
    }

    @Test fun marksAndDoorsAreUnpackedAsTheReaderPacksThem() {
        val v = frame(Field.Nearby to 2, Field.Doors to 1)
        fun place(x: Int, y: Int, bits: Int) = (x and 0x7ff shl 21) or (y and 0x7ff shl 10) or bits
        v.put(26, place(0, 0, 0), 0, place(300, -500, 2 or 16 or 32 or 64), 1024 or (4 shl 12) or (600 shl 18), place(-1000, 5, 1), place(1000, -5, 0))
        val soliton = SolitonReading(v)
        assertEquals(0, soliton.blips[0].kind)
        val guard = soliton.blips[1]
        assertEquals(3000f, guard.x, 0f)
        assertEquals(-5000f, guard.y, 0f)
        assertEquals(2, guard.kind)
        assertTrue(guard.elsewhere && guard.heard && guard.sees)
        assertFalse(guard.found || guard.always)
        assertEquals(1024, guard.direction)
        assertEquals(4, guard.angle)
        assertEquals(6000f, guard.reach, 0f)
        val door = soliton.doors.single()
        assertEquals(listOf(-10000f, 50f, 10000f, -50f), listOf(door.x, door.y, door.x2, door.y2))
        assertTrue(door.locked)
        assertFalse(door.elsewhere)
    }

    @Test fun theGameKeepsItsRadarUntilThereAreWalls() {
        assertEquals(setOf(Item.Health, Item.Weapon, Item.Ammunition), gauges.draws(Pictures(emptyMap())))
        assertTrue(Item.Map in gauges.draws(Pictures(mapOf("walls" to Bitmap.createBitmap(18, 1, Bitmap.Config.ARGB_8888)))))
    }
}
