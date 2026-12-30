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
        plate(first, start, firstWidth, pick(188f, 240f))
        val x = first + 22f
        val low = v[Field.Health] * 100 <= v[Field.Capacity] * 19
        label("HEALTH", x, start + pick(40f, 48f), pick(28f, 36f), if (low) RED else GREEN, bold = true)
        stripes(x, start + pick(56f, 68f), firstWidth - 44f, pick(58f, 80f), STRIPES, stripes(v[Field.Health], v[Field.Capacity]), if (low) RED else LIGHT)
        label("FIRST AID", x, start + pick(162f, 208f), pick(28f, 36f), GREEN, bold = true)
        for (i in 0 until MOST_KITS) {
            cross(x + pick(214f, 246f) + i * pick(68f, 80f), start + pick(152f, 196f), pick(24f, 30f), if (i < v[Field.FirstAid]) INK else OFF)
        }
    }

    private fun Pen.cross(x: Float, y: Float, size: Float, color: Int) {
        box(x - size, y - size / 3, 2 * size, size * 2 / 3, color, 3f)
        box(x - size / 3, y - size, size * 2 / 3, 2 * size, color, 3f)
    }

    private fun Pen.mission(v: GamePanelFrame) {
        val y = pick(232f, 158f)
        plate(first, y, firstWidth, end - y)
        val x = first + 22f
        val right = first + firstWidth - 22f
        label(v.utf8(LEVEL, 8).uppercase(Locale.ROOT), x, y + pick(42f, 52f), pick(32f, 40f), INK, bold = true, width = right - x)
        label(v.utf8(DIFFICULTY, 6).uppercase(Locale.ROOT), x, y + pick(74f, 90f), pick(24f, 29f), DIM, bold = true, width = right - x)
        line(x, y + pick(90f, 110f), right, y + pick(90f, 110f), RULE, 2f)

        val primary = y + pick(126f, 154f)
        label("PRIMARY OBJECTIVE", x, primary, pick(26f, 30f), GREEN, bold = true)
        label("${v[Field.PrimaryDone]} DONE", right, primary, pick(26f, 32f), DIM, RIGHT, bold = true)
        val objective = v.utf8(OBJECTIVE, 16).uppercase(Locale.ROOT)
        val all = v.pointY(PARTS)
        if (all < 0) {
            // Between two of them, and the text says so.
            label(objective, x, primary + pick(36f, 48f), pick(24f, 28f), DIM, width = right - x)
        } else {
            val rows = wrap(objective, if (high) 4 else 3, if (high) 17 else 20)
            val step = pick(40f, 50f)
            rows.forEachIndexed { i, row -> label(row, x, primary + pick(42f, 54f) + i * step, pick(34f, 42f), INK, bold = true, width = right - x) }
            if (all > 0) label("${v.pointX(PARTS)} / $all", x, primary + pick(44f, 58f) + rows.size * step, pick(34f, 42f), AMBER, bold = true)
        }

        // The easiest difficulty has none.
        if (v[Field.SecondaryAll] == 0) return
        val enough = v[Field.SecondaryDone] >= v[Field.SecondaryWanted]
        val rest = pick(580f, 646f)
        line(x, rest - pick(34f, 42f), right, rest - pick(34f, 42f), RULE, 2f)
        label("SECONDARY", x, rest, pick(26f, 30f), GREEN, bold = true)
        label("${v[Field.SecondaryDone]} / ${v[Field.SecondaryWanted]} NEEDED", right, rest, pick(26f, 32f), if (enough) LIGHT else AMBER, RIGHT, bold = true)
        KINDS.indices.filter { v.pointY(COUNTS + it) > 0 }.forEachIndexed { i, kind ->
            val done = v.pointX(COUNTS + kind)
            val most = v.pointY(COUNTS + kind)
            val row = rest + pick(40f, 50f) + i * pick(34f, 45f)
            label(KINDS[kind], x, row, pick(26f, 34f), if (done == most) LIGHT else INK, bold = true)
            label("$done / $most", right, row, pick(28f, 38f), if (done == most) LIGHT else DIM, RIGHT, bold = true)
        }
    }

    /** A side view of a weapon in the middle of a lighter field, since many are black. False while there is none. */
    private fun Pen.gun(weapon: BlackWeapon, x: Float, y: Float, w: Float, h: Float): Boolean {
        if (weapon.picture !in pictures) return false
        box(x, y, w, h, FIELD, 4f)
        return pictures.around(canvas, weapon.picture, x + w / 2, y + h / 2, minOf((w - 20f) / PICTURE_WIDTH, (h - 16f) / PICTURE_HEIGHT))
    }

    private fun Pen.hand(v: GamePanelFrame, weapon: BlackWeapon?) {
        plate(second, start, secondWidth, hand)
        val x = second + 22f
        val right = second + secondWidth - 22f
        if (weapon == null) {
            label("NO WEAPON IN HAND", second + secondWidth / 2, start + hand / 2, pick(34f, 40f), DIM, CENTER, bold = true)
            return
        }
        label(weapon.name, x, start + pick(54f, 64f), pick(48f, 58f), INK, bold = true, width = 420f)
        label(v.utf8(ROUNDS, 6).uppercase(Locale.ROOT), right, start + pick(50f, 60f), pick(26f, 32f), DIM, RIGHT, bold = true, width = pick(250f, 230f))
        // Without its picture the bar has the room for it.
        val pictured = gun(weapon, x, start + pick(70f, 84f), right - x, pick(214f, 284f))
        val bar = if (pictured) pick(44f, 60f) else pick(200f, 270f)
        val stripes = weapon.magazine.coerceAtMost(MOST_STRIPES)
        stripes(x, start + pick(340f, 440f) - bar, right - x, bar, stripes, lit(weapon, stripes), colour(weapon))

        val low = start + pick(456f, 612f)
        label("${weapon.loaded}", x + pick(226f, 276f), low, pick(132f, 172f), if (weapon.loaded == 0) RED else INK, RIGHT, bold = true, width = pick(226f, 276f))
        label("/ ${weapon.magazine}", x + pick(240f, 292f), low, pick(46f, 58f), DIM, bold = true, width = pick(100f, 130f))
        label("RESERVE", right, low - pick(76f, 88f), pick(26f, 32f), GREEN, RIGHT, bold = true)
        label("${weapon.spare}", right, low, pick(80f, 104f), if (weapon.spare == 0) RED else AMBER, RIGHT, bold = true, width = pick(150f, 200f))

        // How it fires, and what quietens it, where there is a choice.
        val mode = v.utf8(FIRE_MODE, 7).uppercase(Locale.ROOT)
        if (mode.isNotEmpty()) chip(mode, x + pick(300f, 292f), low - pick(96f, 160f), pick(232f, 280f), INK, OFF)
        if (weapon.hasSuppressor) {
            val on = weapon.suppressed
            chip("SUPPRESSOR", x + pick(352f, 292f), low - pick(44f, 108f), pick(180f, 200f), if (on) GROUND else DIM, if (on) LIGHT else OFF)
        }
    }

    private fun Pen.chip(text: String, x: Float, y: Float, w: Float, color: Int, ground: Int) {
        box(x, y, w, 44f, ground, 6f)
        label(text, x + w / 2, y + 31f, pick(25f, 27f), color, CENTER, bold = true, width = w - 16f)
    }

    /** The weapon he does not hold. */
    private fun Pen.other(weapon: BlackWeapon?) {
        val y = start + hand + GAP
        plate(second, y, secondWidth, third - GAP - y)
        val x = second + 22f
        val right = second + secondWidth - 22f
        if (weapon == null) {
            label("NO SECOND WEAPON", second + secondWidth / 2, y + pick(78f, 110f), pick(28f, 36f), DIM, CENTER, bold = true)
            return
        }
        label(weapon.name, x, y + pick(42f, 54f), pick(34f, 42f), INK, bold = true, width = 230f)
        if (weapon.hasSuppressor) label("SUPPRESSOR", x, y + pick(72f, 94f), pick(22f, 30f), if (weapon.suppressed) LIGHT else DIM, bold = true)
        gun(weapon, x + pick(236f, 244f), y + pick(14f, 18f), pick(262f, 224f), pick(110f, 164f))
        val stripes = weapon.magazine.coerceAtMost(MOST_STRIPES)
        val low = y + pick(88f, 122f)
        stripes(x, y + pick(88f, 126f), 220f, pick(28f, 50f), stripes, lit(weapon, stripes), colour(weapon))
        label("${weapon.loaded}", right - pick(92f, 100f), low, pick(60f, 72f), if (weapon.loaded == 0) RED else INK, RIGHT, bold = true, width = 90f)
        label("/ ${weapon.spare}", right, low, pick(38f, 46f), if (weapon.spare == 0) RED else AMBER, RIGHT, bold = true, width = pick(84f, 92f))
    }

    private fun Pen.grenades(count: Int) {
        plate(second, third, secondWidth, end - third)
        val middle = (third + end) / 2
        label("GRENADES", second + 22f, middle + pick(11f, 13f), pick(28f, 35f), GREEN, bold = true)
        for (i in 0 until MOST_GRENADES) {
            val x = second + pick(252f, 236f) + i * pick(44f, 42f)
            enlarged(pick(1f, 1.25f), x, middle) { grenade(x, middle, if (i < count) AMBER else OFF) }
        }
        label("$count", second + secondWidth - 22f, middle + pick(22f, 28f), pick(62f, 80f), if (count > 0) INK else DIM, RIGHT, bold = true, width = 74f)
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

        /** Where the two columns and their plates begin and end. */
        private val Pen.first get() = pick(40f, 30f)
        private val Pen.firstWidth get() = pick(446f, 500f)
        private val Pen.second get() = pick(502f, 546f)
        private val Pen.secondWidth get() = pick(738f, 704f)
        private const val CUT = 22f
        private const val GAP = 16f
        private val Pen.start get() = pick(28f, -98f)

        /** The height of the plate for the weapon in his hand, and where that for the grenades begins. */
        private val Pen.hand get() = pick(480f, 638f)
        private val Pen.third get() = pick(678f, 784f)
        private val Pen.end get() = pick(776f, 898f)
    }
}
