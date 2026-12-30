// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Path
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import java.util.Locale
import kotlin.math.abs
import kotlin.random.Random

/** Ace Combat 5: the radar or the map, heading, speed, height, time, the wingmen's orders, the weapons and the damage. */
internal class AceCombatGauges : GameGauges() {
    override val bar = BarColours(SCREEN, PALE, GREEN)

    override fun draws(pictures: Pictures): Set<Item> = setOf(
        Item.Map, Item.Speed, Item.Altitude, Item.Compass, Item.Clock, Item.Score, Item.Goal, Item.Weapon, Item.Ammunition, Item.Health,
        Item.Party,
    )

    override fun Pen.ground() {
        canvas.drawColor(SCREEN)
        var y = (top / 40).toInt() * 40f - 40
        while (y < bottom) {
            line(left, y, right, y, GRID)
            y += 40
        }
        var x = (left / 40).toInt() * 40f - 40
        while (x < right) {
            line(x, top, x, bottom, GRID)
            x += 40
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = AceCombat5Frame(v)
        val sky = SkyReading(v)
        enlarged(pick(1f, 1.36f), RADAR_LEFT, 40f, pick(RADAR_LEFT, 34f), pick(40f, -100f)) {
            heading(panel.facing)
            if (panel.mapSide > 0) map(v, sky) else radar(v, sky)
            warnings(panel.warnings)
        }
        if (high) highCells(v, sky) else cells(v, sky)
        weapons(v, sky)
        plane(v, sky)
    }

    /** The values in a high page, where the radar is larger and has less room beside it. */
    private fun Pen.highCells(v: GamePanelFrame, sky: SkyReading) {
        val panel = AceCombat5Frame(v)
        val miles = panel.miles != 0
        val end = HIGH_COLUMN + HIGH_WIDTH - 16
        val second = HIGH_COLUMN + HIGH_WIDTH + 12
        val room = HIGH_WIDTH - 28
        fun value(text: String, right: Float, y: Float, size: Float, color: Int = PALE, width: Float = room) =
            label(text, right, y, size, color, RIGHT, bold = true, width = width)
        for ((x, caption) in listOf(HIGH_COLUMN to "SPEED", second to "ALT")) cell(x, -100f, HIGH_WIDTH, 156f, caption)
        value("${panel.speed}", end, 6f, 80f)
        label(if (miles) "MPH" else "KM/H", end, 42f, 28f, DIM, RIGHT)
        value("${panel.altitude}", second + HIGH_WIDTH - 16, 6f, 80f)
        label(if (miles) "FT" else "M", second + HIGH_WIDTH - 16, 42f, 28f, DIM, RIGHT)
        for ((x, caption) in listOf(HIGH_COLUMN to "TIME", second to "SCORE")) cell(x, 68f, HIGH_WIDTH, 132f, caption)
        value(clock(panel.timeLeft), end, 180f, 76f, if (panel.timeLeft < 1000) RED else PALE)
        value("${panel.score}", second + HIGH_WIDTH - 16, 180f, 76f)
        val arcade = panel.arcade != 0
        cell(HIGH_COLUMN, 212f, 2 * HIGH_WIDTH + 12, 112f, if (arcade) "TARGET" else "WINGMEN")
        value(if (arcade) "${panel.downed} / ${panel.targets}" else sky.order.label.ifEmpty { "-" }, second + HIGH_WIDTH - 16, 306f, 60f, width = 300f)
        if (!arcade && sky.specialWeapons) tag("SP.WPN", HIGH_COLUMN + 16, 262f, 130f, GREEN)
    }

    private fun Pen.cells(v: GamePanelFrame, sky: SkyReading) {
        val panel = AceCombat5Frame(v)
        val miles = panel.miles != 0
        cell(COLUMN, 40f, 200f, 140f, "SPEED")
        label("${panel.speed}", COLUMN + 184, 132f, 60f, PALE, RIGHT, bold = true, width = 168f)
        label(if (miles) "MPH" else "KM/H", COLUMN + 184, 165f, 24f, DIM, RIGHT)
        cell(COLUMN + 220, 40f, 200f, 140f, "ALT")
        label("${panel.altitude}", COLUMN + 404, 132f, 60f, PALE, RIGHT, bold = true, width = 168f)
        label(if (miles) "FT" else "M", COLUMN + 404, 165f, 24f, DIM, RIGHT)
        cell(COLUMN + 440, 40f, 200f, 140f, "TIME")
        val time = panel.timeLeft
        // As the game does in its arcade mode.
        label(clock(time), COLUMN + 624, 132f, 60f, if (time < 1000) RED else PALE, RIGHT, bold = true, width = 168f)

        cell(COLUMN, 200f, 310f, 120f, "SCORE")
        label("${panel.score}", COLUMN + 294, 298f, 56f, PALE, RIGHT, bold = true, width = 278f)
        if (panel.arcade != 0) {
            cell(COLUMN + 330, 200f, 310f, 120f, "TARGET")
            label("${panel.downed} / ${panel.targets}", COLUMN + 624, 298f, 56f, PALE, RIGHT, bold = true, width = 278f)
        } else {
            cell(COLUMN + 330, 200f, 310f, 120f, "WINGMEN")
            val order = sky.order.label.ifEmpty { "-" }
            label(order, COLUMN + 624, 298f, 44f, PALE, RIGHT, bold = true, width = 278f)
            if (sky.specialWeapons) tag("SP.WPN", COLUMN + 520, 212f, 104f, GREEN)
        }
    }

    /** The game's compass: the direction the plane flies in, with 45 degrees to each side. */
    private fun Pen.heading(degrees: Int) {
        within(40f, 70f) {
            val step = RADAR_WIDTH / 100
            for (mark in (degrees - 55) / 5 * 5..degrees + 55 step 5) {
                val x = CENTRE_X + (mark - degrees) * step
                val round = (mark % 360 + 360) % 360
                if (round % 45 == 0) label(POINTS[round / 45], x, 70f, 30f, GREEN, CENTER, bold = true)
                else line(x, if (round % 10 == 0) 52f else 60f, x, 70f, DIM)
            }
        }
        box(CENTRE_X - 44, 76f, 88f, 36f, SCREEN, 4f)
        frame(CENTRE_X - 44, 76f, 88f, 36f, GREEN)
        label("%03d".format(Locale.ROOT, degrees), CENTRE_X, 105f, 30f, PALE, CENTER, bold = true)
    }

    private fun Pen.radar(v: GamePanelFrame, sky: SkyReading) {
        val panel = AceCombat5Frame(v)
        within(RADAR_TOP, RADAR_HEIGHT) {
            canvas.save()
            canvas.rotate(-panel.facing.toFloat(), CENTRE_X, CENTRE_Y)
            val k = SkyReading.REACH * PIXEL / panel.reach.coerceAtLeast(1)
            pictures.streets(canvas, CENTRE_X, CENTRE_Y, 1000f, panel.east, panel.north, k, MAP_PIXEL)
            canvas.restore()
            box(RADAR_LEFT, RADAR_TOP, RADAR_WIDTH, RADAR_HEIGHT, 0xa0020a05.toInt(), 0f)

            // The lines of the game's radar. What lies between the slanting ones is ahead of him.
            line(CENTRE_X, CENTRE_Y, CENTRE_X - 260, CENTRE_Y - 400, EDGE)
            line(CENTRE_X, CENTRE_Y, CENTRE_X + 260, CENTRE_Y - 400, EDGE)
            line(RADAR_LEFT, CENTRE_Y, RADAR_LEFT + RADAR_WIDTH, CENTRE_Y, EDGE)
            line(CENTRE_X, RADAR_TOP, CENTRE_X, RADAR_TOP + RADAR_HEIGHT, EDGE)
            for (part in 1..2) ring(CENTRE_X, CENTRE_Y, SkyReading.REACH * PIXEL * part / 2, EDGE)

            canvas.save()
            canvas.rotate(-panel.facing.toFloat(), CENTRE_X, CENTRE_Y)
            border(sky, CENTRE_X, CENTRE_Y, PIXEL)
            canvas.restore()
            for (ring in sky.rings) {
                val x = CENTRE_X + ring.right * 10 * PIXEL
                val y = CENTRE_Y - ring.up * 10 * PIXEL
                canvas.save()
                canvas.scale(SkyReading.SQUEEZED, 1f, CENTRE_X, y)
                disc(x, y, ring.radius * 10 * PIXEL, RINGS)
                ring(x, y, ring.radius * 10 * PIXEL, GREEN)
                canvas.restore()
            }
            arrow(CENTRE_X, CENTRE_Y, 0f, 26f, PALE)
            for (mark in sky.marks) mark(mark, CENTRE_X + mark.right * PIXEL, CENTRE_Y - mark.up * PIXEL)
            if (panel.jammed != 0) noise(panel.timeLeft)
        }
        frame(RADAR_LEFT, RADAR_TOP, RADAR_WIDTH, RADAR_HEIGHT, GREEN)
    }

    /** The map stands in the lower part of the radar's place, as it is a square. */
    private fun Pen.map(v: GamePanelFrame, sky: SkyReading) {
        val panel = AceCombat5Frame(v)
        val top = RADAR_TOP + RADAR_HEIGHT - RADAR_WIDTH
        val centre = top + RADAR_WIDTH / 2
        label("AREA MAP", RADAR_LEFT, top - 24, 40f, GREEN, bold = true)
        val tenth = RADAR_WIDTH / (2 * SkyReading.MAP)
        within(top, RADAR_WIDTH) {
            val k = RADAR_WIDTH / panel.mapSide
            if (!pictures.streets(canvas, CENTRE_X, centre, 1000f, panel.mapEast, panel.mapNorth, k, MAP_PIXEL)) {
                box(RADAR_LEFT, top, RADAR_WIDTH, RADAR_WIDTH, 0xff06301a.toInt(), 0f)
            }
            border(sky, CENTRE_X, centre, tenth)
            for (ring in sky.rings) disc(CENTRE_X + ring.right * 10 * tenth, centre - ring.up * 10 * tenth, ring.radius * 10 * tenth, RINGS)
            for (mark in sky.marks) mark(mark, CENTRE_X + mark.right * tenth, centre - mark.up * tenth)
            arrow(CENTRE_X + (panel.east - panel.mapEast) * k, centre - (panel.north - panel.mapNorth) * k,
                panel.facing.toFloat(), 22f, PALE)
            if (panel.jammed != 0) noise(panel.timeLeft)
        }
        frame(RADAR_LEFT, top, RADAR_WIDTH, RADAR_WIDTH, GREEN)
    }

    /** Draws only in this part of the left column. */
    private inline fun Pen.within(top: Float, height: Float, draw: () -> Unit) {
        canvas.save()
        path.rewind()
        path.moveTo(RADAR_LEFT, top)
        path.lineTo(RADAR_LEFT + RADAR_WIDTH, top)
        path.lineTo(RADAR_LEFT + RADAR_WIDTH, top + height)
        path.lineTo(RADAR_LEFT, top + height)
        path.close()
        canvas.clipPath(path)
        draw()
        canvas.restore()
    }

    /** The mission's area, with everything outside it in green as in the game. */
    private fun Pen.border(sky: SkyReading, x: Float, y: Float, k: Float) {
        val far = 1500f // more than there is to see
        val (west, east, south, north) = sky.border.map { (it * k).coerceIn(-far, far) }
        box(x - far, y - far, far + west, 2 * far, OUTSIDE, 0f)
        box(x + east, y - far, far - east, 2 * far, OUTSIDE, 0f)
        box(x + west, y - far, east - west, far - north, OUTSIDE, 0f)
        box(x + west, y - south, east - west, far + south, OUTSIDE, 0f)
        for (side in floatArrayOf(west, east)) line(x + side, y - north, x + side, y - south, AMBER, 3f)
        for (side in floatArrayOf(south, north)) line(x + west, y - side, x + east, y - side, AMBER, 3f)
    }

    private fun Pen.mark(mark: SkyReading.Mark, x: Float, y: Float) {
        val color = colour(mark.kind)
        when {
            mark.beyond -> disc(x.coerceIn(RADAR_LEFT + 14, RADAR_LEFT + RADAR_WIDTH - 14), y.coerceIn(RADAR_TOP + 14, RADAR_TOP + RADAR_HEIGHT - 14), 12f, color)
            mark.kind == SkyMark.Missile -> {
                canvas.save()
                canvas.rotate(mark.turn, x, y)
                line(x, y - 14, x, y + 14, color, 6f)
                canvas.restore()
            }
            mark.frame -> frame(x - 26, y - 26, 52f, 52f, color)
            mark.onGround -> box(x - 11, y - 11, 22f, 22f, color, 2f)
            else -> arrow(x, y, mark.turn, 22f, color)
        }
        if (mark.goal) ring(x, y, 27f, color)
        // The game lets it blink.
        if (mark.chosen) for ((right, up) in SIDES) line(x + right * 30, y - up * 30, x + right * 42, y - up * 42, PALE, 4f)
    }

    private fun colour(kind: SkyMark) = when (kind) {
        SkyMark.HurtFoe -> AMBER
        SkyMark.BrokenFoe -> RED
        SkyMark.Friend -> 0xff7a86ff.toInt()
        SkyMark.Wingman -> GREEN
        SkyMark.Missile -> 0xffffffff.toInt()
        else -> 0xffd8d8d8.toInt()
    }

    /** A plane seen from above, with its nose at [turn] degrees clockwise from up. */
    private fun Pen.arrow(x: Float, y: Float, turn: Float, size: Float, color: Int) {
        canvas.save()
        canvas.rotate(turn, x, y)
        fill(color)
        path.rewind()
        path.moveTo(x, y - size)
        path.lineTo(x + size * .7f, y + size * .8f)
        path.lineTo(x, y + size * .4f)
        path.lineTo(x - size * .7f, y + size * .8f)
        path.close()
        canvas.drawPath(path, paint)
        canvas.restore()
    }

    /** Jamming. The game lays noise over its radar and its map, stronger and weaker from one picture to the next, and the marks stay. */
    private fun Pen.noise(time: Int) {
        val random = Random(time)
        val color = GREEN and 0xffffff or (random.nextInt(24, 96) shl 24)
        repeat(260) {
            val x = RADAR_LEFT + random.nextInt((RADAR_WIDTH / 5).toInt()) * 5
            val y = RADAR_TOP + random.nextInt((RADAR_HEIGHT / 5).toInt()) * 5
            box(x, y, 5f * random.nextInt(1, 12), 5f, color, 0f)
        }
    }

    /** At the foot of the radar, as many as there are. */
    private fun Pen.warnings(bits: Int) {
        var y = RADAR_TOP + RADAR_HEIGHT - 62
        for ((bit, text) in WARNINGS) if (bits and bit != 0) {
            tag(text, CENTRE_X - 150, y, 300f, RED)
            y -= 54
        }
    }

    private fun Pen.weapons(v: GamePanelFrame, sky: SkyReading) {
        val panel = AceCombat5Frame(v)
        val special = panel.selected != 0
        val rounds = panel.clip
        weapon("GUN", if (rounds < 0) "NO LIMIT" else "$rounds", rounds == 0, false, pick(340f, 336f))
        weapon("MSSL", "${panel.reserve}", panel.reserve == 0, !special, pick(484f, 526f))
        weapon(sky.weapon.ifEmpty { "SP.WPN" }, "${panel.special}", panel.special == 0, special, pick(628f, 716f))
    }

    private fun Pen.weapon(name: String, left: String, empty: Boolean, inHand: Boolean, y: Float) {
        val color = if (empty) RED else if (inHand) GREEN else DIM
        val x = pick(COLUMN, HIGH_COLUMN)
        val w = pick(310f, HIGH_WIDTH)
        val h = pick(132f, 178f)
        box(x, y, w, h, if (inHand) 0xff0f3a1e.toInt() else CELL, 6f)
        frame(x, y, w, h, color)
        label(name, x + 18, y + 48, pick(38f, 44f), color, bold = true, width = pick(170f, 204f))
        if (inHand) label("SELECTED", x + 18, y + pick(112f, 84f), pick(22f, 28f), color, bold = true)
        val size = if (left[0].isDigit()) pick(78f, 92f) else pick(40f, 46f)
        label(left, x + w - 18, y + pick(108f, 158f), size, if (empty) RED else PALE, RIGHT, bold = true, width = pick(160f, 204f))
    }

    /** The plane, which turns from green to amber and red with its damage, and below it what hangs on the pylons of the chosen weapon and how far it is loaded. */
    private fun Pen.plane(v: GamePanelFrame, sky: SkyReading) {
        val panel = AceCombat5Frame(v)
        val x = pick(COLUMN + 330, HIGH_COLUMN + HIGH_WIDTH + 12)
        val y = pick(340f, 336f)
        val w = pick(310f, HIGH_WIDTH)
        val damage = (100 - panel.health * 100f / panel.capacity.coerceAtLeast(1)).toInt().coerceIn(0, 100)
        val color = if (damage < 50) blend(GREEN, AMBER, damage / 50f) else blend(AMBER, RED, damage / 50f - 1)
        cell(x, y, w, pick(420f, 558f), "DMG")
        label("$damage%", x + w - 18, y + pick(52f, 108f), pick(48f, 68f), if (damage == 0) PALE else color, RIGHT, bold = true)
        val side = pick(200f, 220f)
        val above = y + pick(60f, 124f)
        if (!picture("plane", x + (w - side) / 2, above, side, side, color)) arrow(x + w / 2, above + side / 2, 0f, 90f, color)
        val name = if (panel.selected != 0) "special" else "missile"
        val pitch = (w - 20) / sky.pylons.size.coerceAtLeast(1)
        val top = y + pick(290f, 370f)
        val width = pick(96f, 144f)
        val height = pick(108f, 162f)
        sky.pylons.forEachIndexed { i, percent ->
            val left = x + 10 + pitch * i + (pitch - width) / 2
            store(name, left, top, width, height, OFF)
            if (percent == 0) return@forEachIndexed
            canvas.save()
            path.rewind()
            val full = top + height * (100 - percent) / 100
            path.moveTo(left, full)
            path.lineTo(left + width, full)
            path.lineTo(left + width, top + height + 2)
            path.lineTo(left, top + height + 2)
            path.close()
            canvas.clipPath(path)
            store(name, left, top, width, height, if (percent == 100) GREEN else AMBER)
            canvas.restore()
        }
    }

    private fun blend(from: Int, to: Int, part: Float): Int {
        fun mix(shift: Int) = ((from ushr shift and 255) * (1 - part) + (to ushr shift and 255) * part).toInt() shl shift
        return 255 shl 24 or mix(16) or mix(8) or mix(0)
    }

    private fun Pen.store(name: String, x: Float, y: Float, width: Float, height: Float, color: Int) {
        if (!picture(name, x, y, width, height, color)) box(x + width / 2 - 9, y + 8, 18f, height - 16, color, 9f)
    }

    /** A dark field with its caption in a frame, like those of the game. */
    private fun Pen.cell(x: Float, y: Float, width: Float, height: Float, caption: String) {
        box(x, y, width, height, CELL, 6f)
        frame(x, y, width, height, EDGE)
        label(caption, x + 14, y + pick(34f, 38f), pick(24f, 28f), GREEN, bold = true)
    }

    private fun Pen.tag(text: String, x: Float, y: Float, width: Float, color: Int) {
        box(x, y, width, 44f, color, 4f)
        label(text, x + width / 2, y + 33, 30f, SCREEN, CENTER, bold = true, width = width - 16)
    }

    private fun Pen.frame(x: Float, y: Float, width: Float, height: Float, color: Int) {
        stroke(color, 2f)
        canvas.drawRoundRect(x, y, x + width, y + height, 6f, 6f, paint)
    }

    private fun Pen.ring(x: Float, y: Float, radius: Float, color: Int) {
        stroke(color, 3f)
        canvas.drawCircle(x, y, radius, paint)
    }

    internal companion object {
        /** Minutes and seconds. */
        fun clock(hundredths: Int): String {
            val seconds = abs(hundredths) / 100
            return "%d:%02d".format(Locale.ROOT, seconds / 60, seconds % 60)
        }

        private const val SCREEN = 0xff030d07.toInt()
        private const val GRID = 0x1037ff37
        private const val CELL = 0xe0071a0e.toInt()
        private const val GREEN = 0xff4dff6e.toInt()
        private const val PALE = 0xffe2ffe6.toInt()
        private const val OUTSIDE = 0x4020b040
        private const val RINGS = 0x4030e050
        private const val DIM = 0xff7dbb8a.toInt()
        private const val EDGE = 0xff1f6b35.toInt()
        private const val OFF = 0xff21472d.toInt()
        private const val AMBER = 0xffffa92e.toInt()
        private const val RED = 0xffff5040.toInt()

        private val SIDES = listOf(0 to 1, 1 to 0, 0 to -1, -1 to 0)
        private val POINTS = listOf("N", "NE", "E", "SE", "S", "SW", "W", "NW")
        private val WARNINGS = listOf(1 to "MISSILE ALERT", (1 shl 1) to "WARNING", (1 shl 2) to "CAUTION", (1 shl 16) to "STALL", (1 shl 20) to "PULL UP")

        /** The radar is 104 by 128 pixels in the game, and the player is 48 above its lower edge. */
        private const val PIXEL = .5f
        private const val RADAR_LEFT = 40f
        private const val RADAR_TOP = 120f
        private const val RADAR_WIDTH = 2 * SkyReading.SIDE * PIXEL
        private const val RADAR_HEIGHT = (SkyReading.AHEAD + SkyReading.BEHIND) * PIXEL
        private const val CENTRE_X = RADAR_LEFT + RADAR_WIDTH / 2
        private const val CENTRE_Y = RADAR_TOP + SkyReading.AHEAD * PIXEL

        /** The map's picture has 256 pixels for the whole world. */
        private const val MAP_PIXEL = 524288f / 256

        private const val COLUMN = 600f

        /** The cells beside the radar in a high page: where the first of two begins, and how wide each is. */
        private const val HIGH_COLUMN = 758f
        private const val HIGH_WIDTH = 240f
    }
}
