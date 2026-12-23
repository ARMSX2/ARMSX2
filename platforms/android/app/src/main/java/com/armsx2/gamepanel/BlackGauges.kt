// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.INK
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.gamepanel.SpiderManGauges.Companion.wrap
import java.util.Locale
import kotlin.math.floor

/**
 * Black: health and first aid kits, what the pause menu says about the mission, and both weapons with side views of the
 * game's own models. The one in hand is large, and the names are the game's own, in the player's language.
 */
internal class BlackGauges : GameGauges() {
    override val bar = BarColours(GROUND, INK, GREEN)

    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Health, Item.Ammunition)

    /** Slanted stripes, as in the game's bars. */
    override fun Pen.ground() {
        canvas.drawColor(GROUND)
        val step = 26f
        var x = floor((left - bottom + top) / step) * step
        while (x < right) {
            line(x, bottom, x + bottom - top, top, 0xff121614.toInt(), 3f)
            x += step
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        health(v)
        mission(v)
        val weapons = List(v[Field.Weapons]) { BlackWeapon(v, it) }
        hand(v, weapons.find { it.inHand })
        other(weapons.find { !it.inHand })
        grenades(v[Field.Grenades])
    }

    /** A plate with its lower right corner cut off. */
    private fun Pen.plate(x: Float, y: Float, w: Float, h: Float, color: Int = PLATE) {
        path.rewind()
        path.moveTo(x, y)
        path.lineTo(x + w, y)
        path.lineTo(x + w, y + h - CUT)
        path.lineTo(x + w - CUT, y + h)
        path.lineTo(x, y + h)
        path.close()
        fill(color)
        canvas.drawPath(path, paint)
        line(x, y, x + w, y, RULE, 3f)
    }

    /** [count] slanted stripes, the first [lit] of them in [color]. */
    private fun Pen.stripes(x: Float, y: Float, w: Float, h: Float, count: Int, lit: Int, color: Int) {
        val slant = h * .45f
        val step = (w - slant) / count
        for (i in 0 until count) {
            val left = x + i * step
            path.rewind()
            path.moveTo(left, y + h)
            path.lineTo(left + slant, y)
            path.lineTo(left + slant + step * .66f, y)
            path.lineTo(left + step * .66f, y + h)
            path.close()
            fill(if (i < lit) color else OFF)
            canvas.drawPath(path, paint)
        }
    }

    /** The game shows no number for it, only a bar of stripes that turns red. */
    private fun Pen.health(v: GamePanelFrame) {
        plate(LEFT, TOP, LEFT_WIDTH, 188f)
        val low = v[Field.Health] * 100 <= v[Field.Capacity] * 19
        label("HEALTH", LEFT + 22f, TOP + 40f, 28f, if (low) RED else GREEN, bold = true)
        stripes(LEFT + 22f, TOP + 56f, LEFT_WIDTH - 44f, 58f, STRIPES, stripes(v[Field.Health], v[Field.Capacity]), if (low) RED else LIGHT)
        label("FIRST AID", LEFT + 22f, TOP + 162f, 28f, GREEN, bold = true)
        for (i in 0 until MOST_KITS) {
            cross(LEFT + 236f + i * 68f, TOP + 152f, 24f, if (i < v[Field.FirstAid]) INK else OFF)
        }
    }

    private fun Pen.cross(x: Float, y: Float, size: Float, color: Int) {
        box(x - size, y - size / 3, 2 * size, size * 2 / 3, color, 3f)
        box(x - size / 3, y - size, size * 2 / 3, 2 * size, color, 3f)
    }

    private fun Pen.mission(v: GamePanelFrame) {
        plate(LEFT, MISSION, LEFT_WIDTH, BOTTOM - MISSION)
        val x = LEFT + 22f
        val right = LEFT + LEFT_WIDTH - 22f
        label(v.utf8(LEVEL, 8).uppercase(Locale.ROOT), x, MISSION + 42f, 32f, INK, bold = true, width = right - x)
        label(v.utf8(DIFFICULTY, 6).uppercase(Locale.ROOT), x, MISSION + 74f, 24f, DIM, bold = true, width = right - x)
        line(x, MISSION + 90f, right, MISSION + 90f, RULE, 2f)

        label("PRIMARY OBJECTIVE", x, MISSION + 126f, 26f, GREEN, bold = true)
        label("${v[Field.PrimaryDone]} DONE", right, MISSION + 126f, 26f, DIM, RIGHT, bold = true)
        val objective = v.utf8(OBJECTIVE, 16).uppercase(Locale.ROOT)
        val all = v.pointY(PARTS)
        if (all < 0) {
            // Between two of them, and the text says so.
            label(objective, x, MISSION + 162f, 24f, DIM, width = right - x)
        } else {
            val rows = wrap(objective, 3, 20)
            rows.forEachIndexed { i, row -> label(row, x, MISSION + 168f + i * 40f, 34f, INK, bold = true, width = right - x) }
            if (all > 0) label("${v.pointX(PARTS)} / $all", x, MISSION + 170f + rows.size * 40f, 34f, AMBER, bold = true)
        }

        // The easiest difficulty has none.
        if (v[Field.SecondaryAll] == 0) return
        val enough = v[Field.SecondaryDone] >= v[Field.SecondaryWanted]
        line(x, SECONDARY - 34f, right, SECONDARY - 34f, RULE, 2f)
        label("SECONDARY", x, SECONDARY, 26f, GREEN, bold = true)
        label("${v[Field.SecondaryDone]} / ${v[Field.SecondaryWanted]} NEEDED", right, SECONDARY, 26f, if (enough) LIGHT else AMBER, RIGHT, bold = true)
        KINDS.indices.filter { v.pointY(COUNTS + it) > 0 }.forEachIndexed { i, kind ->
            val done = v.pointX(COUNTS + kind)
            val most = v.pointY(COUNTS + kind)
            val y = SECONDARY + 40f + i * 34f
            label(KINDS[kind], x, y, 26f, if (done == most) LIGHT else INK, bold = true)
            label("$done / $most", right, y, 28f, if (done == most) LIGHT else DIM, RIGHT, bold = true)
        }
    }

    /** A side view of a weapon in the middle of a lighter field, since many are black. False while there is none. */
    private fun Pen.gun(weapon: BlackWeapon, x: Float, y: Float, w: Float, h: Float): Boolean {
        if (weapon.picture !in pictures) return false
        box(x, y, w, h, FIELD, 4f)
        return pictures.around(canvas, weapon.picture, x + w / 2, y + h / 2, minOf((w - 20f) / PICTURE_WIDTH, (h - 16f) / PICTURE_HEIGHT))
    }

    private fun Pen.hand(v: GamePanelFrame, weapon: BlackWeapon?) {
        plate(RIGHT_LEFT, TOP, RIGHT_WIDTH, HAND)
        val x = RIGHT_LEFT + 22f
        val right = RIGHT_LEFT + RIGHT_WIDTH - 22f
        val middle = RIGHT_LEFT + RIGHT_WIDTH / 2
        if (weapon == null) {
            label("NO WEAPON IN HAND", middle, TOP + HAND / 2, 34f, DIM, CENTER, bold = true)
            return
        }
        label(weapon.name, x, TOP + 54f, 48f, INK, bold = true, width = 420f)
        label(v.utf8(ROUNDS, 6).uppercase(Locale.ROOT), right, TOP + 50f, 26f, DIM, RIGHT, bold = true, width = 250f)
        // Without its picture the bar has the room for it.
        val bar = if (gun(weapon, x, TOP + 70f, right - x, 214f)) 44f else 200f
        val stripes = weapon.magazine.coerceAtMost(MOST_STRIPES)
        stripes(x, TOP + 340f - bar, right - x, bar, stripes, lit(weapon, stripes), colour(weapon))

        label("${weapon.loaded}", x + 226f, TOP + 456f, 132f, if (weapon.loaded == 0) RED else INK, RIGHT, bold = true, width = 226f)
        label("/ ${weapon.magazine}", x + 240f, TOP + 456f, 46f, DIM, bold = true, width = 100f)
        label("RESERVE", right, TOP + 380f, 26f, GREEN, RIGHT, bold = true)
        label("${weapon.spare}", right, TOP + 456f, 80f, if (weapon.spare == 0) RED else AMBER, RIGHT, bold = true, width = 150f)

        // How it fires, and what quietens it, where there is a choice.
        val mode = v.utf8(FIRE_MODE, 7).uppercase(Locale.ROOT)
        if (mode.isNotEmpty()) chip(mode, x + 352f, TOP + 360f, INK, OFF)
        if (weapon.hasSuppressor) chip("SUPPRESSOR", x + 352f, TOP + 412f, if (weapon.suppressed) GROUND else DIM, if (weapon.suppressed) LIGHT else OFF)
    }

    private fun Pen.chip(text: String, x: Float, y: Float, color: Int, ground: Int) {
        box(x, y, 180f, 44f, ground, 6f)
        label(text, x + 90f, y + 31f, 25f, color, CENTER, bold = true, width = 164f)
    }

    /** The weapon he does not hold. */
    private fun Pen.other(weapon: BlackWeapon?) {
        plate(RIGHT_LEFT, OTHER, RIGHT_WIDTH, GRENADES - GAP - OTHER)
        val x = RIGHT_LEFT + 22f
        val right = RIGHT_LEFT + RIGHT_WIDTH - 22f
        if (weapon == null) {
            label("NO SECOND WEAPON", RIGHT_LEFT + RIGHT_WIDTH / 2, OTHER + 78f, 28f, DIM, CENTER, bold = true)
            return
        }
        label(weapon.name, x, OTHER + 42f, 34f, INK, bold = true, width = 230f)
        if (weapon.hasSuppressor) label("SUPPRESSOR", x, OTHER + 72f, 22f, if (weapon.suppressed) LIGHT else DIM, bold = true)
        gun(weapon, x + 236f, OTHER + 14f, 262f, 110f)
        val stripes = weapon.magazine.coerceAtMost(MOST_STRIPES)
        stripes(x, OTHER + 88f, 220f, 28f, stripes, lit(weapon, stripes), colour(weapon))
        label("${weapon.loaded}", right - 92f, OTHER + 88f, 60f, if (weapon.loaded == 0) RED else INK, RIGHT, bold = true, width = 90f)
        label("/ ${weapon.spare}", right, OTHER + 88f, 38f, if (weapon.spare == 0) RED else AMBER, RIGHT, bold = true, width = 84f)
    }

    private fun Pen.grenades(count: Int) {
        plate(RIGHT_LEFT, GRENADES, RIGHT_WIDTH, BOTTOM - GRENADES)
        val middle = (GRENADES + BOTTOM) / 2
        label("GRENADES", RIGHT_LEFT + 22f, middle + 11f, 28f, GREEN, bold = true)
        for (i in 0 until MOST_GRENADES) grenade(RIGHT_LEFT + 252f + i * 44f, middle, if (i < count) AMBER else OFF)
        label("$count", RIGHT_LEFT + RIGHT_WIDTH - 22f, middle + 22f, 62f, if (count > 0) INK else DIM, RIGHT, bold = true, width = 74f)
    }

    private fun Pen.grenade(x: Float, y: Float, color: Int) {
        box(x - 11f, y - 11f, 22f, 32f, color, 10f)
        box(x - 5f, y - 21f, 10f, 10f, color, 1f)
        line(x + 5f, y - 19f, x + 13f, y - 9f, color, 3f)
    }

    companion object {
        /** How the reader fills [Field.Points] after the weapons: BLACK_FIRE_MODE and the others in pcsx2/GamePanels/GamePanels.h. */
        const val FIRE_MODE = 14
        const val ROUNDS = 21
        const val OBJECTIVE = 27
        const val LEVEL = 43
        const val DIFFICULTY = 51
        const val COUNTS = 57
        const val PARTS = 62

        /** The kinds of secondary objectives, in the reader's order. */
        val KINDS = arrayOf("DESTRUCTION", "BLACKMAIL", "INTEL", "RECON", "ARMAMENT")

        /** The game's bar has so many stripes, and lights one as soon as he has some of it. */
        const val STRIPES = 22

        fun stripes(health: Int, most: Int): Int = if (most <= 0) 0 else ((health * STRIPES + most - 1) / most).coerceIn(0, STRIPES)

        /** How many of [stripes] are lit for the rounds in a weapon: all only when it is full, and none only when it is empty. */
        fun lit(weapon: BlackWeapon, stripes: Int): Int = when {
            weapon.loaded == 0 || weapon.magazine == 0 -> 0
            else -> (weapon.loaded * stripes / weapon.magazine).coerceAtLeast(1)
        }

        private fun colour(weapon: BlackWeapon) = if (weapon.loaded * 4 <= weapon.magazine) RED else AMBER

        /** The reader makes the pictures as large as fits into this. */
        private const val PICTURE_WIDTH = 640
        private const val PICTURE_HEIGHT = 224

        private const val MOST_KITS = 3
        private const val MOST_GRENADES = 9
        private const val MOST_STRIPES = 30

        private const val GROUND = 0xff0c0f0e.toInt()
        private const val PLATE = 0xff1b211e.toInt()
        private const val FIELD = 0xff3b4741.toInt()
        private const val RULE = 0xff4a5a51.toInt()
        private const val OFF = 0xff333d38.toInt()
        private const val DIM = 0xff9aaba2.toInt()
        private const val GREEN = 0xff7fb893.toInt()
        private const val LIGHT = 0xff4fd06f.toInt()
        private const val AMBER = 0xffe9b949.toInt()
        private const val RED = 0xffff5a48.toInt()

        /** The two columns, and where their plates begin. */
        private const val LEFT = 40f
        private const val LEFT_WIDTH = 446f
        private const val RIGHT_LEFT = 502f
        private const val RIGHT_WIDTH = 738f
        private const val CUT = 22f
        private const val GAP = 16f
        private const val TOP = 28f
        private const val MISSION = 232f
        private const val SECONDARY = 580f
        private const val HAND = 480f
        private const val OTHER = TOP + HAND + GAP
        private const val GRENADES = 678f
        private const val BOTTOM = 776f
    }
}
