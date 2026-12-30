// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Canvas
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class KingdomHearts2GaugesTest {
    private val gauges = KingdomHearts2Gauges()

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }

    /** What a page draws, with every picture there. */
    private class Names : Pen() {
        val names = ArrayList<String>()

        init {
            canvas = Canvas()
            pictures = Pictures(emptyMap())
            right = GamePanelFit.WIDTH
            bottom = GamePanelFit.HEIGHT
        }

        override fun picture(name: String, x: Float, y: Float, w: Float, h: Float, color: Int): Boolean = names.add(name)
    }

    private fun reading(vararg values: Pair<Field, Int>) = frame(
        Field.Health to 20, Field.Capacity to 20, Field.Magic to 50, Field.MagicCap to 100, Field.Shown to 3, Field.Changed to 1,
        Field.Energy to 500, Field.Level to 2, Field.Scene to (7 shl 8), *values,
    )

    private fun names(v: GamePanelFrame) = Names().also { with(gauges) { it.draw(v) } }.names

    @Test fun showsTheDriveTheFormAndTheSummon() {
        val drive = names(reading())
        assertTrue(drive.containsAll(listOf("drive", "drivePlate", "driveFill", "n2", "mp", "sora0")))
        assertFalse("max" in drive)
        assertTrue("max" in names(reading(Field.Condition to 1)))
        assertTrue(names(reading(Field.Changed to 2)).containsAll(listOf("form", "formPlate", "formFill", "f2")))
        assertTrue(names(reading(Field.Changed to 3)).containsAll(listOf("summon", "formPlate", "formFill", "f2")))
        assertTrue(names(reading(Field.Changed to 0)).none { it.startsWith("drive") || it.startsWith("form") || it == "summon" || it == "n2" })
    }

    @Test fun leavesOutWhatTheGameHasNotExplainedYet() {
        val face = names(reading(Field.Shown to 0, Field.Changed to 0))
        assertEquals(listOf("sora0"), face)
        assertFalse("mp" in names(reading(Field.Shown to 1)))
        assertFalse("arc" in names(reading(Field.Shown to 2)))
    }

    @Test fun showsMagicComeBack() {
        assertTrue("mpFill" in names(reading()))
        val back = names(reading(Field.Magic to 0, Field.Charging to 400))
        assertTrue("mpLow" in back)
        assertFalse("mpFill" in back || "mp" in back)
    }

    @Test fun hisFaceShowsHowHeIs() {
        assertTrue("sora0" in names(reading(Field.Health to 6)))
        assertTrue("sora2" in names(reading(Field.Health to 5)))
        assertFalse(gauges.sample(reading(Field.Health to 20), 1000))
        assertTrue("he is hit", gauges.sample(reading(Field.Health to 15), 1100))
        assertTrue("sora1" in names(reading(Field.Health to 15)))
        assertFalse(gauges.sample(reading(Field.Health to 15), 1700))
        assertTrue("and it is over", gauges.sample(reading(Field.Health to 15), 1900))
        assertTrue("sora0" in names(reading(Field.Health to 15)))
        assertFalse("he is healed", gauges.sample(reading(Field.Health to 20), 2000))
        gauges.reset()
        assertFalse("another game", gauges.sample(reading(Field.Health to 3), 2100))
    }

    @Test fun onlyMoreThanSixtyPointsHaveATail() {
        assertFalse("tail" in names(reading(Field.Health to 60, Field.Capacity to 60)))
        assertFalse("tail" in names(reading(Field.Health to 60, Field.Capacity to 100)))
        assertTrue("tail" in names(reading(Field.Health to 61, Field.Capacity to 100)))
    }

    @Test fun aFriendWhoIsDownIsRed() {
        val v = reading(Field.Members to 2)
        listOf(10 shl 16 or 20, 5 shl 16 or 10, 0, 20, 5 shl 16 or 10, 1).forEachIndexed { i, value -> v.values[Field.Points.ordinal + i] = value }
        val drawn = names(v)
        assertTrue("friend0" in drawn && "down1" in drawn)
        assertFalse("down0" in drawn || "friend1" in drawn)
    }

    @Test fun hasTheMapOnlyWhileTheGameShowsIt() {
        assertFalse("key" in names(reading()))
        val exploring = reading(Field.Radar to 1)
        assertTrue("key" in names(exploring) && "land" in names(exploring))
        assertFalse(gauges.tapped(reading(), 300f, 400f))
        assertTrue(gauges.tapped(exploring, 300f, 400f))
        assertTrue("and back", gauges.tapped(exploring, 300f, 400f))
        assertFalse("beside the map", gauges.tapped(exploring, 900f, 400f))
    }

    @Test fun namesTheWorld() {
        fun title(world: Int) = NotingPen(800f).also { it.page(gauges, reading(Field.Scene to (world shl 8))) }.texts.map { it.text }
        assertEquals(listOf("Twilight Town"), title(2))
        assertEquals(listOf("Halloween Town"), title(14))
        assertEquals(listOf("The World That Never Was"), title(18))
        assertEquals(emptyList<String>(), title(99))
    }

    @Test fun mapAndFacesAreLoadedAgainInAnotherRoom() {
        assertEquals(6, gauges.changing)
        val here = gauges.painted(reading(Field.Room to 5, Field.Face to 7))
        assertEquals(here, gauges.painted(reading(Field.Room to 5, Field.Face to 7, Field.Health to 1)))
        assertNotEquals(here, gauges.painted(reading(Field.Room to 6, Field.Face to 7)))
        assertNotEquals(here, gauges.painted(reading(Field.Room to 5, Field.Face to 8)))
    }

    @Test fun theGaugesStayInAnotherRoom() {
        assertEquals("only the map and the faces are asked for", gauges.changing, gauges.ofScene)
        for (name in listOf("area", "land", "extent")) assertFalse(name, gauges.stays(name))
        val left = listOf("arc", "sora0", "sora2", "friend0", "down1", "n0", "key", "area").filter(gauges::stays)
        assertEquals(setOf(Item.Health, Item.Magic, Item.Energy, Item.Party), gauges.draws(Pictures(left.associateWith { Bitmap.createBitmap(8, 8, Bitmap.Config.ARGB_8888) })))
    }

    @Test fun enemiesWhoComeAndGoDoNotTurnThePageOver() {
        val exploring = reading(Field.Radar to 1, Field.East to 300)
        val fight = reading()
        fun hasMap(v: GamePanelFrame) = "key" in names(v)
        assertFalse(gauges.sample(exploring, 1000))
        assertFalse(gauges.sample(fight, 1100))
        assertTrue("they may be gone again at once", hasMap(fight))
        gauges.sample(exploring, 1900)
        gauges.sample(fight, 2000)
        assertFalse(gauges.sample(fight, 2850))
        assertTrue(hasMap(fight))
        assertTrue("the page has to be drawn again", gauges.sample(fight, 2900))
        assertFalse(hasMap(fight))
        assertFalse(gauges.sample(fight, 3000))
        assertFalse(gauges.sample(exploring, 3100))
        assertTrue("the map comes back at once", hasMap(exploring))
        gauges.reset()
        assertFalse("another room", hasMap(fight))
    }

    @Test fun theGameKeepsWhatThePageHasNoPictureFor() {
        val pictures = listOf("arc", "sora0", "friend1", "area").associateWith { Bitmap.createBitmap(8, 8, Bitmap.Config.ARGB_8888) }
        fun without(name: String) = gauges.draws(Pictures(pictures - name))
        val sora = setOf(Item.Health, Item.Magic, Item.Energy)
        assertEquals(sora + Item.Party + Item.Map, without(""))
        assertEquals(setOf(Item.Map), without("arc"))
        assertEquals(setOf(Item.Party, Item.Map), without("sora0"))
        assertEquals(sora + Item.Map, without("friend1"))
        assertEquals(sora + Item.Party, without("area"))
    }
}
