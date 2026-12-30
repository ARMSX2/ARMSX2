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
    @Test fun raceDashboard() {
        val host = FakeHost(Files.createTempDirectory("armsx2-panel").toFile())
        host.settle()
        try {
            host.onUi {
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
