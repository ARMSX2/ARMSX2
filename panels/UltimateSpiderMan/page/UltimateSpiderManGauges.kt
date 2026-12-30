// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader
import com.armsx2.i18n.I18n
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min

/** Ultimate Spider-Man: the city with the game's markers, and everybody who has a gauge, with the game's portraits. */
internal class UltimateSpiderManGauges : GameGauges() {
    override val mapColumns: Int get() = 4

    private var zoom = 1
    private val turn = MapTurn()

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        turn.sample(v)
        return false
    }

    /** The game keeps its gauges until the portraits are here, and its small map until the city is. */
    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        if (PORTRAITS.all { it in pictures }) addAll(listOf(Item.Health, Item.Foe, Item.Party))
        if (pictures.hasStreets) add(Item.Map)
    }

    override val bar = BarColours(NIGHT, Pen.INK, YELLOW)

    private val night = Paint().apply {
        shader = LinearGradient(140f, 0f, 980f, GamePanelFit.HEIGHT, NIGHT, Pen.BLACK, Shader.TileMode.CLAMP)
    }

    override fun Pen.ground() = canvas.drawPaint(night)

    /** One gauge: whose it is, its health in thousandths, and whether it runs out by itself. Foes look the other way. */
    private class Person(val face: Int, val health: Int, val weak: Boolean = false, val foe: Boolean = false)

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = UltimateSpiderManFrame(v)
        val people = buildList {
            add(Person(panel.face, panel.health, weak = panel.weak != 0))
            if (panel.partnerCapacity > 0) add(Person(panel.partner, panel.partnerHealth))
            if (panel.foeCapacity > 0) add(Person(panel.foe, panel.foeHealth, foe = true))
        }
        if (panel.indoors != 0) {
            // Without a map they have the page for themselves, next to each other.
            val each = 1180f / people.size
            val size = min(each * 0.6f, 400f)
            people.forEachIndexed { i, person -> person(person, 50 + each * (i + 0.5f), 400 + size * 0.42f, size, min(each - 60, 620f)) }
            return
        }
        enlarged(pick(1f, 1.12f), CX, CY, pick(CX, 398f), pick(CY, 392f)) { map(v) }
        onTap(left, top, pick(690f, 780f) - left, bottom - top) { zoom = (zoom + 1) % METRES.size }
        val above = pick(40f, -66f)
        val each = (pick(760f, 890f) - above) / people.size
        val size = min(each - 90, pick(360f, 330f))
        people.forEachIndexed { i, person ->
            person(person, pick(966f, 1006f), above + each * (i + 0.5f) + size * 0.42f, size, pick(470f, 420f))
        }
    }

    // ---- The gauges --------------------------------------------------------------------------------

    /** Somebody's portrait, [size] high, that stands on a bar of the game's form with its middle at [x] and [y]. */
    private fun Pen.person(person: Person, x: Float, y: Float, size: Float, width: Float) {
        val name = PORTRAITS.getOrNull(person.face - 1)
        val high = max(40f, size * 0.17f)
        if (name != null) {
            // Some portraits are as high as the others and twice as wide.
            val wide = min(size * (pictures.widthOf(name) ?: 64) / 64, width * 1.15f)
            val tall = wide * 64 / (pictures.widthOf(name) ?: 64)
            canvas.save()
            if (person.foe) canvas.scale(-1f, 1f, x, y)
            picture(name, x - wide / 2, y - high / 2 + 8 - tall, wide, tall)
            canvas.restore()
        }
        val from = x - width / 2
        val top = y - high / 2
        box(from - 13, top - 13, width + 26, high + 26, Pen.BLACK, 20f)
        box(from - 9, top - 9, width + 18, high + 18, FRAME, 17f)
        box(from - 3, top - 3, width + 6, high + 6, Pen.BLACK, 11f)
        val full = width * person.health.coerceIn(0, 1000) / 1000
        if (full >= 1) {
            box(from, top, full, high, if (person.weak) SICK_LOW else HEALTH_LOW, 0f)
            box(from, top, full, high * 0.55f, if (person.weak) SICK else HEALTH, 0f)
            box(from, top + high * 0.1f, full, high * 0.08f, SHINE, 0f)
        }
        for (i in 1 until TICKS) line(from + width * i / TICKS, top, from + width * i / TICKS, top + high, Pen.BLACK, 4f)
    }

    // ---- The city ----------------------------------------------------------------------------------

    private fun Pen.map(v: GamePanelFrame) {
        val panel = UltimateSpiderManFrame(v)
        // Metres from the middle to the side, and units of the drawing to a decimetre.
        val radius = METRES[zoom]
        val k = SIDE / 10 / radius
        val view = MapView(CX, CY, panel.east.toFloat(), panel.north.toFloat(), k, turn.degrees)
        val high = pick(SIDE, 372f) // half of its height, as SIDE is of its width
        box(CX - SIDE - 17, CY - high - 17, 2 * SIDE + 34, 2 * high + 34, Pen.BLACK, 6f)
        box(CX - SIDE - 13, CY - high - 13, 2 * SIDE + 26, 2 * high + 26, FRAME, 4f)
        box(CX - SIDE, CY - high, 2 * SIDE, 2 * high, Pen.BLACK, 0f)
        canvas.save()
        canvas.clipRect(CX - SIDE, CY - high, CX + SIDE, CY + high)
        // Only the city turns, as on the game's small map. What lies on it goes to its new place and stays upright.
        streets(view, hypot(SIDE, high) + 1, DECIMETRES_TO_PIXEL)
        canvas.restore()

        // The sign for the north goes around on the frame.
        val far = min((SIDE + 4) / abs(view.sine).coerceAtLeast(.001f), (high + 4) / abs(view.cosine).coerceAtLeast(.001f))
        disc(CX + far * view.sine, CY - far * view.cosine, 33f, Pen.BLACK)
        north(view, far, 28f, 42f, YELLOW, Pen.BLACK)

        player(panel.facing + view.turn)
        // The first markers go on top.
        for (i in min(panel.nearby, MARKERS) - 1 downTo 0) {
            val marker = Marker(v, i)
            val dx = view.right(marker.east, marker.north)
            val dy = view.below(marker.east, marker.north)
            // One beyond the edge waits on it, in its direction.
            val scale = minOf(1f, (SIDE - 14) / max(1f, abs(dx)), (high - 14) / max(1f, abs(dy)))
            disc(CX + dx * scale, CY + dy * scale, 14f, Pen.BLACK)
            disc(CX + dx * scale, CY + dy * scale, 10.5f, marker.color)
        }

        val row = pick(752f, 814f)
        val scale = pick(500f, 440f)
        label(I18n.get("secondScreen.gauges.tapZoom"), 58f, row, 25f, bold = true, width = scale - 75)
        line(scale, row - 10, scale + SIDE / 4, row - 10, FRAME, 5f)
        line(scale, row - 18, scale, row - 2, FRAME, 4f)
        line(scale + SIDE / 4, row - 18, scale + SIDE / 4, row - 2, FRAME, 4f)
        label("${radius / 4} m", scale + 190, row, pick(26f, 29f), align = Pen.RIGHT, bold = true)
    }

    /** The player as the game marks him, with an arrow the way he looks: [facing] degrees clockwise from north. */
    private fun Pen.player(facing: Float) {
        rotated(facing, CX, CY) {
            path.rewind()
            path.moveTo(CX, CY - 40)
            path.lineTo(CX - 15, CY - 18)
            path.lineTo(CX + 15, CY - 18)
            path.close()
            fill(YELLOW)
            canvas.drawPath(path, paint)
            stroke(Pen.BLACK, 3f)
            canvas.drawPath(path, paint)
        }
        disc(CX, CY, 17f, Pen.BLACK)
        disc(CX, CY, 14f, PLAYER)
        disc(CX, CY, 6f, Pen.BLACK)
    }

    internal companion object {
        /** The game's portraits, in the order of their numbers from 1 on. */
        val PORTRAITS = listOf(
            "peter", "spiderman", "venom", "beetle", "carnage", "wolverine", "rhino", "sable", "goblin", "shocker", "electro_nosuit", "electro",
        )

        const val NIGHT = 0xff33204f.toInt()
        const val YELLOW = 0xffe6d23c.toInt()
        const val PLAYER = 0xff527ab7.toInt()

        /** The game's bars go from one colour to a darker one. */
        const val HEALTH = 0xff7ec83e.toInt()
        const val HEALTH_LOW = 0xff3f8a2c.toInt()
        const val SICK = 0xfff6e240.toInt()
        const val SICK_LOW = 0xffa8791c.toInt()
        const val SHINE = 0x50ffffff
        const val TICKS = 5

        /** The light rim of the game's gauges and of its small map. */
        const val FRAME = 0xffc4c4c4.toInt()

        /** The middle of the map and half of its side, before it is enlarged. */
        const val CX = 362f
        const val CY = 374f
        const val SIDE = 300f

        /** How far the map reaches in metres, one after the other with a tap. */
        val METRES = intArrayOf(120, 320, 960)

        const val DECIMETRES_TO_PIXEL = 31.25f
        const val MARKERS = MarkerFrame.COUNT
    }
}
