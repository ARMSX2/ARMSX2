// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.gamepanel.Pen.Companion.CENTER
import kotlin.math.min

/** The dungeon Auto-map and Analyze share the same party strip. */
internal class NocturneGauges : GameGauges() {
    override val bar = BarColours(BLACK, LILAC, VIOLET)
    override val gameFont = NocturneFont.letters
    private var drawn = emptySet<Item>()

    override fun draws(pictures: Pictures) = drawn

    override fun Pen.ground() {
        canvas.drawColor(INDIGO)
        for (i in -3..6) {
            val x = i * 96f
            line(x, bottom, x + 320f, bottom - 320f, 0x164e4f81, 4f)
            line(x, top, x + 320f, top + 320f, 0x123e4182, 4f)
        }
        box(0f, at(100f), 1280f, 490f * tall, BLACK, 0f)
        box(62f, at(100f), 1156f, 490f * tall, WINDOW, 0f)
        line(0f, at(100f), 1280f, at(100f), RULE, 2f)
        line(0f, at(590f), 1280f, at(590f), RULE, 2f)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val data = NocturneFrame(v)
        if (data.moon in 1..16) moon(data.moon - 1)
        if (data.field) {
            dungeon(data)
            if (data.player && data.radar in 1..4) radar(data)
        } else {
            turns(data)
            if (data.analyzed) analyze(data)
            else formation(data)
        }
        party(data)
        drawn = buildSet {
            if (data.moon in 1..16) add(Item.Clock)
            if (data.field) {
                if (data.location.isNotEmpty() && data.floor.isNotEmpty()) add(Item.Map)
                if (data.player && data.radar in 1..4) add(Item.Compass)
            } else {
                if (data.complete && ("meters" in pictures || (0 until NocturneFrame.PARTY).all { data.condition(it) == 0 }))
                    add(Item.Party)
                if (data.side != 0) add(Item.Turns)
            }
        }
    }

    private fun Pen.moon(phase: Int) {
        val k = min(phase, 16 - phase)
        val y = at(52f)
        pictures.part(canvas, "orbit", 0, 0, 99, 47, 36f, y - 41f, 192f, 86f)
        if (!pictures.part(canvas, "orbit", 101, 30, 126, 58, 64f, y - 37f, 54f, 54f))
            disc(91f, y - 10f, 24f, VIOLET)
        if (k > 0) pictures.part(canvas, "orbit", 99, 0, 128, 30, 59f, y - 42f, 64f, 64f)
        val ok = when (k) {
            0 -> pictures.part(canvas, "full", 50, 40, 97, 57, 121f, y - 7f, 94f, 34f)
            4 -> pictures.part(canvas, "half", 2, 46, 49, 63, 121f, y - 7f, 94f, 34f)
            8 -> pictures.part(canvas, "full", 2, 40, 48, 57, 121f, y - 7f, 92f, 34f)
            else -> pictures.part(canvas, "phase", (k - 1) * 15, 1, k * 15, 20, 125f, y - 9f, 30f, 38f) &&
                pictures.part(canvas, "phase", 105, 1, 128, 20, 155f, y - 9f, 46f, 38f)
        }
        if (!ok) {
            val name = when (k) { 0 -> "NEW"; 4 -> "HALF"; 8 -> "FULL"; else -> "$k/8" }
            label(name, 121f, y + 22f, 36f, LILAC, width = 108f)
        }
    }

    private fun Pen.dungeon(d: NocturneFrame) {
        for (y in listOf(18f, 55f, 97f)) line(674f, at(y), 1280f, at(y), RULE)
        label(d.location, 1234f, at(45f), 34f, LILAC, RIGHT, width = 710f)
        label(d.floor, 1234f, at(87f), 34f, LILAC, RIGHT, width = 710f)
        val count = d.rooms.coerceAtMost(NocturneFrame.ROOMS)
        if (count == 0) return
        val rooms = 0 until count
        var left = rooms.minOf { d.left(it) }
        var right = rooms.maxOf { d.right(it) }
        var top = rooms.minOf { d.top(it) }
        var bottom = rooms.maxOf { d.bottom(it) }
        if (d.player) {
            left = minOf(left, d.mapX)
            right = maxOf(right, d.mapX)
            top = minOf(top, d.mapY)
            bottom = maxOf(bottom, d.mapY)
        }
        val scale = minOf(.24f, 1030f / (right - left).coerceAtLeast(1), 366f * tall / (bottom - top).coerceAtLeast(1))
        fun x(value: Int) = 640f + (value - (left + right) * .5f) * scale
        fun y(value: Int) = at(345f) + (value - (top + bottom) * .5f) * scale
        // Outline all rooms before filling so connecting corridors stay open.
        for (pad in listOf(2f, 0f)) {
            for (i in rooms) {
                val w = (d.right(i) - d.left(i)) * scale
                val h = (d.bottom(i) - d.top(i)) * scale
                box(x(d.left(i)) - pad, y(d.top(i)) - pad, w + 2 * pad, h + 2 * pad,
                    if (pad > 0) DIM else ROOM, 0f)
            }
        }
        for (i in 0 until d.marks.coerceAtMost(NocturneFrame.MARKS)) {
            val mx = x(d.markX(i))
            val my = y(d.markY(i))
            val kind = d.kind(i)
            if (kind == 13 || kind == 14) {
                val long = (400f * scale).coerceIn(8f, 30f)
                val w = if (kind == 13) long else 5f
                val h = if (kind == 14) long else 5f
                box(mx - w / 2, my - h / 2, w, h, LILAC, 0f)
            } else {
                val sign = when (kind) { 1 -> "E"; 4 -> "T"; 6 -> "+"; 10 -> "!"; else -> continue }
                val ink = when (kind) { 1 -> AMBER; 10 -> RED; else -> CYAN }
                box(mx - 16f, my - 16f, 32f, 32f, BLACK, 2f)
                label(sign, mx, my + 10f, 28f, ink, CENTER)
            }
        }
        compass("N", 640f, at(108f))
        compass("S", 640f, at(582f))
        compass("W", 60f, at(345f))
        compass("E", 1220f, at(345f))
        if (d.player) {
            val px = x(d.mapX)
            val py = y(d.mapY)
            disc(px, py, 21f, 0x884932be.toInt())
            disc(px, py, 13f, VIOLET)
            rotated(d.heading.toFloat(), px, py) {
                path.rewind()
                path.moveTo(px, py - 31f)
                path.lineTo(px - 10f, py + 7f)
                path.lineTo(px + 10f, py + 7f)
                path.close()
                fill(CYAN)
                canvas.drawPath(path, paint)
            }
        }
    }

    private fun Pen.compass(letter: String, x: Float, y: Float) {
        disc(x, y, 22f, BLACK)
        label(letter, x, y + 10f, 30f, CYAN, CENTER)
    }

    private fun Pen.radar(d: NocturneFrame) {
        val color = when (d.radar) { 2 -> 0xffea40; 3 -> 0xff8a13; 4 -> 0xff215a; else -> 0x5766ff }
        val y = at(686f)
        for (i in 8 downTo 1) disc(347f, y, 11f * i, color or (((d.pulse + 24) / i / 2) shl 24))
        disc(347f, y, 10f, color or 0xff000000.toInt())
        // The outer pointer turns with the camera. The map arrow follows the hero.
        rotated(d.bearing.toFloat(), 347f, y) {
            line(337f, y - 56f, 347f, y - 72f, CYAN, 4f)
            line(357f, y - 56f, 347f, y - 72f, CYAN, 4f)
        }
    }

    private fun Pen.strip(x: Float, y: Float, end: Float, h: Float, color: Int) {
        val cut = min(h * .36f, 68f)
        path.rewind()
        path.moveTo(x + cut, y)
        path.lineTo(end, y)
        path.lineTo(end - cut, y + h)
        path.lineTo(x, y + h)
        path.close()
        fill(color)
        canvas.drawPath(path, paint)
    }

    private fun Pen.turns(data: NocturneFrame) {
        val enemy = data.side == NocturneFrame.ENEMY
        val color = if (enemy) RED else VIOLET
        val y = at(52f)
        strip(908f, at(15f), 1250f, 70f * tall, if (enemy) CRIMSON else ACTIVE)
        if (data.side == 0) {
            label("PARTY", 1083f, y + 14f, 42f, LILAC, CENTER)
        } else if ("turn" in pictures && "icons" in pictures) {
            val from = if (enemy) 44 else 65
            pictures.part(canvas, "turn", 1, from, 107, from + 20, 941f, y - 19f, 176f, 38f)
            if (enemy) pictures.part(canvas, "turn", 118, 74, 179, 94, 1122f, y - 19f, 102f, 38f)
            else pictures.part(canvas, "icons", 153, 84, 214, 104, 1122f, y - 19f, 102f, 38f)
        } else {
            label(if (enemy) "ENEMY TURN" else "PLAYER TURN", 1083f, y + 14f, 42f, color, CENTER, width = 298f)
        }
        val total = (data.full + data.flashing).coerceAtMost(NocturneFrame.ICONS)
        val step = min(92f, 640f / total.coerceAtLeast(1))
        val k = min(1.65f * tall, step / 54f)
        for (i in 0 until total) {
            val x = 900f - (i + .5f) * step
            val half = i >= data.full
            val wing = if (enemy) 1 else 36
            val head = if (enemy) 176 else 135
            if (pictures.part(canvas, "icons", wing, 36, wing + 34, 92, x - 12f * k, y - 28f * k, 34f * k, 56f * k)) {
                pictures.part(canvas, "icons", head, 2, head + 40, 35, x - 27f * k, y - 25f * k, 40f * k, 33f * k)
                if (half) disc(x, y, 6f * k, LILAC)
            } else {
                label(if (half) "½" else "◆", x, y + 11f * k, 38f * k, color, Pen.CENTER, bold = true, width = step - 6f, font = null)
            }
        }
    }

    private fun Pen.analyze(d: NocturneFrame) {
        strip(148f, at(152f), 1142f, 56f * tall, ACTIVE)
        label(if (d.level > 0) "LV  ${d.level}" else "LV  ?", 212f, at(193f), 35f, DIM)
        label(d.race, 444f, at(193f), 38f, LILAC, width = 224f)
        label(d.foe.ifEmpty { "?" }, 706f, at(193f), 48f, LILAC, width = 398f)
        line(147f, at(208f), 1141f, at(208f), RIM)
        meter(304f, at(263f), 302f, d.foeHp, d.foeMaxHp, true)
        meter(677f, at(263f), 302f, d.foeMp, d.foeMaxMp, false)
        section("ATTR", 148f)
        section("SKILL", 674f)
        val details = d.affinity.ifBlank { "?" }.split(Regex(" +(?=[A-Za-z]+:)"))
        for ((i, text) in details.take(6).withIndex()) {
            val ink = if (text.startsWith("Weak")) AMBER else LILAC
            label(text, 179f, at(375f + i * 36f), 35f, ink, width = 440f)
        }
        val skills = d.skills.coerceAtMost(NocturneFrame.SKILLS)
        if (skills == 0) label("?", 712f, at(375f), 35f, DIM)
        for (i in 0 until skills) {
            val step = min(43f, 231f / skills)
            label(d.skill(i), 712f, at(339f + step * (i + 1)), step * .89f, LILAC, width = 416f)
        }
    }

    private fun Pen.section(name: String, x: Float) {
        strip(x, at(293f), x + 456f, 40f * tall, ACTIVE)
        label(name, x + 41f, at(324f), 30f, DIM)
        line(x, at(333f), x + 466f, at(333f), RIM)
    }

    private fun name(d: NocturneFrame, i: Int) = if (i == 0) "Demi-fiend" else buildString {
        for (j in 0 until NocturneFrame.LETTERS) {
            val code = d.letter(i, j)
            if (code == 0) break
            append(code.toChar())
        }
    }.ifEmpty { "Demon" }

    // The target banner reveals only a race and name. Keep the party's learned moves until Analyze opens.
    private fun Pen.formation(d: NocturneFrame) {
        val n = d.members.coerceIn(1, NocturneFrame.PARTY)
        if (d.foe.isNotEmpty()) {
            strip(160f, at(119f), 1120f, 53f * tall, ACTIVE)
            label(d.race, 252f, at(157f), 36f, DIM, width = 276f)
            label(d.foe, 590f, at(157f), 43f, LILAC, width = 468f)
        }
        if (n == 1 && d.heroLevel > 0 && (0..4).all { d.stat(it) in 1..40 }) {
            solo(d)
            return
        }
        if ((0 until n * NocturneFrame.SKILLS).any { d.learned(it).isNotEmpty() }) {
            val w = min(440f, 1152f / n)
            val y = if (d.foe.isNotEmpty()) 227f else 184f
            for (i in 0 until n) {
                val x = 640f + (i - n / 2f) * w
                strip(x, at(y - 35f), x + w - 6f, 47f * tall, if (i == d.selected) BLUE else ACTIVE)
                label(name(d, i), x + 26f, at(y), 36f, LILAC, width = w - 58f)
                line(x, at(y + 12f), x + w - 20f, at(y + 12f), RIM)
                for (j in 0 until NocturneFrame.SKILLS) {
                    val skill = d.learned(i * NocturneFrame.SKILLS + j)
                    if (skill.isNotEmpty()) label(skill, x + 22f, at(y + 59f + 40f * j), 32f, DIM, width = w - 44f)
                }
            }
            return
        }
        for (i in 0 until n) {
            val y = at(373f + (i - (n - 1) / 2f) * 99f)
            strip(96f, y - 38f, 1196f, 76f, if (d.selected == i) BLUE else ACTIVE)
            label(name(d, i), 154f, y + 15f, 46f, LILAC, width = 315f)
            meter(505f, y + 12f, 283f, d.health(i), d.maxHealth(i), true)
            meter(842f, y + 12f, 283f, d.magic(i), d.maxMagic(i), false)
        }
    }

    private fun Pen.solo(d: NocturneFrame) {
        val y = if (d.foe.isEmpty()) 177f else 226f
        strip(147f, at(y - 40f), 1142f, 53f * tall, ACTIVE)
        label("LV  ${d.heroLevel}", 195f, at(y), 36f, DIM)
        label(name(d, 0), 422f, at(y), 42f, LILAC, width = 354f)
        line(147f, at(y + 13f), 1142f, at(y + 13f), RIM)
        meter(181f, at(y + 72f), 310f, d.health(0), d.maxHealth(0), true)
        meter(537f, at(y + 72f), 310f, d.magic(0), d.maxMagic(0), false)
        for ((i, title) in listOf("St", "Ma", "Vi", "Ag", "Lu").withIndex()) {
            val base = at(y + 141f + i * 46f)
            label(title, 181f, base, 34f, CYAN)
            label(d.stat(i).toString(), 316f, base, 36f, LILAC, RIGHT, font = NocturneFont.digits)
            for (tick in 0 until 40)
                box(342f + 10f * tick, base - 24f, 8f, 24f, if (tick < d.stat(i)) RED else TRACK, 0f)
        }
        for (i in 0 until NocturneFrame.SKILLS) {
            val text = d.learned(i)
            if (text.isNotBlank()) label(text, 817f, at(y + 119f + i * 32f), 32f, LILAC, width = 343f)
        }
    }

    private fun Pen.party(d: NocturneFrame) {
        val n = d.members.coerceIn(0, NocturneFrame.PARTY)
        for (i in 0 until n) {
            val y = at(744f - (n - i - 1) * 40f)
            strip(470f, y - 13f, 1304f, 39f * tall, if (d.selected == i) BLUE else WINDOW)
            line(510f, y - 13f, 1280f, y - 13f, RULE)
            val effect = d.condition(i)
            if (effect in 1..12) {
                val tile = if (effect == 1) 11 else effect - 2
                val sx = 1 + tile % 7 * 21
                val sy = 34 + tile / 7 * 22
                pictures.part(canvas, "meters", sx, sy, sx + 20, sy + 21, 498f, y - 12f, 36f, 38f)
            }
            label(name(d, i), 548f, y + 17f, 34f, LILAC, width = 354f)
            meter(922f, y + 14f, 143f, d.health(i), d.maxHealth(i), true, true)
            meter(1090f, y + 14f, 143f, d.magic(i), d.maxMagic(i), false, true)
        }
        if (n > 0) line(485f, at(771f), 1280f, at(771f), RIM)
    }

    private fun Pen.meter(x: Float, base: Float, w: Float, amount: Int, most: Int, health: Boolean, short: Boolean = false) {
        val accent = if (health) AMBER else VIOLET
        val ink = if (health && most > 0 && amount * 4 <= most) RED else LILAC
        label(if (health) "HP" else "MP", x, base, if (short) 26f else 29f, accent)
        if (most == 0) {
            label("?", x + w, base, 36f, DIM, RIGHT)
            return
        }
        val gap = if (short) 0f else 117f
        label(amount.toString(), x + w - gap, base, if (short) 33f else 43f, ink, RIGHT,
            width = if (short) 82f else 90f, font = NocturneFont.digits)
        if (!short) label("/ $most", x + w, base, 32f, DIM, RIGHT, width = 110f, font = NocturneFont.digits)
        val height = if (short) 4f else 7f
        val top = base + 5f
        box(x, top, w, height, TRACK, 0f)
        if (amount <= 0) return
        val length = w * amount / most
        val from = if (health) 13 else 27
        if (!pictures.part(canvas, "meters", 1, from, 51, from + 6, x, top, length, height))
            box(x, top, length, height, accent, 0f)
    }

    private companion object {
        const val BLACK = 0xff0c0b14.toInt()
        const val WINDOW = 0xec0d0d19.toInt()
        const val ACTIVE = 0xff153351.toInt()
        const val BLUE = 0xff247bb0.toInt()
        const val CRIMSON = 0xff4b182d.toInt()
        const val INDIGO = 0xff191932.toInt()
        const val ROOM = 0xff292935.toInt()
        const val CYAN = 0xff78ccff.toInt()
        const val RULE = 0xff524e72.toInt()
        const val RIM = 0xff9690db.toInt()
        const val TRACK = 0xff322d44.toInt()
        const val LILAC = 0xffe1dfff.toInt()
        const val DIM = 0xffafaed3.toInt()
        const val RED = 0xffff90aa.toInt()
        const val AMBER = 0xffffbd80.toInt()
        const val VIOLET = 0xffada5ff.toInt()
    }
}
