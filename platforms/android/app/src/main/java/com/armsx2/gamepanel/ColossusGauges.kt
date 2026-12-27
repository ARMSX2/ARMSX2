// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.i18n.I18n
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min

/**
 * Shadow of the Colossus: the land around the player on the game's own map, his health, grip and weapon, the
 * colossus he fights, and the ones he has beaten. The game keeps the rest of its map under clouds, and the panel never
 * shows more of it than the surroundings.
 */
internal class ColossusGauges : GameGauges() {
    /** How far the map reaches, in decimetres. */
    private var reach = NEAR

    override val bar = BarColours(STONE, PAPER, SUN)

    /** The faces of the colossi are in four rows of four. */
    override val mapColumns: Int get() = 4

    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Health, Item.Stamina, Item.Weapon, Item.Foe)

    override fun Pen.ground() {
        canvas.drawColor(STONE)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        // In a high page the map is larger, and the colossi that he has beaten are in one row below it.
        val k = pick(1f, 1.2f)
        val x = pick(CX, 396f)
        val y = pick(CY, 318f)
        enlarged(k, CX, CY, x, y) { land(v) }
        val radius = RADIUS * k
        onTap(x - radius, y - radius, 2 * radius, 2 * radius, holds = false) { reach = if (reach == NEAR) FAR else NEAR }
        colossus(v)
        body(v)
        beaten(v)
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
        label("${reach / 10} m   /   " + I18n.get("secondScreen.gauges.tapZoom"), 640f, 755f, pick(25f, 27f), FADED, Pen.RIGHT, bold = true, width = 330f)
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
        val left = v[Field.FoeHealth]
        val color = if (most > 0) PAPER else FADED
        if (high) {
            box(COLUMN, -98f, 128f, 128f, LAND, 16f)
            face(number - 1, COLUMN + 64f, -34f, 118f)
            label("COLOSSUS $number", COLUMN + 148f, -44f, 46f, color, bold = true, width = 296f)
            if (most <= 0) return
            label("${percent(left, most)} %", COLUMN + 148f, 22f, 56f, WOUND, bold = true)
            gauge(COLUMN, 48f, HIGH_RIGHT - COLUMN, 44f, left, most, WOUND)
            return
        }
        box(700f, 40f, 104f, 104f, LAND, 14f)
        face(number - 1, 752f, 92f, 96f)
        label("COLOSSUS $number", 822f, 82f, 40f, color, bold = true)
        if (most <= 0) return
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
        val x = pick(700f, COLUMN)
        val right = pick(RIGHT, HIGH_RIGHT)
        // The place of a colossus above it is empty for a long time.
        val y = pick(248f, if (v[Field.Foe] in 1..COLOSSI) 212f else 120f)
        label("HEALTH", x, y - 16, pick(30f, 38f), FADED, bold = true)
        label("${v[Field.Health]} / ${v[Field.Capacity]}", right, y - 16, pick(36f, 48f), PAPER, Pen.RIGHT, bold = true)
        gauge(x, y, right - x, pick(52f, 64f), v[Field.Health], v[Field.Capacity], BLOOD)

        // The grip is a disc that shrinks, as in the game.
        val most = max(1, v[Field.StaminaCap])
        val grip = v[Field.Stamina].coerceIn(0, most)
        val weapon = v[Field.Selected]
        val gripX = pick(806f, COLUMN + 104)
        val middle = y + pick(172f, 212f)
        val k = pick(1f, 1.1f)
        enlarged(k, gripX, middle) {
            disc(gripX, middle, 94f, PAPER)
            disc(gripX, middle, 89f, NIGHT)
            if (grip > 0) disc(gripX, middle, 84f * grip / most, FLESH)
        }
        val weaponX = pick(1070f, HIGH_RIGHT - 104)
        enlarged(k, weaponX, middle) {
            box(weaponX - 94, middle - 94, 188f, 188f, PAPER, 22f)
            box(weaponX - 90, middle - 90, 180f, 180f, NIGHT, 18f)
            // The picture has a wide margin.
            picture("weapon$weapon", weaponX - 140, middle - 140, 280f, 280f)
        }
        val names = middle + pick(127f, 146f)
        val size = pick(30f, 34f)
        label("GRIP", gripX, names, size, FADED, Pen.CENTER, bold = true)
        label("$grip / ${v[Field.StaminaCap]}", gripX, names + pick(36f, 44f), pick(30f, 40f), PAPER, Pen.CENTER, bold = true)
        val name = WEAPONS.getOrElse(weapon - 1) { "" }
        // In a high page there is less room beside the grip, and more below.
        val cut = if (high && name.length > 10) name.lastIndexOf(' ', 9) else -1
        if (cut > 0) label(name.take(cut), weaponX, names, size, FADED, Pen.CENTER, bold = true, width = 212f)
        label(name.drop(cut + 1), weaponX, names + if (cut > 0) 40f else 0f, size, FADED, Pen.CENTER, bold = true, width = pick(320f, 212f))
    }

    private fun Pen.beaten(v: GamePanelFrame) {
        val columns = if (high) COLOSSI else 8
        for (i in 0 until COLOSSI) {
            val x = pick(730f, 62f) + i % columns * 68
            val y = pick(650f, 852f) + i / columns * 74
            if (v[Field.Beaten] shr i and 1 == 1) {
                box(x - 30, y - 32, 60f, 64f, LAND, 10f)
                face(i, x, y, 56f)
            } else disc(x, y, 7f, NIGHT)
        }
        label("${Integer.bitCount(v[Field.Beaten])} / $COLOSSI", pick(RIGHT, HIGH_RIGHT), pick(783f, 866f), pick(27f, 40f), FADED, Pen.RIGHT, bold = true)
    }

    private companion object {
        const val COLOSSI = 16

        /** The middle of the map and its radius, before it is enlarged. */
        const val CX = 341f
        const val CY = 397f
        const val RADIUS = 300f
        const val RIGHT = 1238f

        /** Where what is beside the map begins and ends in a high page. */
        const val COLUMN = 800f
        const val HIGH_RIGHT = 1246f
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
        const val HORSE = 0xff2f2a2a.toInt()

        /** By the game's own numbers, from 1. */
        val WEAPONS = listOf("SWORD", "SWORD OF THE SUN", "QUEEN'S SWORD", "BOW", "HARPOON", "WHISTLING ARROW", "FLASH ARROW", "BARE HANDS", "")
    }
}
