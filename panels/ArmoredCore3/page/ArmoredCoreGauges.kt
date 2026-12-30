// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Path
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.sin
import kotlin.math.sqrt

/** Armored Core 3: armour points, the radar, temperature, the generator's charge and the weapons the machine carries. */
internal class ArmoredCoreGauges : GameGauges() {
    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = buildMap {
        textures["cockpit"]?.let { cockpit ->
            put("ap", Bitmap.createBitmap(cockpit, 68, 167, 188, 34))
            put("bay", Bitmap.createBitmap(cockpit, 69, 202, 187, 54))
            val frame = blank(FRAME_WIDTH, FRAME_HEIGHT)
            lit(cockpit, 144, 0, FRAME_WIDTH, FRAME_WIDTH) { pixels, w, h -> frame.setPixels(pixels, 0, w, 0, 0, w, h) }
            // Below it the picture also has a part of something else.
            lit(cockpit, 208, 112, 48, 8) { pixels, w, h -> frame.setPixels(pixels, 0, w, 64, 112, w, h) }
            put("frame", frame)
        }
        textures["dials"]?.let { dials ->
            for (i in 0 until DIALS) {
                val dial = blank(2 * DIAL_HALF, 2 * DIAL_HALF)
                lit(dials, i * DIAL_HALF, 0, DIAL_HALF, 2 * DIAL_HALF) { pixels, w, h ->
                    dial.setPixels(pixels, 0, w, 0, 0, w, h)
                    dial.setPixels(IntArray(pixels.size) { pixels[it / w * w + w - 1 - it % w] }, 0, w, w, 0, w, h)
                }
                put("dial$i", dial)
            }
        }
    }

    /** Hands [use] a part of a picture, in the colour that the cockpit gives to its grey pictures. */
    private fun lit(from: Bitmap, x: Int, y: Int, width: Int, height: Int, use: (IntArray, Int, Int) -> Unit) {
        val pixels = IntArray(width * height)
        from.getPixels(pixels, 0, width, x, y, width, height)
        for (i in pixels.indices) {
            fun part(shift: Int) = ((pixels[i] ushr shift and 255) * (COCKPIT ushr shift and 255) / 128).coerceAtMost(255) shl shift
            pixels[i] = pixels[i] and (255 shl 24) or part(16) or part(8) or part(0)
        }
        use(pixels, width, height)
    }

    override fun draws(pictures: Pictures): Set<Item> =
        setOf(Item.Health, Item.Heat, Item.Energy, Item.Weapon, Item.Ammunition, Item.Map)

    override val bar = BarColours(SCREEN, CREAM, ACCENT)

    override fun Pen.ground() {
        canvas.drawColor(SCREEN)
        var y = floor(top / 50) * 50
        while (y < bottom) {
            line(left, y, right, y, 0x18ffb040)
            y += 50
        }
        var x = floor(left / 50) * 50
        while (x < right) {
            line(x, top, x, bottom, 0x18ffb040)
            x += 50
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = ArmoredCore3Frame(v)
        val headings = pick(66f, -62f)
        val size = pick(34f, 40f)
        label("CORE STATUS", 45f, headings, size, ACCENT, bold = true)
        line(pick(312f, 348f), headings - pick(12f, 14f), pick(880f, 840f), headings - pick(12f, 14f), EDGE, 3f)
        label("WEAPON SYSTEMS", 1230f, headings, size, GREEN, RIGHT, bold = true)
        enlarged(1f, 39f, 100f, toY = pick(100f, first)) {
            if (!picture("ap", 39f, 100f, 622f, 137f)) {
                box(39f, 100f, 622f, 137f, 0xff36271b.toInt())
                label("AP", 75f, 197f, 58f, ACCENT, bold = true)
            }
            label(panel.health.toString(), 629f, 211f, 107f, CREAM, RIGHT, bold = true)
        }
        // In a high page the radar has all of the width, and what stands beside it is below.
        enlarged(pick(1f, 1.35f), RADAR_LEFT, RADAR_TOP, pick(RADAR_LEFT, 46f), pick(RADAR_TOP, 116f)) { radar(v) }
        if (high) generatorInARow(v) else generator(v)
        line(693f, first, 693f, last, EDGE)
        weapons(List(panel.weapons) { Weapon(v, it) })
    }

    /** Below the radar: the temperature, and the generator's charge. */
    private fun Pen.generatorInARow(v: GamePanelFrame) {
        val panel = ArmoredCore3Frame(v)
        val charge = panel.energy
        val charging = panel.charging != 0
        val light = if (charging) RED else ACCENT
        label("TEMPERATURE", 46f, 808f, 32f, ACCENT, bold = true)
        label("${panel.heat} °C", 46f, 884f, 72f, CREAM, bold = true, width = 250f)
        label(if (charging) "RECHARGING" else "GENERATOR", 330f, 808f, 32f, light, bold = true, width = 210f)
        label("$charge%", 660f, 814f, 54f, CREAM, RIGHT, bold = true, width = 124f)
        for (i in 0 until 20) box(330f + i * 16.7f, 836f, 12f, 48f, if (i * 5 < charge) light else OFF, 2f)
    }

    /** Beside the radar: the temperature, and the generator's charge as a column like the one in the cockpit. */
    private fun Pen.generator(v: GamePanelFrame) {
        val panel = ArmoredCore3Frame(v)
        val charge = panel.energy
        val charging = panel.charging != 0
        val light = if (charging) RED else ACCENT
        label("TEMPERATURE", SIDE, 290f, 23f, ACCENT, bold = true, width = SIDE_WIDTH)
        label("${panel.heat} °C", SIDE + SIDE_WIDTH, 345f, 50f, CREAM, RIGHT, bold = true, width = SIDE_WIDTH)
        line(SIDE, 370f, SIDE + SIDE_WIDTH, 370f, EDGE)
        label(if (charging) "RECHARGING" else "GENERATOR", SIDE, 408f, 23f, light, bold = true, width = SIDE_WIDTH)
        label("$charge%", SIDE + SIDE_WIDTH, 465f, 54f, CREAM, RIGHT, bold = true, width = SIDE_WIDTH)
        for (i in 0 until 20) box(SIDE, last - 9f - i * 13.7f, SIDE_WIDTH, 9f, if (i * 5 < charge) light else OFF, 2f)
    }

    /**
     * The game's own radar, with everything but its two pictures drawn anew, because they are only 112 pixels wide. Up is
     * where the machine is facing. Without a radar it is the empty dial, and while it is jammed there is nothing on it.
     */
    private fun Pen.radar(v: GamePanelFrame) {
        val panel = ArmoredCore3Frame(v)
        if (!picture("frame", RADAR_LEFT, RADAR_TOP, FRAME_WIDTH * RADAR_PIXEL, FRAME_HEIGHT * RADAR_PIXEL)) {
            box(RADAR_LEFT, RADAR_TOP, FRAME_WIDTH * RADAR_PIXEL, FRAME_WIDTH * RADAR_PIXEL, 0xff36271b.toInt())
        }
        dial(panel.dial)
        if (panel.radar != 0) {
            val facing = panel.facing / 10f
            val reading = RadarReading(v)
            canvas.save()
            path.rewind()
            path.addCircle(CENTRE_X, CENTRE_Y, REACH, Path.Direction.CW)
            canvas.clipPath(path)
            canvas.rotate(-facing, CENTRE_X, CENTRE_Y)
            reading.borders.forEachIndexed { i, (east, east2, north, north2) ->
                val color = if (i == 0) INNER else OUTER
                for (y in intArrayOf(north, north2)) line(across(east), along(y), across(east2), along(y), color, 4f)
                for (x in intArrayOf(east, east2)) line(across(x), along(north), across(x), along(north2), color, 4f)
            }
            canvas.restore()
            for (mark in reading.marks) mark(mark)
            // The letters go round the dial and stay upright.
            "NESW".forEachIndexed { i, letter ->
                val angle = Math.toRadians(i * 90.0 - facing)
                val x = CENTRE_X + LETTERS * sin(angle).toFloat()
                val y = CENTRE_Y - LETTERS * cos(angle).toFloat() + 15f
                label("$letter", x + 3f, y + 3f, 42f, SCREEN, CENTER, bold = true)
                label("$letter", x, y, 42f, ACCENT, CENTER, bold = true)
            }
        }
        disc(CENTRE_X, CENTRE_Y, 6f, CREAM)
    }

    /** Places on the radar, from thousandths of its range. */
    private fun across(right: Int) = CENTRE_X + right * REACH / 1000
    private fun along(ahead: Int) = CENTRE_Y - ahead * REACH / 1000

    /** One of the game's four forms. The first one shows what is in the field of view. */
    private fun Pen.dial(form: Int) {
        if (!picture("dial$form", CENTRE_X - REACH, CENTRE_Y - REACH, 2 * REACH, 2 * REACH)) disc(CENTRE_X, CENTRE_Y, REACH, 0xff5a3218.toInt())
        if (form != 0) return
        val side = REACH * sqrt(.5f)
        line(CENTRE_X, CENTRE_Y, CENTRE_X - side, CENTRE_Y - side, EDGE)
        line(CENTRE_X, CENTRE_Y, CENTRE_X + side, CENTRE_Y - side, EDGE)
    }

    /** A triangle for a foe or a missile and a disc for a friend, as in the game. A foe's colour goes by its height. */
    private fun Pen.mark(mark: RadarReading.Mark) {
        val x = across(mark.right)
        val y = along(mark.ahead)
        if (mark.kind == RadarMark.Friend) {
            disc(x, y, 12f, FRIEND)
            return
        }
        fill(if (mark.kind == RadarMark.Missile) MISSILE else blend(LEVEL, if (mark.lower > 0) LOWER else HIGHER, abs(mark.lower)))
        path.rewind()
        path.moveTo(x, y - 12f)
        path.lineTo(x + 14f, y + 11f)
        path.lineTo(x - 14f, y + 11f)
        path.close()
        canvas.drawPath(path, paint)
    }

    private fun blend(from: Int, to: Int, part: Float): Int {
        fun mix(shift: Int) = ((from ushr shift and 255) * (1 - part) + (to ushr shift and 255) * part).toInt() shl shift
        return 255 shl 24 or mix(16) or mix(8) or mix(0)
    }

    /** The weapons share the height of the page. One that needs no rounds takes only a line, below the others. */
    private fun Pen.weapons(all: List<Weapon>) {
        if (all.isEmpty()) {
            frame(first, 153f)
            label("NO WEAPONS", TEXT, first + 90f, 37f, IDLE, bold = true)
            return
        }
        val (counted, endless) = all.partition { it.most > 0 }
        val lines = if (counted.isEmpty()) emptyList() else endless
        val tall = counted.ifEmpty { endless }
        val each = pick(78f, 100f)
        val pitch = (last + GAP - first - lines.size * (each + GAP)) / tall.size
        var y = first
        for (weapon in tall) {
            if (pitch > 240) bay(weapon, y, pitch - GAP) else row(weapon, y, pitch - GAP)
            y += pitch
        }
        for (weapon in lines) {
            frame(y, each)
            val size = pick(34f, 38f)
            label(weapon.kind, TEXT, y + each / 2 + pick(12f, 14f), size, CREAM, bold = true, width = pick(240f, 232f))
            label("NO LIMIT", 1204f, y + each / 2 + pick(12f, 14f), size, CREAM, RIGHT, bold = true)
            y += each + GAP
        }
    }

    /** One weapon with room for its count in large figures and as many rows of blocks below as fit. */
    private fun Pen.bay(weapon: Weapon, y: Float, height: Float) {
        val k = (height / 299).coerceAtMost(pick(1.25f, 1.32f))
        val color = colour(weapon)
        frame(y, 153 * k)
        label(weapon.kind, TEXT, y + 62 * k, 37 * k, color, bold = true, width = 425f)
        label(state(weapon), TEXT, y + 112 * k, pick(28 * k, max(28 * k, 27f)), color, bold = true, width = pick(375f, 358f))
        disc(1180f, y + 105 * k, 13 * k, color)
        if (weapon.most == 0) {
            label("NO LIMIT", 740f, y + 250 * k, 80 * k, color, bold = true, width = 490f)
            return
        }
        label(weapon.left.toString(), 740f, y + 254 * k, 96 * k, color, bold = true, width = 290f)
        label("/  ${weapon.most}", 1226f, y + 250 * k, 50 * k, align = RIGHT, bold = true, width = 180f)
        val top = y + 274 * k
        val blocks = 25 * ((y + height - top + 12) / 37).toInt().coerceAtLeast(1)
        for (i in 0 until blocks) {
            val full = i * weapon.most < weapon.left * blocks
            box(744f + i % 25 * 19.4f, top + i / 25 * 37, 15f, 25f, if (full) color else OFF, 2f)
        }
    }

    /** One of many weapons, all of it inside its frame. */
    private fun Pen.row(weapon: Weapon, y: Float, height: Float) {
        val color = colour(weapon)
        frame(y, height)
        label(weapon.kind, TEXT, y + height * .34f, (height * .29f).coerceAtMost(40f), color, bold = true, width = 390f)
        label(weapon.mount.label, TEXT, y + height * .74f, (height * .2f).coerceAtMost(28f), color, bold = true, width = 175f)
        if (weapon.inHand) disc(1194f, y + height * .24f, 11f, color)
        val large = (height * .48f).coerceAtMost(76f)
        label(weapon.left.toString(), 1090f, y + height * .79f, large, color, RIGHT, bold = true, width = 130f)
        val small = (height * .26f).coerceAtMost(40f)
        label("/ ${weapon.most}", 1204f, y + height * .77f, small, align = RIGHT, bold = true, width = 104f)
        box(TEXT, y + height * .87f, 424f, 8f, OFF, 4f)
        box(TEXT, y + height * .87f, 424f * weapon.left / weapon.most, 8f, color, 4f)
    }

    private fun Pen.frame(y: Float, height: Float) {
        if (!picture("bay", 724f, y, 516f, height)) box(724f, y, 516f, height, 0xff2b2620.toInt())
    }

    private fun colour(weapon: Weapon) = when {
        weapon.most > 0 && weapon.left == 0 -> RED
        weapon.inHand -> GREEN
        else -> IDLE
    }

    private fun state(weapon: Weapon) =
        weapon.mount.label + if (weapon.most > 0 && weapon.left == 0) "  ·  EMPTY" else if (weapon.inHand) "  ·  EQUIPPED" else ""

    private companion object {
        const val SCREEN = 0xff130f0a.toInt()
        const val ACCENT = 0xffff9f44.toInt()
        const val GREEN = 0xff76ff98.toInt()
        const val CREAM = 0xffffe7ba.toInt()
        const val EDGE = 0xff8d5426.toInt()
        const val IDLE = 0xffb0bdaf.toInt()
        const val RED = 0xffff5a41.toInt()
        const val OFF = 0xff483423.toInt()

        /** What the cockpit's grey pictures are multiplied with, where 128 leaves them as they are. */
        const val COCKPIT = 0xa65c29

        /** The radar's marks and borders in the game's own colours. */
        const val LEVEL = 0xffff4040.toInt()
        const val LOWER = 0xffffff40.toInt()
        const val HIGHER = 0xff4040ff.toInt()
        const val MISSILE = 0xffff40ff.toInt()
        const val FRIEND = 0xff40ff40.toInt()
        const val INNER = 0xc0ffff80.toInt()
        const val OUTER = 0xc0ff8080.toInt()

        /** The sizes of the radar's pictures in their own pixels, and how large one of these is on the page. */
        const val FRAME_WIDTH = 112
        const val FRAME_HEIGHT = 120
        const val DIAL_HALF = 44
        const val DIALS = 4
        const val RADAR_PIXEL = 4f

        // Before it is enlarged.
        const val RADAR_LEFT = 40f
        const val RADAR_TOP = 262f
        const val CENTRE_X = RADAR_LEFT + FRAME_WIDTH / 2 * RADAR_PIXEL
        const val CENTRE_Y = RADAR_TOP + FRAME_WIDTH / 2 * RADAR_PIXEL
        const val REACH = DIAL_HALF * RADAR_PIXEL
        const val LETTERS = 50 * RADAR_PIXEL

        /** The column between the radar and the weapons, in a page that is not high. */
        const val SIDE = 508f
        const val SIDE_WIDTH = 153f

        /** Where the column of weapons begins and ends, and the space between two of them. */
        val Pen.first get() = pick(98f, -34f)
        val Pen.last get() = pick(752f, 892f)
        const val GAP = 28f

        /** Where text starts in a frame, clear of its cut corner. */
        const val TEXT = 780f
    }
}
