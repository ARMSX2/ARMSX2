// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+
package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class DotHackInfectionGaugesTest {
    @Test fun idleShowsOnlyTheTitleAndDropsOldTouches() {
        for (height in listOf(800f, 960f, 1050f)) {
            val pen = NotingPen(height)
            val page = DotHackInfectionGauges()
            val live = DotHackInfectionFrames.example(1)
            pen.page(page, live)
            assertEquals(setOf(Item.Party), page.draws(pen.pictures))
            assertTrue(pen.tap(740f, pen.at(170f), false))

            page.reset()
            pen.page(page, GamePanelFrame())
            assertEquals(listOf("The World"), pen.texts.map { it.text })
            assertFalse(pen.tap(740f, pen.at(170f), false))
            assertFalse(pen.tap(1030f, pen.at(735f), false))

            pen.page(page, live)
            assertFalse(pen.has("The World"))
            assertEquals(setOf(Item.Party), page.draws(pen.pictures))
            assertTrue(pen.tap(1030f, pen.at(735f), false))
        }
    }

    @Test fun skillRowsShowLocalEffectsAndCostsWithoutChangingTheReading() {
        for (h in listOf(800f, 870f, 896f, 960f, 1049f)) {
            val page = DotHackInfectionGauges()
            val pen = NotingPen(h)
            val v = DotHackInfectionFrames.example(1)
            val a = v.values
            val p = Field.Points.ordinal
            a[p + 48] = 3
            val effects = listOf("Strike", "Recover", "Fire")
            val bytes = effects.map { it.length } + effects.joinToString("").map { it.code }
            bytes.forEachIndexed { i, value ->
                val word = Field.Vehicle.ordinal + i / 4
                a[word] = a[word] or (value shl (8 * (i % 4)))
            }
            val before = a.copyOf()
            fun draw() = pen.page(page, v)
            draw()
            assertTrue(pen.tap(1080f, pen.at(735f), false))
            draw()
            assertTrue(pen.has("Current SP   49 / 62"))
            assertTrue(pen.has("Tap a skill for details"))
            val top = pen.at(367f) - 278
            for ((row, effect) in effects.withIndex()) {
                assertTrue(pen.tap(185f, top + 100 + row * 101, false))
                draw()
                assertTrue(pen.has(effect))
                assertTrue(pen.has("SP after use   39"))
                assertFalse(pen.tap(305f, top + 504, false))
                assertFalse(pen.tap(305f, top + 504, true))
                assertFalse(pen.tapOn(effect))
            }
            assertTrue(pen.tap(185f, top + 302, false))
            draw()
            assertTrue(pen.has("Tap a skill for details"))
            assertTrue(pen.has("VIRUS CORES"))
            assertEquals(setOf(Item.Party), page.draws(pen.pictures))
            assertTrue(before.contentEquals(a))
        }
    }

    @Test fun gateDetailsOnlyAppearForKnownAreasAndValidAttributes() {
        val page = DotHackInfectionGauges()
        val pen = NotingPen(800f)
        for (area in 0..2) {
            val v = DotHackInfectionFrames.example(area)
            v.values[Field.StuntmanSign.ordinal] = 1
            for (attribute in listOf(0, 4, 7, Int.MIN_VALUE, Int.MAX_VALUE)) {
                v.values[Field.StuntmanPenalty.ordinal] = attribute
                pen.page(page, v)
                assertEquals(attribute == 4 && area != 0,
                    pen.has(if (area == 2) "B2   Wood  Lv 1" else "Wood  Lv 1"))
            }
            v.values[Field.StuntmanPenalty.ordinal] = 6
            v.values[Field.StuntmanSign.ordinal] = 100
            pen.page(page, v)
            assertFalse(pen.texts.any { it.text.contains("Darkness") })
        }
    }

    @Test fun fieldShadingIsContinuousAndNeverCrossesAnEdge() {
        val v = DotHackInfectionFrames.example(1)
        val d = DotHackInfectionFrame(v)
        val at = Field.Points.ordinal + 64
        for (word in 0 until 256) v.values[at + word] = 0x55555555
        val layer = FieldTerrain()
        val base = layer.pixels(d)
        assertTrue(base.all { it == 0x9b786537.toInt() })
        v.values[at] = v.values[at] or 3
        val hill = layer.pixels(d)
        assertTrue(hill[0] > hill[1] && hill[1] > hill[65])
        assertEquals(hill[1], hill[64])
        assertEquals(base[0], hill[63])
        assertEquals(base[0], hill[4032])
        assertTrue(hill.all { it ushr 24 == 155 })
    }

    @Test fun townZoomFollowsThePlayerWithoutLeavingTheParchment() {
        val page = DotHackInfectionGauges()
        for ((size, visible) in listOf(140 to 132, 256 to 128)) {
            assertEquals(0, page.townOrigin(0, size, visible))
            assertEquals((size - visible) / 2, page.townOrigin(500, size, visible))
            assertEquals(size - visible, page.townOrigin(999, size, visible))
            for (position in 0..999) {
                val origin = page.townOrigin(position, size, visible)
                assertTrue(origin in 0..size - visible)
                assertTrue(position * size / 999f - origin in 0f..visible.toFloat())
            }
        }
    }

    @Test fun closeMapAlignsEntranceAndLandmarksWithTheirScenery() {
        val page = DotHackInfectionGauges()
        for (col in 0..79) {
            val encodedX = ((80 - col) * 999 + 40) / 80
            val encodedY = (col * 999 + 40) / 80
            assertEquals(col, page.gateCell(encodedY))
            assertEquals((79 - col) * 4, page.closeColumn(80 - page.gateCell(encodedX)))
        }
        // Aqua Field, viewport origin (80, 75). Entrance, spring and portal.
        assertEquals(120, page.closeColumn(80 - page.gateCell(637)) - 80)
        assertEquals(85, page.gateCell(500) * 4 - 75)
        assertEquals(32, page.closeColumn(51) - 80)
        assertEquals(48, page.closeColumn(47) - 80)
    }

    @Test fun fieldSpritesStayInsideTheTerrainSheet() {
        val page = DotHackInfectionGauges()
        assertEquals(18, page.scenerySize(0, 132, 0))
        assertEquals(12, page.scenerySize(1, 240, 12))
        assertEquals(12, page.scenerySize(10, 132, 0))
        assertEquals(18, page.scenerySize(10, 168, 12))
        assertEquals(0, page.scenerySize(4, 114, 12))
        for (terrain in -1..11) for (u in 0..255) for (v in 0..255) {
            val size = page.scenerySize(terrain, u, v)
            if (size == 0) continue
            assertTrue(u >= 96 && u + size <= 256)
            assertTrue(v + size <= 30)
        }
    }

    @Test fun previousFloorReturnsToLiveZoomAndNeverShowsCurrentPosition() {
        for (h in listOf(800f, 870f, 896f, 960f, 1049f)) {
            val page = DotHackInfectionGauges()
            val pen = NotingPen(h)
            val v = DotHackInfectionFrames.example(2)
            val a = v.values
            a[Field.InFight.ordinal] = 0
            a[Field.Health.ordinal] = 1
            a[Field.StuntmanNeeded.ordinal] = 1
            a[Field.Points.ordinal + 64] = (1 shl 30) or (100 shl 8) or 101
            a[Field.Points.ordinal + 65] = (1 shl 30) or (50 shl 8) or 75
            fun draw() = pen.page(page, v)
            fun tap(x: Float, y: Float) {
                assertTrue(pen.tap(x, pen.at(y), false))
                draw()
            }
            draw()
            assertTrue(pen.has("B2   View B1"))
            tap(461f, 126f)
            assertTrue(pen.has("2×   −"))
            assertTrue(38f in pen.turns)
            tap(116f, 126f)
            assertTrue(pen.has("B1   Back to B2"))
            assertTrue(pen.has("Explored"))
            assertFalse(38f in pen.turns)
            tap(1030f, 735f)
            tap(1030f, 735f)
            assertTrue(pen.has("Explored"))
            tap(350f, 340f)
            assertTrue(pen.has("2×   −"))
            assertTrue(38f in pen.turns)
            tap(116f, 126f)
            a[Field.StuntmanNeeded.ordinal] = 256 // a malformed tail must never be indexed
            draw()
            assertFalse(pen.has("Explored"))
            assertTrue(38f in pen.turns)
            a[Field.StuntmanNeeded.ordinal] = 1
            draw()
            tap(116f, 126f)
            a[Field.Points.ordinal + 42] = 0
            draw()
            assertFalse(pen.has("Explored"))
            assertTrue(pen.has("Fit   +"))
        }
    }

    @Test fun battleCanChangeViewsWithoutLosingPreFightSheetOrZoom() {
        val page = DotHackInfectionGauges()
        val pen = NotingPen(960f)
        val v = DotHackInfectionFrames.example(2)
        fun draw() = pen.page(page, v)
        fun tap(x: Float, y: Float) {
            assertTrue(pen.tap(x, pen.at(y), false))
            draw()
        }
        v.values[Field.InFight.ordinal] = 0
        draw()
        tap(310f, 370f)
        tap(1040f, 360f)
        tap(310f, 552f)
        assertTrue(pen.has("EQUIPMENT"))
        tap(1040f, 550f)
        assertTrue(pen.has("EQUIPMENT"))
        tap(1040f, 360f)
        assertTrue(pen.has("EQUIPMENT"))
        v.values[Field.InFight.ordinal] = 1
        draw()
        assertTrue(pen.has("EQUIPPED"))
        tap(1040f, 735f)
        tap(310f, 370f)
        assertTrue(pen.has("Fit   +"))
        v.values[Field.InFight.ordinal] = 0
        draw()
        assertTrue(pen.has("EQUIPMENT"))
        tap(1040f, 735f)
        assertTrue(pen.has("2×   −"))
        tap(1040f, 360f)
        v.values[Field.InFight.ordinal] = 1
        draw()
        v.values[Field.Points.ordinal + 19] = 0
        v.values[Field.InFight.ordinal] = 0
        draw()
        assertFalse(pen.has("STATUS"))
        assertTrue(pen.has("2×   −"))
    }

    @Test fun targetReplacesNoPartyMemberAndClearsOnLoss() {
        val page = DotHackInfectionGauges()
        val pen = NotingPen(800f)
        val v = DotHackInfectionFrames.example(2)
        val a = v.values
        a[Field.Members.ordinal] = 50
        a[Field.Foes.ordinal] = 50
        a[Field.Ailments.ordinal] = 0x6c626f47
        a[Field.Chain.ordinal] = 0x6e69
        fun draw() = pen.page(page, v)
        draw()
        assertTrue(pen.has("Goblin"))
        assertTrue(pen.has("HP  50 / 50"))
        assertTrue(pen.has("Mistral"))
        a[Field.Members.ordinal] = 12
        draw()
        assertTrue(pen.has("HP  12 / 50"))
        a[Field.Foes.ordinal] = 10000
        draw()
        assertFalse(pen.has("Goblin"))
        a[Field.Foes.ordinal] = 50
        a[Field.InFight.ordinal] = 0
        draw()
        assertFalse(pen.has("Goblin"))
        assertTrue(pen.has("VIRUS CORES"))
    }

    @Test fun skillDetailsTrackSpAndCloseWhenEquipmentChanges() {
        val page = DotHackInfectionGauges()
        val pen = NotingPen(896f)
        val v = DotHackInfectionFrames.example(1)
        val a = v.values
        val p = Field.Points.ordinal
        fun draw() = pen.page(page, v)
        fun tap(x: Float, y: Float) {
            assertTrue(pen.tap(x, y, false))
            draw()
        }
        val y = pen.at(367f) - 278
        draw()
        tap(1030f, pen.at(735f))
        tap(305f, y + 397)
        assertTrue(pen.has("Ap Do"))
        tap(185f, y + 302)
        assertTrue(pen.has("SP after use   34"))
        a[p + 11] = 2
        draw()
        assertTrue(pen.has("Need 13 more SP"))
        assertFalse(pen.tap(305f, y + 504, false))
        a[p + 11] = 15
        draw()
        assertTrue(pen.has("SP after use   0"))
        a[p + 325 + 5 * 6] = 15 or (178 shl 10)
        draw()
        assertTrue(pen.has("Tap a skill for details"))
        tap(1040f, pen.at(360f))
        assertTrue(pen.has("Back to skills"))
        tap(1030f, pen.at(735f))
        assertTrue(pen.has("Ap Do"))
        a[p + 48] = 0
        draw()
        assertTrue(pen.has("No skill data"))
        assertFalse(pen.tap(185f, y + 302, false))
        assertFalse(pen.tap(305f, y + 397, false))
    }

    @Test fun longHelpSkipsTheSceneWordAndFallsBackWhenInvalid() {
        val v = DotHackInfectionFrames.example(1)
        val d = DotHackInfectionFrame(v)
        val page = DotHackInfectionGauges()
        val data = v.values
        data[Field.Scene.ordinal] = 123456
        val parts = listOf("A".repeat(80), "B".repeat(70), "", "C".repeat(85), "More text across the gap", "D")
        val bytes = parts.map { it.length } + parts.joinToString("").map { it.code }
        bytes.forEachIndexed { i, value ->
            val word = when {
                i >= 252 -> Field.Points.ordinal + 320 + 6 * 6 + (i - 252) / 4
                i >= 108 -> Field.Miles.ordinal + (i - 108) / 4
                else -> Field.Vehicle.ordinal + i / 4
            }
            data[word] = data[word] or (value shl (8 * (i % 4)))
        }
        parts.forEachIndexed { i, text -> assertEquals(text, page.helpText(d, i)) }
        assertEquals(123456, data[Field.Scene.ordinal])
        data[Field.Vehicle.ordinal] = 0xff
        assertEquals("", page.helpText(d, 0))
        assertEquals("", page.helpText(d, 6))
    }

    @Test fun partyMovesAutomaticallyAndKitesPortraitOpensHisStatus() {
        for (height in listOf(800f, 896f, 960f, 1049f)) {
            val page = DotHackInfectionGauges()
            val pen = NotingPen(height)
            val v = DotHackInfectionFrames.example(2)
            fun draw() = pen.page(page, v)
            fun tap(x: Float, y: Float) {
                assertTrue(pen.tap(x, pen.at(y), false))
                draw()
            }
            draw()
            assertEquals(setOf(Item.Party), page.draws(pen.pictures))
            assertFalse(pen.tap(740f, pen.at(170f), true))
            tap(740f, 170f)
            assertTrue(pen.has("STATUS"))
            assertTrue(pen.has("Kite"))
            tap(740f, 170f)
            assertEquals(setOf(Item.Party), page.draws(pen.pictures))
            assertTrue(pen.has("Repth"))
            tap(1030f, 735f)
            tap(300f, 350f)
            assertTrue(pen.has("2×   −"))
            tap(1030f, 735f)
            assertTrue(pen.has("Repth"))
            assertTrue(pen.tap(290f, pen.at(367f) - 278f + 397f, false))
            draw()
            assertTrue(pen.has("Ap Do"))
            assertFalse(pen.has("Repth"))
            tap(1030f, 735f)
            assertTrue(pen.has("2×   −"))
            assertEquals(setOf(Item.Party), page.draws(pen.pictures))
            tap(740f, 170f)
            assertTrue(pen.has("STATUS"))
            page.reset()
            draw()
            assertEquals(setOf(Item.Party), page.draws(pen.pictures))
            assertTrue(pen.has("Repth"))
            tap(1030f, 735f)
            assertTrue(pen.has("Fit   +"))
        }
    }

    @Test fun partyGearClosesOnSlotChangeAndBattleRespectsMapChoice() {
        for (h in listOf(800f, 896f, 960f, 1049f)) {
            val page = DotHackInfectionGauges()
            val pen = NotingPen(h)
            val v = DotHackInfectionFrames.example(2)
            v.values[Field.InFight.ordinal] = 0
            fun draw() = pen.page(page, v)
            fun tap(x: Float, y: Float) {
                assertTrue(pen.tap(x, y, false))
                draw()
            }
            draw()
            tap(300f, pen.at(350f))
            assertTrue(pen.has("2×   −"))
            tap(1120f, pen.at(346f))
            assertTrue(pen.has("STATUS"))
            assertTrue(pen.has("Poison"))
            tap(334f, pen.at(367f) + 215f)
            assertTrue(pen.has("EQUIPMENT"))
            assertTrue(pen.has("Weapon"))
            v.values[Field.Points.ordinal + 19] = 0
            draw()
            assertFalse(pen.has("EQUIPMENT"))
            assertTrue(pen.has("2×   −"))
            v.values[Field.InFight.ordinal] = 1
            draw()
            assertTrue(pen.has("EQUIPPED"))
            tap(1030f, pen.at(735f))
            draw()
            assertTrue(pen.has("2×   −"))
            v.values[Field.InFight.ordinal] = 0
            draw()
            assertTrue(pen.has("2×   −"))
            v.values[Field.Points.ordinal + 42] = 2
            draw()
            assertTrue(pen.has("Fit   +"))
        }
    }
}
