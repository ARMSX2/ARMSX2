// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.LinearGradient
import android.graphics.RadialGradient
import android.graphics.Shader
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import kotlin.math.min

internal class FinalFantasyX2Gauges : GameGauges() {
    override val bar = BarColours(PLUM, IVORY, GOLD)
    override val gameFont = GameFont(
        "type", GameFont.Table("type letters"), capital = 12f, base = 15f, gap = 2, space = 6,
        stretch = 1.18f, steady = true, scale = 3, narrowest = .66f,
        under = GameFont.Under("type", INK, .8f, .9f),
    )
    private val letters = LargerLetters(gameFont)
    override fun pictures(textures: Map<String, Bitmap>) = letters.of(textures)
    override fun draws(pictures: Pictures) =
        if ("type" in pictures && "hud" in pictures && "faces" in pictures) setOf(Item.Party) else emptySet()

    override fun Pen.ground() {
        canvas.drawColor(PLUM)
        picture("stone", left, -260f, right - left, 1280f, 0x42c3aadd)
        picture("seal", 63f, -176f, 1152f, 1152f, 0x488e80ad)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val data = FinalFantasyX2Frame(v)
        val actor = data.selected
        val grid = actor in 0 until data.members && data.nodes in 2..FinalFantasyX2Frame.SLOTS
        val help = when {
            !grid -> if ((0 until data.members).any { data.queued(it) }) "Commands in progress" else "Battle"
            data.preview -> "Preview   ${dress(data.job(data.cursor))}    HP ${data.previewHp}/${data.previewMaxHp}    MP ${data.previewMp}/${data.previewMaxMp}"
            else -> directions(data)
        }
        box(left, at(0f), right - left, 54f * tall, 0xb911091a.toInt(), 0f)
        line(left, at(2f), right, at(2f), 0xffa3c4f6.toInt(), 3f)
        line(left, at(54f), right, at(54f), GOLD)
        if (!pictures.part(canvas, "hud", 161, 33, 220, 47, 22f, at(15f), 102f, 26f * tall))
            label("Help", 24f, at(40f), 36f * tall, GOLD)
        label(help, 147f, at(40f), 40f * tall, WHITE, width = 1104f)
        box(989f, at(57f), 289f, 38f * tall, if (data.waiting) 0xbb7795ea.toInt() else 0xbbea759c.toInt())
        label(if (data.waiting) "Wait Mode" else "Active Mode", 1134f, at(88f), 34f * tall, WHITE, CENTER, width = 260f)

        val step = 314f / data.members
        for (i in 0 until data.members) row(data, i, 100f + step * i, step - 8f)

        box(8f, at(427f), 1264f, 365f * tall, INK, 35f)
        box(9f, at(422f), 1262f, 364f * tall, BRASS, 34f)
        box(13f, at(426f), 1254f, 356f * tall, STONE, 30f)
        picture("stone", 18f, at(435f), 1244f, 337f * tall, 0x327c5e42)
        line(48f, at(431f), 1232f, at(431f), 0xffe7c693.toInt())
        line(48f, at(777f), 1232f, at(777f), BRASS)
        for (x in listOf(31f, 1249f)) {
            disc(x, at(447f), 13f, BRASS)
            jewel(x, at(447f), 10f, IVORY)
        }
        if (grid) route(data) else commands(data)
    }

    private fun Pen.row(data: FinalFantasyX2Frame, i: Int, top: Float, height: Float) {
        val selected = data.selected == i
        val mid = top + height / 2
        val h = height * tall
        val y = at(top)
        val edge = if (selected) PINK else BRASS
        val shade = if (selected) 0xd595456d.toInt() else 0xd3393b26.toInt()
        fill(WHITE)
        paint.shader = LinearGradient(0f, y, 1280f, y, shade, 0x9a100e13.toInt(), Shader.TileMode.CLAMP)
        canvas.drawRect(left, y, right, y + h, paint)
        paint.shader = null
        line(left, y, right, y, edge)
        line(left, y + h, right, y + h, edge)
        val unit = data.unit(i)
        if (unit < 3) {
            val x = intArrayOf(2, 82, 168)[unit]
            val eyes = if (unit == 1) 231 else 225
            val length = (h * 74 / 222).toInt().coerceIn(29, 64)
            val start = min(eyes - length * 2 / 5, 256 - length)
            pictures.part(canvas, "faces", x, start, x + 74, start + length, 0f, y, 222f, h)
        }
        if (selected) arrow(224f, at(mid), 55f)
        label(name(data, i), 288f, at(mid - 2), 48f * tall, WHITE, width = 206f)
        label(dress(data.dress(i)), 288f, at(mid + 35), 34f * tall, IVORY, width = 206f)
        label("HP", 507f, at(mid + 14), 36f * tall, GOLD, width = 62f)
        val hp = "${data.hp(i)}/${data.maxHp(i)}"
        digits(hp, 807f, at(mid + 17), 43f * tall, 228f, data.hp(i) * 4 <= data.maxHp(i))
        label("MP", 824f, at(mid + 14), 36f * tall, MINT, width = 64f)
        digits(data.mp(i).toString(), 998f, at(mid + 17), 43f * tall, 104f)
        label(state(data, i), 1021f, at(mid - 2), 40f * tall, WHITE, width = 232f)
        val bar = at(mid + 23)
        val fraction = if (data.duration(i) > 0) data.elapsed(i).toFloat() / data.duration(i) else 0f
        val colour = if (data.casting(i)) VIOLET else GREEN
        gauge(bar, 218f, 11f, IVORY)
        gauge(bar, 214f, 9f, INK)
        if (fraction > 0) gauge(bar, 210f * fraction, 7f, colour, true)
    }

    private fun Pen.gauge(y: Float, w: Float, h: Float, colour: Int, lit: Boolean = false) {
        val x = 1037f - h * .8f
        val lean = h * .7f
        path.rewind()
        path.moveTo(x + lean, y - h)
        path.lineTo(x + lean + w, y - h)
        path.lineTo(x - lean + w, y + h)
        path.lineTo(x - lean, y + h)
        path.close()
        fill(colour)
        if (lit) paint.shader = LinearGradient(0f, y - h, 0f, y + h,
            intArrayOf(colour, WHITE, colour), null, Shader.TileMode.CLAMP)
        canvas.drawPath(path, paint)
        paint.shader = null
    }

    private fun Pen.digits(text: String, end: Float, baseline: Float, height: Float, width: Float, low: Boolean = false) {
        if ("hud" !in pictures || low) {
            label(text, end, baseline, height * 1.2f, if (low) GOLD else WHITE, RIGHT, width = width)
            return
        }
        val step = min(height * .74f, width / text.length)
        for ((i, c) in text.withIndex()) {
            val u = if (c == '/') 120 else (c - '0') * 12
            pictures.part(canvas, "hud", u, 0, u + 12, 15, end - step * (text.length - i), baseline - height * .93f, step, height)
        }
    }

    private fun Pen.arrow(x: Float, y: Float, size: Float) {
        if (pictures.part(canvas, "hud", 0, 48, 45, 70, x, y - size / 4, size, size / 2)) return
        line(x, y - size / 4, x + size * .75f, y, GOLD, 7f)
        line(x, y + size / 4, x + size * .75f, y, GOLD, 7f)
    }

    private fun Pen.jewel(x: Float, y: Float, r: Float, colour: Int) {
        fill(WHITE)
        paint.shader = RadialGradient(x - .23f * r, y - .39f * r, 1.42f * r,
            intArrayOf(WHITE, colour, INK), null, Shader.TileMode.CLAMP)
        canvas.drawCircle(x, y, r, paint)
        paint.shader = null
    }

    private fun Pen.sphere(job: Int, x: Float, y: Float, r: Float, current: Boolean, reachable: Boolean) {
        if (current) {
            disc(x, y, r + 10, 0x56ffc331)
            disc(x, y, r + 6, GOLD)
        }
        disc(x, y, r + 2, if (reachable) IVORY else INK)
        if (job == 0) {
            disc(x, y, r, 0xff282325.toInt())
            disc(x, y, r * .74f, INK)
            return
        }
        jewel(x, y, r, COLOURS.getOrElse(job) { IVORY })
        if (job in 1..14) {
            val sx = 128 + (job - 1) % 5 * 25
            val sy = (job - 1) / 5 * 25
            if (pictures.part(canvas, "jobs", sx, sy, sx + 25, sy + 25, x - .81f * r, y - .81f * r, r * 1.62f, r * 1.62f)) return
        }
        label(dress(job).take(1), x, y + 11f, 30f, WHITE, CENTER)
    }

    private fun Pen.route(data: FinalFantasyX2Frame) {
        if (!pictures.part(canvas, "hud", 0, 16, 31, 31, 65f, at(444f), 79f, 33f * tall))
            label("L1", 78f, at(474f), 35f * tall, IVORY)
        label("Spherechange", 155f, at(475f), 46f * tall, PINK, width = 460f)
        label(data.grid, 1212f, at(475f), 44f * tall, IVORY, RIGHT, width = 570f)
        val nodes = 0 until data.nodes
        val near = reachable(data)
        val minX = nodes.minOf(data::nodeX)
        val minY = nodes.minOf(data::nodeY)
        val width = nodes.maxOf(data::nodeX) - minX
        val height = nodes.maxOf(data::nodeY) - minY
        val pair = data.nodes == 2
        fun x(i: Int) = when {
            pair -> if (i == 0) 389f else 891f
            width == 0 -> 640f
            else -> 198f + (data.nodeX(i) - minX) * 884f / width
        }
        fun y(i: Int) = at(if (pair) 574f else if (height == 0) 598f else 524f + (data.nodeY(i) - minY) * 143f / height)
        val r = when {
            pair -> 72f
            data.nodes <= 6 -> 29f
            else -> 21f
        } * tall
        for (i in nodes) for (j in 0 until i) {
            if (data.paths(i) and (1 shl j) == 0) continue
            val lit = (i == data.current || (data.gate(i) != 0 && i in near)) && j in near ||
                (j == data.current || (data.gate(j) != 0 && j in near)) && i in near
            line(x(i), y(i), x(j), y(j), INK, 9f)
            line(x(i), y(i), x(j), y(j), if (lit) GOLD else BRASS, if (lit) 5f else 3f)
        }
        for (i in nodes) {
            if (data.gate(i) != 0) {
                val size = 13f * tall
                rotated(45f, x(i), y(i)) {
                    box(x(i) - size, y(i) - size, 2 * size, 2 * size, if (data.crossed(i)) GOLD else INK, 2f)
                    box(x(i) - size + 4, y(i) - size + 4, 2 * size - 8, 2 * size - 8, IVORY, 2f)
                }
                continue
            }
            val job = data.job(i)
            sphere(job, x(i), y(i), r, i == data.current, i in near)
            if (data.preview && i == data.cursor) {
                if (x(i) < 360f) rotated(180f, x(i), y(i)) { arrow(x(i) - r - 62, y(i), 58f) }
                else arrow(x(i) - r - 62, y(i), 58f)
            }
            if (pair) label(dress(job), x(i), at(694f), 42f * tall, WHITE, CENTER, width = 420f)
            else if (data.nodes <= 6 && job != 0) {
                val leftSide = x(i) < 640f
                val offset = if (leftSide) -1 else 1
                val edge = x(i) + offset * (r + if (leftSide && x(i) >= 360f && data.preview && i == data.cursor) 67f else 11f)
                label(dress(job), edge, y(i) + 11f * tall, 32f * tall, WHITE, if (leftSide) RIGHT else android.graphics.Paint.Align.LEFT,
                    width = min(183f, if (leftSide) edge - 28f else 1252f - edge))
            }
        }
        line(36f, at(715f), 1244f, at(715f), BRASS, 3f)
        val filled = nodes.count { data.job(it) != 0 }
        val used = data.visited.countOneBits()
        val caption = when {
            !data.special -> "Dresspheres"
            used == filled -> dress(15 + 3 * data.unit(data.selected)) + " ready"
            else -> dress(15 + 3 * data.unit(data.selected))
        }
        label(caption, 574f, at(762f), 40f * tall, IVORY, RIGHT, width = 490f)
        label("$used/$filled", 650f, at(762f), 40f * tall, WHITE, CENTER, width = 130f)
        for (i in 0 until filled) {
            val px = 755f + i * min(47f, 455f / filled)
            val py = at(747f)
            rotated(45f, px, py) { box(px - 10, py - 10, 20f, 20f, if (i < used) GOLD else 0xff807369.toInt(), 0f) }
        }
    }

    private fun Pen.commands(data: FinalFantasyX2Frame) {
        label("Commands", 75f, at(477f), 44f * tall, PINK)
        for (i in 0 until data.members) {
            val y = at(490f + (i + .5f) * 279f / data.members)
            sphere(data.dress(i), 111f, y, 34f * tall, false, false)
            label(state(data, i), 170f, y + 12f, 38f * tall, IVORY, width = 302f)
            val detail = data.description(i).ifEmpty { "${name(data, i)}   MP ${data.mp(i)}/${data.maxMp(i)}" }
            label(detail, 503f, y + 12f, 34f * tall, WHITE, width = 716f)
        }
    }

    // The cursor can pass through gates in one move. A dressphere or a hole ends that path.
    private fun reachable(v: FinalFantasyX2Frame): Set<Int> {
        val near = mutableSetOf<Int>()
        fun follow(node: Int) {
            for (i in 0 until v.nodes) {
                if (i == v.current || v.paths(node) and (1 shl i) == 0) continue
                if (v.gate(i) != 0) {
                    if (near.add(i)) follow(i)
                } else if (v.job(i) != 0) near.add(i)
            }
        }
        follow(v.current)
        return near
    }

    private fun directions(v: FinalFantasyX2Frame): String {
        val choices = reachable(v).filter { v.job(it) != 0 }
        if (v.special && v.visited.countOneBits() + 1 == (0 until v.nodes).count { v.job(it) != 0 }) {
            val last = choices.firstOrNull { v.visited and (1 shl it) == 0 }
            if (last != null) return "${dress(v.job(last))} makes ${dress(15 + 3 * v.unit(v.selected))} ready this battle."
        }
        return if (choices.isEmpty()) v.grid else choices.joinToString("   /   ", "Change to ") { dress(v.job(it)) }
    }

    private fun name(v: FinalFantasyX2Frame, i: Int) = NAMES.getOrNull(v.unit(i)) ?: dress(v.dress(i))
    private fun dress(job: Int) = DRESSES.getOrElse(job) { "" }
    private fun state(v: FinalFantasyX2Frame, i: Int) = when {
        v.hp(i) == 0 -> "KO"
        v.queued(i) -> v.action(i).ifEmpty { "Queued" }
        v.ready(i) -> "Ready"
        else -> "Wait"
    }

    private companion object {
        const val PLUM = 0xff493950.toInt()
        const val WHITE = 0xfffffcff.toInt()
        const val IVORY = 0xffffebd1.toInt()
        const val INK = 0xff170f18.toInt()
        const val STONE = 0xff392326.toInt()
        const val BRASS = 0xffb28f60.toInt()
        const val PINK = 0xffff95b4.toInt()
        const val MINT = 0xffa8f0cb.toInt()
        const val GOLD = 0xffffdc55.toInt()
        const val GREEN = 0xff56e52e.toInt()
        const val VIOLET = 0xffaa43fc.toInt()
        val NAMES = listOf("Yuna", "Rikku", "Paine")
        val DRESSES = listOf("Empty", "Gunner", "Gun Mage", "Alchemist", "Warrior", "Samurai", "Dark Knight",
            "Berserker", "Songstress", "Black Mage", "White Mage", "Thief", "Trainer", "Lady Luck", "Mascot",
            "Floral Fallal", "Right Pistil", "Left Pistil", "Machina Maw", "Smasher-R", "Crusher-L", "Full Throttle",
            "Dextral Wing", "Sinistral Wing")
        val COLOURS = intArrayOf(INK, 0xff17c3bb.toInt(), MINT, GOLD, 0xffd34b43.toInt(), BRASS, PLUM, GOLD,
            0xffbc62bc.toInt(), VIOLET, IVORY, 0xffe3a944.toInt(), MINT, PINK, IVORY)
    }
}
