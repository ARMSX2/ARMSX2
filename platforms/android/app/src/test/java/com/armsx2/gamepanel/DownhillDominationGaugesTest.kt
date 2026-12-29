// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class DownhillDominationGaugesTest {
    /** Speed, seconds, points, health, boost, weapon, bottles, place, riders, and how far down each is. */
    private fun page(vararg values: Int, height: Float = 800f) = NotingPen(height, all).also { pen ->
        pen.page(DownhillDominationGauges(), GamePanelFrame().also { v ->
            for ((i, value) in values.withIndex()) v.values[Field.Points.ordinal + i] = value
        })
    }

    private val sheet = DownhillDominationGauges.NEEDED.associateWith { Bitmap.createBitmap(8, 8, Bitmap.Config.ARGB_8888) }
    private val all = Pictures(sheet)

    @Test fun theGameKeepsItsDisplayUntilThePicturesAreThere() {
        val gauges = DownhillDominationGauges()
        assertEquals(setOf(Item.Map, Item.Rank, Item.Speed, Item.Clock, Item.Score, Item.Health, Item.Energy, Item.Weapon), gauges.draws(all))
        assertEquals(13, sheet.size)
        for (name in sheet.keys) assertEquals(name, emptySet<Item>(), gauges.draws(Pictures(sheet - name)))
    }

    @Test fun namesTheWeapon() {
        val names = (0..4).map { page(20, 5, 0, 1000, 0, it, 3, 1, 1, 0).texts.single().text }
        assertEquals(listOf("Punch", "Kick", "Check", "Stick", "Bottle 3"), names)
        assertEquals("Bottle", page(20, 5, 0, 1000, 0, 4, 0, 1, 1, 0).texts.single().text)
        assertEquals("a race without weapons", 0, page(20, 5, 0, 1000, 0, -1, 3, 1, 1, 0).texts.size)
    }

    @Test fun readsTheWeaponNameFromTheEuropeanDisc() {
        val pen = page(25, 32, 4000, 900, 500, 4, 2, 1, 1, *IntArray(10), 0x7473e954)
        assertEquals("Tést 2", pen.texts.single().text)
    }

    @Test fun theCourseGoesFromTheTopToTheBottom() {
        assertEquals(96f to 68f, DownhillDominationGauges.along(0f))
        assertEquals(464f to 740f, DownhillDominationGauges.along(1f))
        assertEquals(464f to 740f, DownhillDominationGauges.along(1.5f))
        val way = (0..100).map { DownhillDominationGauges.along(it / 100f) }
        assertTrue(way.zipWithNext().all { (a, b) -> b.first > a.first && b.second > a.second })
        assertEquals(68f + 672f / 4, way[25].second, .01f)
    }

    @Test fun hasAMarkForEveryRiderWhoIsThere() {
        val none = page(20, 5, 0, 1000, 0, 0, 0, 1, 3, -1, -1, -1).shapes.size
        assertEquals(none + 2, page(20, 5, 0, 1000, 0, 0, 0, 1, 3, 10, -1, -1).shapes.size)
        assertEquals(none + 6, page(20, 5, 0, 1000, 0, 0, 0, 1, 3, 10, 20, 30).shapes.size)
    }

    @Test fun lampsAndBoostLightUpOneAfterAnother() {
        fun lit(health: Int, boost: Int) = page(20, 5, 0, health, boost, 0, 0, 1, 1, 0).shapes.size
        val dark = lit(0, 0)
        assertEquals(listOf(1, 1, 3, 5), listOf(100, 200, 600, 1000).map { lit(it, 0) - dark })
        assertEquals(listOf(1, 1, 5, 10), listOf(50, 100, 500, 1000).map { lit(0, it) - dark })
    }

    @Test fun everythingFitsOnThePage() {
        for (height in listOf(800f, 896f, 1048f)) {
            val pen = page(99, 3599, 999999, 1000, 1000, 4, 99, 10, 10, *IntArray(10) { it * 111 }, height = height)
            assertTrue(pen.shapes.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
            assertTrue(pen.texts.all { it.left >= pen.left && it.right <= pen.right })
        }
    }
}
