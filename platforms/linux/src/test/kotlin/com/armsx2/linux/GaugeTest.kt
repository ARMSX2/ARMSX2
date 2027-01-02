// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.graphics.Bitmap
import com.armsx2.gamepanel.*
import java.io.File
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

class GaugeTest {
    private fun radarClip() {
        val gauges = object : GameGauges() {
            override val bar = GranTurismoGauges().bar
            override fun Pen.ground() = box(0f, 0f, 1280f, 800f, 0xff000000.toInt(), 0f)
            override fun Pen.draw(v: GamePanelFrame) {
                streets(MapView(200f, 200f, 0f, 0f, 1f, 0f), 100f, 100f, false)
                picture("map", 450f, 100f, 200f, 200f, 0xff00ff00.toInt())
                streets(MapView(900f, 200f, 0f, 0f, 1f, 0f), 100f, 100f)
                val history = History()
                repeat(120) { history.add(50, (it + 1) * 250L) }
                curve(history, 100f, 500f, 200f, 100f, 0, 100, -1)
            }
        }
        val bitmap = Bitmap.createBitmap(1280, 800, Bitmap.Config.ARGB_8888)
        val tile = Bitmap.createBitmap(intArrayOf(-1, 0xffff0000.toInt()), 2, 1, Bitmap.Config.ARGB_8888)
        org.jetbrains.skia.Canvas(bitmap.skia).use {
            PanelDrawing().draw(it, 1280, 800, gauges, GamePanelFrame(), Pictures(mapOf("map" to tile)))
        }
        tile.recycle()
        assertEquals(-1, bitmap.getPixel(200, 550), "painted path")
        assertEquals(0xff000000.toInt(), bitmap.getPixel(130, 115), "outside circular clip")
        assertEquals(0xff00ff00.toInt(), bitmap.getPixel(550, 200), "icon tint")
        assertEquals(-1, bitmap.getPixel(835, 200), "west tile")
        assertEquals(0xffff0000.toInt(), bitmap.getPixel(965, 200), "east tile")
        bitmap.recycle()
    }

    private fun dashboardsWithoutArtwork() {
        val bitmap = Bitmap.createBitmap(640, 400, Bitmap.Config.ARGB_8888)
        val panel = PanelDrawing()
        val pixels = IntArray(bitmap.width * bitmap.height)
        for (game in PanelGame.entries) {
            val gauges = game.gauges?.invoke() ?: continue
            assertTrue(PanelOutput.selected(gauges, GamePanelPage.Gauges) === gauges, "$game excluded")
            val frame = GamePanelFrame()
            // Some readings use a capacity or a scale as a divisor.
            frame.values.fill(1)
            frame.values[Field.Id.ordinal] = game.ordinal
            if (gauges is DevilMayCryGauges) frame.values[Field.Points.ordinal] = 1 shl 16 // equipped arm
            gauges.sample(frame, 1000L)
            // Allow pages that wait for game pictures to switch to their fallback.
            gauges.sample(frame, 6000L)
            val pictures = Pictures(emptyMap())
            org.jetbrains.skia.Canvas(bitmap.skia).use {
                it.clear(0)
                panel.draw(it, bitmap.width, bitmap.height, gauges, frame, pictures)
            }
            bitmap.getPixels(pixels, 0, bitmap.width, 0, 0, bitmap.width, bitmap.height)
            assertTrue(pixels.any { it != 0 }, "$game did not paint")
            if (gauges.draws(pictures).isNotEmpty())
                assertTrue(pixels.any { it != pixels[0] }, "$game hid instruments with a blank page")
        }
        bitmap.recycle()
    }

    @Test fun raceDashboard() {
        val host = FakeHost(Files.createTempDirectory("armsx2-panel").toFile())
        host.settle()
        try {
            host.onUi {
                dashboardsWithoutArtwork()
                radarClip()
                val gauges = GranTurismoGauges()
                val frame = GamePanelFrame()
                with(frame.values) {
                    this[Field.Speed.ordinal] = 147
                    this[Field.Gear.ordinal] = 4
                    this[Field.Revs.ordinal] = 5100
                    this[Field.RedLine.ordinal] = 7000
                    this[Field.Throttle.ordinal] = 75
                    this[Field.Nearby.ordinal] = 1
                    this[Field.Shown.ordinal] = RaceText.RANK or RaceText.LAP
                    this[Field.Rank.ordinal] = 2
                    this[Field.Cars.ordinal] = 6
                    this[Field.Lap.ordinal] = 3
                    this[Field.Laps.ordinal] = 8
                }
                val bitmap = Bitmap.createBitmap(1280, 800, Bitmap.Config.ARGB_8888)
                val panel = PanelDrawing()
                assertTrue(gauges.draws(Pictures(emptyMap())).isEmpty())
                val outline = IntArray(180 * 180) {
                    val x = it % 180 - 90
                    val y = it / 180 - 90
                    if (x * x + 2 * y * y in 4300..4900) -1 else 0
                }
                val track = Bitmap.createBitmap(outline, 180, 180, Bitmap.Config.ARGB_8888)
                val pictures = Pictures(gauges.pictures(mapOf("outline" to track)))
                fun draw(output: Bitmap) = org.jetbrains.skia.Canvas(output.skia).use {
                    panel.draw(it, output.width, output.height, gauges, frame, pictures)
                }
                draw(bitmap)
                assertEquals(gauges.bar.ground, bitmap.getPixel(1, 1), "background")
                val pixels = IntArray(1280 * 800)
                bitmap.getPixels(pixels, 0, 1280, 0, 0, 1280, 800)
                fun count(x: IntRange, y: IntRange, color: Int) =
                    y.sumOf { row -> x.count { pixels[row * 1280 + it] == color } }
                assertTrue(count(0..720, 0..610, -1) > 3000, "track outline")
                assertTrue(count(720..1100, 0..200, Pen.INK) > 4000, "speed digits")
                assertTrue(count(740..1244, 630..720, 0xff63d984.toInt()) > 500, "throttle")
                assertTrue(Item.Speed in gauges.draws(pictures))
                assertTrue(panel.tap(1000f, 200f, false))
                assertEquals(setOf(Item.Map), gauges.draws(pictures))
                File(System.getProperty("test.pictures")).apply { mkdirs() }.resolve("gauges.png").outputStream().use {
                    bitmap.compress(Bitmap.CompressFormat.PNG, 100, it)
                }
                frame.values[Field.Miles.ordinal] = 1
                frame.values[Field.Speed.ordinal] = 91
                frame.values[Field.Throttle.ordinal] = 0
                draw(bitmap)
                val before = pixels.copyOf()
                bitmap.getPixels(pixels, 0, 1280, 0, 0, 1280, 800)
                assertEquals(0, count(740..1244, 630..720, 0xff63d984.toInt()))
                assertTrue((0..200).sumOf { row ->
                    (740..1096).count { x -> pixels[row * 1280 + x] != before[row * 1280 + x] }
                } > 4000, "speed changed")
                assertTrue((40..74).any { row ->
                    (1130..1244).any { x -> pixels[row * 1280 + x] != before[row * 1280 + x] }
                }, "units changed")
                draw(Bitmap.createBitmap(640, 480, Bitmap.Config.ARGB_8888))
                assertTrue(panel.tap(500f, 100f, false))
                assertTrue(Item.Speed in gauges.draws(pictures))
            }
        } finally {
            host.exit()
        }
    }
}
