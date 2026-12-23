// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.i18n.I18n
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min

/**
 * Shadow of the Colossus: the land around the player on the game's own map, his health, grip, breath and weapon, the
 * colossus he fights, and the ones he has beaten. The game keeps the rest of its map under clouds, and the panel never
 * shows more of it than the surroundings.
 */
internal class ColossusGauges : GameGauges() {
    /** How far the map reaches, in decimetres. */
    private var reach = NEAR

    override val bar = BarColours(STONE, PAPER, SUN)

    /** The faces of the colossi are in four rows of four. */
    override val mapColumns: Int get() = 4

    override fun Pen.ground() {
        canvas.drawColor(STONE)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        land(v)
        colossus(v)
        body(v)
        beaten(v)
    }

    override fun tap(v: GamePanelFrame, x: Float, y: Float, held: Boolean): Boolean {
        if (held || hypot(x - CX, y - CY) > RADIUS) return false
        reach = if (reach == NEAR) FAR else NEAR
        return true
    }

    // ---- The land ----

    private fun Pen.land(v: GamePanelFrame) {
        val k = RADIUS / reach
        val east = v[Field.East]
        val north = v[Field.North]
        disc(CX, CY, RADIUS + 9, Pen.BLACK)
        disc(CX, CY, RADIUS + 6, PAPER)
        disc(CX, CY, RADIUS, LAND)
        pictures.streets(canvas, CX, CY, RADIUS, east, north, k, MAP_PIXEL)
        label("N", CX, 73f, 36f, PAPER, Pen.CENTER, bold = true)

        for (i in 0 until COLOSSI) {
            if (v[Field.Beaten] shr i and 1 == 0) continue
            val dx = (v.pointX(1 + i) - east) * k
            val dy = (north - v.pointY(1 + i)) * k
            if (hypot(dx, dy) < RADIUS - 20) face(i, CX + dx, CY + dy, 60f)
        }

        val horse = v[Field.Nearby] == 1 && v[Field.Vehicle] == 0
        if (horse) {
            // Beyond the rim the horse stays on it, in its direction.
            val dx = (v.pointX(0) - east) * k
            val dy = (north - v.pointY(0)) * k
            val scale = min(1f, RADIUS / max(1f, hypot(dx, dy)))
            disc(CX + dx * scale, CY + dy * scale, 21f, Pen.BLACK)
            disc(CX + dx * scale, CY + dy * scale, 18f, HORSE)
            label("A", CX + dx * scale, CY + dy * scale + 9, 25f, PAPER, Pen.CENTER, bold = true)
        }
        canvas.save()
        canvas.rotate(v[Field.Facing].toFloat(), CX, CY)
        if (!picture("arrow", CX - 64, CY - 64, 128f, 128f)) arrow()
        canvas.restore()

        val agro = when {
            horse -> "${v[Field.HorseAway]} m"
            v[Field.Vehicle] == 1 -> "RIDING"
            else -> "–"
        }
        label("AGRO", 42f, 755f, 27f, FADED, bold = true)
        label(agro, 134f, 755f, 34f, PAPER, bold = true)
        label("${reach / 10} m   /   " + I18n.get("secondScreen.gauges.tapZoom"), 640f, 755f, 25f, FADED, Pen.RIGHT, bold = true, width = 330f)
    }

    private fun Pen.arrow() {
        path.rewind()
        path.moveTo(CX, CY - 26)
        path.lineTo(CX + 16, CY + 18)
        path.lineTo(CX, CY + 9)
        path.lineTo(CX - 16, CY + 18)
        path.close()
        stroke(Pen.BLACK, 9f)
        canvas.drawPath(path, paint)
        fill(SUN)
        canvas.drawPath(path, paint)
    }

    private fun Pen.face(index: Int, x: Float, y: Float, size: Float) {
        if (pictures.icon(canvas, index, mapColumns, x - size / 2, y - size / 2, size)) return
        disc(x, y, size * 0.35f, NIGHT)
        label("${index + 1}", x, y + size * 0.14f, size * 0.4f, PAPER, Pen.CENTER, bold = true)
    }

    // ---- The fight ----

    /** Nothing until the player has met it: the game does not say what waits for him. */
    private fun Pen.colossus(v: GamePanelFrame) {
        val number = v[Field.Foe]
        if (number !in 1..COLOSSI) return
        val most = v[Field.FoeCapacity]
        box(700f, 40f, 104f, 104f, LAND, 14f)
        face(number - 1, 752f, 92f, 96f)
        label("COLOSSUS $number", 822f, 82f, 40f, if (most > 0) PAPER else FADED, bold = true)
        if (most <= 0) return
        val left = v[Field.FoeHealth]
        label("${percent(left, most)} %", RIGHT, 82f, 40f, WOUND, Pen.RIGHT, bold = true)
        gauge(822f, 102f, RIGHT - 822f, 34f, left, most, WOUND)
    }

    /** Above 0 while anything is left, as on the game's own bar. */
    private fun percent(left: Int, most: Int): Int = (left * 100 + most - 1) / most

    private fun Pen.gauge(x: Float, y: Float, w: Float, h: Float, value: Int, most: Int, color: Int) {
        box(x, y, w, h, FADED, 6f)
        box(x + 3, y + 3, w - 6, h - 6, Pen.BLACK, 4f)
        val filled = (w - 12) * value.coerceIn(0, max(1, most)) / max(1, most)
        if (filled > 0) box(x + 6, y + 6, filled, h - 12, color, 2f)
    }

    // ---- The player ----

    private fun Pen.body(v: GamePanelFrame) {
        label("HEALTH", 700f, 232f, 30f, FADED, bold = true)
        label("${v[Field.Health]} / ${v[Field.Capacity]}", RIGHT, 232f, 36f, PAPER, Pen.RIGHT, bold = true)
        gauge(700f, 248f, RIGHT - 700, 52f, v[Field.Health], v[Field.Capacity], BLOOD)

        // The grip is a disc that shrinks, as in the game.
        val most = max(1, v[Field.StaminaCap])
        val grip = v[Field.Stamina].coerceIn(0, most)
        disc(GRIP_X, GRIP_Y, 94f, PAPER)
        disc(GRIP_X, GRIP_Y, 89f, NIGHT)
        if (grip > 0) disc(GRIP_X, GRIP_Y, 84f * grip / most, FLESH)
        label("GRIP", GRIP_X, 547f, 30f, FADED, Pen.CENTER, bold = true)
        label("$grip / ${v[Field.StaminaCap]}", GRIP_X, 583f, 30f, PAPER, Pen.CENTER, bold = true)

        box(976f, GRIP_Y - 94, 188f, 188f, PAPER, 22f)
        box(980f, GRIP_Y - 90, 180f, 180f, NIGHT, 18f)
        val weapon = v[Field.Selected]
        // The picture has a wide margin.
        picture("weapon$weapon", 930f, GRIP_Y - 140, 280f, 280f)
        label(WEAPONS.getOrElse(weapon - 1) { "" }, 1070f, 547f, 30f, FADED, Pen.CENTER, bold = true, width = 320f)

        if (v[Field.Breath] < 100) {
            label("BREATH", 962f, 583f, 26f, WATER, bold = true)
            gauge(1078f, 562f, RIGHT - 1078, 25f, v[Field.Breath], 100, WATER)
        }
    }

    private fun Pen.beaten(v: GamePanelFrame) {
        for (i in 0 until COLOSSI) {
            val x = 730f + i % 8 * 68
            val y = 650f + i / 8 * 74
            if (v[Field.Beaten] shr i and 1 == 1) {
                box(x - 30, y - 32, 60f, 64f, LAND, 10f)
                face(i, x, y, 56f)
            } else disc(x, y, 7f, NIGHT)
        }
        label("${Integer.bitCount(v[Field.Beaten])} / $COLOSSI", RIGHT, 783f, 27f, FADED, Pen.RIGHT, bold = true)
    }

    private companion object {
        const val COLOSSI = 16
        const val CX = 341f
        const val CY = 397f
        const val RADIUS = 300f
        const val RIGHT = 1238f
        const val GRIP_X = 806f
        const val GRIP_Y = 420f
        const val NEAR = 5000
        const val FAR = 10000

        /** The map is 512 pixels wide for 6000 metres. */
        const val MAP_PIXEL = 60000f / 512

        const val STONE = 0xff24241f.toInt()
        const val LAND = 0xff5d5a52.toInt()
        const val NIGHT = 0xff3a434c.toInt()
        const val PAPER = 0xffe9e2d2.toInt()
        const val FADED = 0xffa9a292.toInt()
        const val SUN = 0xfff3a63b.toInt()
        const val BLOOD = 0xffb0483f.toInt()
        const val FLESH = 0xffd39aa8.toInt()
        const val WOUND = 0xff8fc4c0.toInt()
        const val WATER = 0xff72b4dd.toInt()
        const val HORSE = 0xff2f2a2a.toInt()

        /** By the game's own numbers, from 1. */
        val WEAPONS = listOf("SWORD", "SWORD OF THE SUN", "QUEEN'S SWORD", "BOW", "HARPOON", "WHISTLING ARROW", "FLASH ARROW", "BARE HANDS", "")
    }
}
