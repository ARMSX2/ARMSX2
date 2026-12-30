// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Shader
import com.armsx2.i18n.I18n
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/** Spider-Man 2: the city with the game's markers, and the game's own gauge with health, reflexes and the wound up jump. */
internal class SpiderMan2Gauges : GameGauges() {
    override val mapColumns: Int get() = 8

    private var zoom = 1
    private val turn = MapTurn()

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        turn.sample(v)
        return false
    }

    /** Cuts the parts out of the sheet the game has them on. */
    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> {
        val sheet = textures["gauge"] ?: return textures
        val pixels = IntArray(sheet.width * sheet.height)
        sheet.getPixels(pixels, 0, sheet.width, 0, 0, sheet.width, sheet.height)
        return textures + Part.entries.associate { it.name to Bitmap.createBitmap(it.cut(pixels, sheet.width), it.w, it.h, Bitmap.Config.ARGB_8888) }
    }

    /** The game keeps its small map until the city is on the panel. */
    override fun draws(pictures: Pictures): Set<Item> =
        setOf(Item.Health, Item.Energy) + if (pictures.hasStreets) setOf(Item.Map) else emptySet()

    override val bar = BarColours(NIGHT, Pen.INK, FRAME)

    private val night = Paint().apply {
        shader = LinearGradient(140f, 0f, 980f, GamePanelFit.HEIGHT, NIGHT, Pen.BLACK, Shader.TileMode.CLAMP)
    }

    override fun Pen.ground() = canvas.drawPaint(night)

    override fun Pen.draw(v: GamePanelFrame) {
        // Where the game has no map, the gauge has the page for itself.
        if (SpiderMan2Frame(v).indoors != 0) return gauge(v, 640f, 400f, pick(6.6f, 8.6f))
        enlarged(pick(1f, 1.17f), CX, CY, pick(CX, 390f), pick(CY, 262f)) { map(v) }
        onTap(left, top, pick(706f, 780f) - left, pick(bottom, 700f) - top) { zoom = (zoom + 1) % METRES.size }
        gauge(v, pick(978f, 1012f), pick(CY, 676f), pick(4.7f, 4.3f))
    }

    // ---- The gauge ---------------------------------------------------------------------------------

    /** The game's gauge around a point, with [k] units to one of the pixels it has in the game's own picture. */
    private fun Pen.gauge(v: GamePanelFrame, x: Float, y: Float, k: Float) {
        val panel = SpiderMan2Frame(v)
        // The left upper corner of the frame, and the middle that the levels turn around.
        val x0 = x - Part.Frame.w * k / 2
        val y0 = y - Part.Frame.h * k / 2
        val cx = x0 + HUB_X * k
        val cy = y0 + HUB_Y * k
        disc(x0 + 60.5f * k, cy, 48f * k, GLASS)
        level(Part.Life, x0 + 15 * k, y0 + 7 * k, cx, cy, k, 180f, 180f * panel.health / 1000, RED)
        level(Part.Reflexes, x0 + 15 * k, y0 + 53.5f * k, cx, cy, k, 180f, -180f * panel.slowMotion / 1000, BLUE)
        level(Part.Jump, x0 + 3 * k, y0 + 14 * k, cx, cy, k, 180f - JUMP, 2 * JUMP * panel.charging / 1000, YELLOW)
        if (!picture(Part.Frame.name, x0, y0, Part.Frame.w * k, Part.Frame.h * k)) {
            disc(cx, cy, 30f * k, STEEL)
            disc(cx, cy, 27f * k, Pen.BLACK)
            ring(x0 + 60.5f * k, cy, 50f * k, STEEL, 5f * k)
        }
        if (!picture(Part.Spider.name, cx - 26 * k, cy - 26 * k, 52 * k, 52 * k)) disc(cx, cy, 24f * k, RED)
    }

    /** The part of a level that is full: [turn] degrees from [from] on, clockwise from the right. */
    private fun Pen.level(part: Part, x: Float, y: Float, cx: Float, cy: Float, k: Float, from: Float, turn: Float, color: Int) {
        if (turn == 0f) return
        canvas.save()
        path.rewind()
        path.moveTo(cx, cy)
        val steps = max(1, (abs(turn) / 6).toInt())
        for (i in 0..steps) {
            val a = ((from + turn * i / steps) * PI / 180).toFloat()
            path.lineTo(cx + cos(a) * 90 * k, cy + sin(a) * 90 * k)
        }
        path.close()
        canvas.clipPath(path)
        if (!picture(part.name, x, y, part.w * k, part.h * k)) {
            if (part == Part.Jump) ring(cx, cy, 53f * k, color, 7f * k) else ring(cx + 9 * k, cy, 37f * k, color, 18f * k)
        }
        canvas.restore()
    }

    private fun Pen.ring(x: Float, y: Float, radius: Float, color: Int, width: Float) {
        path.rewind()
        path.addCircle(x, y, radius, Path.Direction.CW)
        stroke(color, width)
        canvas.drawPath(path, paint)
    }

    // ---- The city ----------------------------------------------------------------------------------

    private fun Pen.map(v: GamePanelFrame) {
        val panel = SpiderMan2Frame(v)
        // Metres from the middle to the rim, and units of the drawing to a decimetre.
        val radius = METRES[zoom]
        val k = 28.9f / radius
        val view = MapView(CX, CY, panel.east.toFloat(), panel.north.toFloat(), k, turn.degrees)
        disc(CX, CY, RIM + 15, Pen.BLACK)
        disc(CX, CY, RIM + 11, FRAME)
        disc(CX, CY, RIM, Pen.BLACK)
        // Only the city turns, as on the game's small map. What lies on it goes to its new place and stays upright.
        streets(view, RIM, DECIMETRES_TO_PIXEL)
        north(view.further(NORTH), RIM + 5, 30f, ink = FRAME)

        player(panel.facing + view.turn)
        // The first markers go on top.
        for (i in min(panel.nearby, MARKERS) - 1 downTo 0) {
            val marker = Marker(v, i)
            val dx = view.right(marker.east, marker.north)
            val dy = view.below(marker.east, marker.north)
            // Most of those beyond the rim wait on it, in their direction.
            val scale = min(1f, (RIM - 12) / max(1f, hypot(dx, dy)))
            if (marker.near && scale < 1) continue
            disc(CX + dx * scale, CY + dy * scale, 14f, Pen.BLACK)
            disc(CX + dx * scale, CY + dy * scale, 10.5f, marker.color)
        }

        val row = pick(752f, 720f)
        val scale = pick(500f, 440f)
        label(I18n.get("secondScreen.gauges.tapZoom"), 58f, row, 25f, bold = true, width = scale - 75)
        line(scale, row - 10, scale + RIM / 4, row - 10, FRAME, 5f)
        line(scale, row - 18, scale, row - 2, FRAME, 4f)
        line(scale + RIM / 4, row - 18, scale + RIM / 4, row - 2, FRAME, 4f)
        label("${radius / 4} m", scale + 186, row, pick(26f, 28f), align = Pen.RIGHT, bold = true)
    }

    /** The player as the game marks him, with the game's arrow the way he looks: [facing] degrees clockwise from north. */
    private fun Pen.player(facing: Float) {
        rotated(facing, CX, CY) {
            if (!picture(Part.Arrow.name, CX - 20, CY - 46, 40f, 30f)) {
                path.rewind()
                path.moveTo(CX, CY - 46)
                path.lineTo(CX - 17, CY - 18)
                path.lineTo(CX + 17, CY - 18)
                path.close()
                fill(Pen.INK)
                canvas.drawPath(path, paint)
            }
        }
        if (!picture(Part.Hero.name, CX - 18, CY - 18, 36f, 36f)) {
            disc(CX, CY, 17f, Pen.BLACK)
            disc(CX, CY, 14f, RED)
            disc(CX, CY, 5f, Pen.INK)
        }
    }

    /** A part of the game's picture: its place there and its size. The game tints what is white there with a [tint]. */
    internal enum class Part(val x: Int, val y: Int, val w: Int, val h: Int, val tint: Int = 0) {
        Arrow(18, 0, 24, 18), Reflexes(24, 97, 92, 45, BLUE), Jump(208, 75, 23, 78), Spider(126, 102, 52, 52), Hero(188, 114, 12, 12),
        Frame(2, 148, 113, 106), Life(160, 210, 92, 45);

        /** Its pixels out of those of the sheet. */
        fun cut(sheet: IntArray, width: Int): IntArray = IntArray(w * h) { i ->
            val pixel = sheet[(y + i / w) * width + x + i % w]
            if (tint != 0) tinted(pixel) else pixel
        }

        private fun tinted(pixel: Int): Int {
            fun part(shift: Int) = (pixel ushr shift and 255) * (tint ushr shift and 255) / 255 shl shift
            return pixel and (255 shl 24) or part(16) or part(8) or part(0)
        }
    }

    internal companion object {
        const val RED = 0xffb03034.toInt()
        const val BLUE = 0xff1e36a0.toInt()
        const val YELLOW = 0xffd2b83c.toInt()
        const val NIGHT = 0xff1b2740.toInt()
        const val STEEL = 0xff56657d.toInt()
        const val GLASS = 0x80000000.toInt()

        /** The light rim of the game's small map. */
        const val FRAME = 0xffa3b2d4.toInt()

        /** The middle of the map and its radius, before it is enlarged. */
        const val CX = 357f
        const val CY = 362f
        const val RIM = 289f

        /** Where the game's sign for the north is, in degrees from the top of the city's picture: the city lies askew on that. */
        const val NORTH = -30.2f

        /** The middle of the gauge, in the pixels of its frame, and how far the yellow level goes to either side of the left. */
        const val HUB_X = 50f
        const val HUB_Y = 52.8f
        const val JUMP = 56f

        /** How far the map reaches in metres, one after the other with a tap. */
        val METRES = intArrayOf(40, 120, 360)

        const val DECIMETRES_TO_PIXEL = 22.5f
        const val MARKERS = MarkerFrame.COUNT
    }
}
