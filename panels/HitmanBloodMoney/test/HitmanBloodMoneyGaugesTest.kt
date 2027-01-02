// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class HitmanBloodMoneyGaugesTest {
    private fun page(
        v: GamePanelFrame,
        height: Float = 800f,
        gauges: HitmanBloodMoneyGauges = HitmanBloodMoneyGauges(),
        known: Map<String, FloatArray> = mapOf("ratings" to sampleRatings()),
    ) = NotingPen(height, Pictures(emptyMap(), known = known)).also { it.page(gauges, v) }

    @Test fun hidesHealthWeaponAndCompassWithoutNeedingArt() {
        val gauges = HitmanBloodMoneyGauges()
        assertEquals(setOf(Item.Health, Item.Weapon, Item.Compass), gauges.draws(Pictures(emptyMap())))
        assertEquals(0, gauges.changing)
        assertTrue(gauges.stays("weapon2"))
        assertTrue(gauges.stays("ratings"))
        assertFalse(gauges.stays("map"))
        assertFalse(gauges.stays("mapbounds"))
        assertFalse(gauges.stays("maplabels"))
        assertTrue(gauges.stays("healthbar"))
        assertTrue(gauges.stays("mapicons"))
        assertEquals(
            listOf("healthbar", "mapicons", "map", "ratings", "weapon2"),
            gauges.needed(vintageYear()),
        )
        assertEquals(
            listOf("healthbar", "mapicons", "map", "ratings"),
            gauges.needed(vintageYear(flags = 0)),
        )
    }

    @Test fun readsTheLastMarkerAndTheSelectedSpriteFromTheFrame() {
        val v = vintageYear(selected = 3)
        val last = Field.Points.ordinal + GamePanelFrame.POINT_COUNT + 191 * 2
        v.values[last] = (-1250 shl 16) or 275
        v.values[last + 1] = (359 shl 10) or (2 shl 6) or 13
        val mark = HitmanBloodMoneyGauges.RadarIcon(HitmanBloodMoneyFrame(v), 191)
        assertEquals(-1250, mark.rightDm)
        assertEquals(275, mark.aheadDm)
        assertEquals(359, mark.facingDeg)
        assertEquals(2, mark.floorRel)
        assertEquals(13, mark.icon)
        val needed = HitmanBloodMoneyGauges().needed(v)
        assertTrue("weapon3" in needed)
        assertFalse("weapon2" in needed)
    }

    @Test fun fallsBackGracefullyBeforeRatingsLoad() {
        val pen = page(vintageYear(rating = 0x01), known = emptyMap())
        assertTrue(pen.has("\u2014"))
    }

    @Test fun positiveSubPercentHealthDisplaysOnePercentNotZero() {
        val pen = page(vintageYear(health = 3))
        assertTrue(pen.has("1%"))
        assertFalse(pen.has("0%"))
    }

    @Test fun showsHealthThreatAmmoRankAndFloorName() {
        val pen = page(vintageYear(rating = 0x01, floorName = "Outside", disguise = 200))
        val labels = pen.texts.map { it.text }
        assertTrue(labels.contains("78%"))
        assertTrue(labels.contains("SUSPICIOUS"))
        assertTrue(labels.contains("SILVERBALLER"))
        assertTrue(labels.contains("7 / 49"))
        assertTrue(labels.contains("1 / 2"))
        assertTrue(labels.contains("PROFESSIONAL"))
        assertTrue(labels.contains("04:23"))
        assertTrue(labels.contains("75 m"))
        assertTrue(labels.contains("Outside"))
        assertTrue(labels.contains("N"))
    }

    @Test fun tappingRadarCyclesZoomRanges() {
        val gauges = HitmanBloodMoneyGauges()
        val v = vintageYear()
        val pen = page(v, gauges = gauges)
        assertTrue(pen.has("75 m"))

        assertTrue(pen.tapOn("75 m"))
        pen.page(gauges, v)
        assertTrue(pen.has("130 m"))

        assertTrue(pen.tapOn("130 m"))
        pen.page(gauges, v)
        assertTrue(pen.has("35 m"))

        assertTrue(pen.tapOn("35 m"))
        pen.page(gauges, v)
        assertTrue(pen.has("75 m"))
    }

    @Test fun handlesCoinItemAndM00WithAlwaysOnCompassRose() {
        val m00 = vintageYear(
            flags = 0b010,
            weaponName = "COIN",
            selected = 10,
            tension = 0,
            disguise = 0,
            rating = 0x00,
            targetsAlive = 0,
            targetsTotal = 1,
            floorName = "",
            lapTime = 3725,
        )
        val pen = page(m00)
        assertTrue(pen.has("MAP"))
        assertTrue(pen.has("N"))
        assertTrue(pen.has("SAFE"))
        assertTrue(pen.has("COIN"))
        assertFalse(pen.has("7 / 49"))
        assertTrue(pen.has("CLEAR"))
        assertTrue(pen.has("SILENT ASSASSIN"))
        assertTrue(pen.has("1:02:05"))
    }

    @Test fun everythingFitsInsideVisibleAreaAtAllHeights() {
        val frames = listOf(
            vintageYear(),
            vintageYear(flags = 0, weaponName = "", tension = 950, disguise = 900, rating = 0x66, targetsAlive = 0, targetsTotal = 0),
        )
        for (height in listOf(800f, 896f, 1049f)) for (v in frames) {
            val pen = page(v, height)
            assertTrue("$height shapes", pen.shapes.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
            assertTrue("$height texts", pen.texts.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
        }
    }

    internal companion object {
        private fun sampleRatings(): FloatArray {
            val out = FloatArray(49 * 12)
            fun put(index: Int, text: String) {
                for (k in 0 until 12) {
                    val c0 = if (k * 2 < text.length) text[k * 2].code else 0
                    val c1 = if (k * 2 + 1 < text.length) text[k * 2 + 1].code else 0
                    out[index * 12 + k] = (c0 or (c1 shl 8)).toFloat()
                }
            }
            put(0, "SILENT ASSASSIN")
            put(1, "PROFESSIONAL")
            put(48, "MASS MURDERER")
            return out
        }

        private fun pack(f: GamePanelFrame, start: Int, words: Int, s: String) {
            s.take(words * 4 - 1).forEachIndexed { i, ch ->
                val slot = Field.Points.ordinal + start + i / 4
                f.values[slot] = f.values[slot] or (ch.code shl ((i % 4) * 8))
            }
        }

        fun vintageYear(
            flags: Int = 0b111,
            health: Int = 780,
            facing: Int = 0,
            selected: Int = 2,
            clip: Int = 7,
            reserve: Int = 49,
            tension: Int = 350,
            disguise: Int = 420,
            rating: Int = 0x00,
            targetsAlive: Int = 1,
            targetsTotal: Int = 2,
            weaponName: String = "SILVERBALLER",
            floorName: String = "Outside",
            lapTime: Int = 263,
        ): GamePanelFrame {
            val f = GamePanelFrame()
            f.values[Field.Id.ordinal] = PanelGame.HitmanBloodMoney.ordinal
            f.values[Field.Valid.ordinal] = 1
            f.values[Field.Health.ordinal] = health
            f.values[Field.Capacity.ordinal] = 1000
            f.values[Field.LapTime.ordinal] = lapTime
            f.values[Field.Facing.ordinal] = facing
            f.values[Field.Selected.ordinal] = selected
            f.values[Field.Clip.ordinal] = clip
            f.values[Field.Reserve.ordinal] = reserve
            f.values[Field.Points.ordinal] = flags
            f.values[Field.Points.ordinal + 1] = tension
            f.values[Field.Points.ordinal + 2] = disguise
            f.values[Field.Points.ordinal + 16] = rating
            f.values[Field.Points.ordinal + 6] = targetsAlive
            f.values[Field.Points.ordinal + 7] = targetsTotal
            pack(f, 10, 6, weaponName)
            pack(f, 18, 6, floorName)
            val crowd = Field.Points.ordinal + GamePanelFrame.POINT_COUNT
            // Add a target and guard on the map
            f.values[Field.Nearby.ordinal] = 2
            f.values[crowd + 0] = (0 shl 16) or (150 and 0xffff)
            f.values[crowd + 1] = HitmanBloodMoneyGauges.ICON_TARGET
            f.values[crowd + 2] = (120 shl 16) or (0 and 0xffff)
            f.values[crowd + 3] = (90 shl 10) or (1 shl 6) or HitmanBloodMoneyGauges.ICON_ENEMY
            return f
        }
    }
}
