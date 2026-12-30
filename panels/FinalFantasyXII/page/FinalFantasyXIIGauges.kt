// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.RadialGradient
import android.graphics.Shader
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import kotlin.math.min

internal class FinalFantasyXIIGauges : GameGauges() {
    override val bar = BarColours(NIGHT, ICE, GOLD)
    override val gameFont = GameFont(
        "type", GameFont.Table("type letters"), capital = 17f, base = 20f, gap = 1, space = 6,
        stretch = 1.12f, narrowest = .58f, under = GameFont.Under("type", BLACK, 1f, 1f),
    )
    private var drawn = emptySet<Item>()
    override fun draws(pictures: Pictures) = drawn

    override val ofScene: Int get() = (GamePanelNative.DISC_PART shl 2) or (GamePanelNative.DISC_PART shl 7)
    override fun stays(name: String) = name != "guest" && name != "map"
    override fun needed(v: GamePanelFrame): List<String> {
        val data = FinalFantasyXIIFrame(v)
        return when {
            data.mapWidth > 0 -> listOf("map")
            data.battle && data.scene == 13 -> listOf("guest")
            else -> emptyList()
        }
    }

    override fun recolour(name: String, pixels: IntArray) {
        when (name) {
            "digits" -> for (i in pixels.indices) {
                val shade = pixels[i] and 255
                val ink = if (i % 256 >= 221) {
                    (min(shade * 4 / 3, 255) shl 16) or (shade shl 8) or (shade / 4)
                } else {
                    shade * 0x10101
                }
                pixels[i] = (pixels[i] and -0x1000000) or ink
            }
            "map" -> for (i in pixels.indices) {
                val c = pixels[i]
                // The navigation palette draws black in the transparent margins.
                pixels[i] = when (val green = (c shr 8) and 255) {
                    0 -> 0
                    in 1..110 -> NIGHT + green * 0x40
                    else -> c
                }
            }
            "medallion" -> for (i in pixels.indices) {
                pixels[i] = (pixels[i] and 0xffffff) or ((pixels[i] ushr 27) shl 24)
            }
        }
    }

    override fun Pen.ground() {
        fill(BROWN)
        paint.shader = RadialGradient(
            625f, at(390f), 820f, intArrayOf(0xff965522.toInt(), 0xff633515.toInt(), BROWN), null, Shader.TileMode.CLAMP,
        )
        canvas.drawPaint(paint)
        paint.shader = null
        for (x in listOf(132f, 1172f)) {
            val y = at(if (x < 600) 429f else 248f)
            pictures.part(canvas, "medallion", 198, 0, 256, 58, x - 295, y - 295, 590f, 590f)
            for (radius in listOf(289f, 294f, 313f)) {
                stroke(0x52301b0c, 3f)
                canvas.drawCircle(x, y, radius, paint)
            }
            for (i in 0 until 32) rotated(11.25f * i, x, y) {
                line(x, y - 295f, x, y - 311f, 0x52301b0c, 3f)
            }
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val data = FinalFantasyXIIFrame(v)
        val log = if (data.battle) {
            gambits(data)
            true
        } else field(data)
        drawn = buildSet {
            if (!data.battle && data.plainParty) add(Item.Party)
            if (log && data.completeLog && data.message(0).isNotEmpty() &&
                (0..1).all { data.message(it).length <= if (data.battle) 54 else 26 }) add(Item.Goal)
        }
    }

    private fun Pen.heading(title: String, x: Float, y: Float, end: Float) {
        label(title, x, y, 34f, ICE)
        line(x, y + 8, end, y + 8, BLACK, 4f)
        line(x, y + 6, end, y + 6, SILVER)
    }

    private fun Pen.field(data: FinalFantasyXIIFrame): Boolean {
        heading("A R E A   M A P", 30f, at(38f), 1248f)
        label(data.area, 32f, at(106f), 52f, ICE, width = 350f)
        label(data.room, 32f, at(157f), 44f, GOLD, width = 350f)
        val mapped = map(data)
        if (mapped) {
            label("N", 1226f, at(92f), 36f, ICE, CENTER)
            if (data.message(0).isNotEmpty()) {
                box(20f, at(394f), 372f, 178f * tall, NIGHT, 10f)
                heading("B A T T L E   L O G", 34f, at(437f), 378f)
                for (i in 0..1) label(data.message(i), 36f, at(495f + 48f * i), 34f, ICE, width = 342f)
            }
        }
        val start = if (mapped) 614f else 208f
        val count = data.members.coerceIn(1, FinalFantasyXIIFrame.PARTY)
        val pitch = min((792f - start) / count, if (mapped) 68f else 165f)
        box(left, at(start), right - left, bottom - at(start), NIGHT, 0f)
        line(left, at(start), right, at(start), STEEL, 4f)
        for (i in 0 until count) {
            val middle = at(start + pitch * (i + .5f))
            val size = min(pitch * tall * .76f, 56f)
            val base = middle + size * .32f
            val h = size * .98f
            val y = middle + size * .46f
            if (i == data.leader) pointer(62f, middle, 12f, 90f)
            if (data.gambit(i)) emblem(88f, middle, size)
            label(name(data, i), 166f, base, size, ICE, width = 244f)
            label("HP", 454f, base, size * .83f, ICE)
            number(data.hp(i), 685f, middle, h, 154f)
            label("/", 707f, base, size * .82f, ICE, CENTER)
            number(data.capacity(i), 876f, middle, h * .87f, 155f)
            label("MP", 946f, base, size * .83f, ICE)
            number(data.mp(i), 1184f, middle, h, 148f)
            line(134f, y, 1215f, y, STEEL)
            gauge(166f, y - 2, 710f, data.hp(i), data.capacity(i), GOLD, 3f)
            gauge(946f, y - 2, 238f, data.mp(i), data.maxMp(i), CYAN, 3f)
        }
        return mapped
    }

    private fun Pen.map(data: FinalFantasyXIIFrame): Boolean {
        val w = data.mapWidth
        val h = data.mapHeight
        if (w !in 128..512 || h !in 16..512 || pictures.widthOf("map") != w || pictures.heightOf("map") != h) return false
        val columns = w / 16
        val cells = (0 until columns * (h / 16)).filter { (data.explored(it / 32) and (1 shl (it % 32))) != 0 }
        if (cells.isEmpty()) return false
        val x0 = cells.minOf { it % columns }
        val y0 = cells.minOf { it / columns }
        val across = cells.maxOf { it % columns } + 1 - x0
        val down = cells.maxOf { it / columns } + 1 - y0
        val step = min(784f / across, 520f * tall / down)
        val x = 790f - (x0 + across / 2f) * step
        val y = at(332f) - (y0 + down / 2f) * step
        for (cell in cells) {
            val col = cell % columns
            val row = cell / columns
            pictures.part(
                canvas, "map", col * 16, row * 16, col * 16 + 16, row * 16 + 16,
                x + col * step, y + row * step, step + .5f, step + .5f,
            )
        }
        val px = x + data.mapX * step / 256
        val py = y + data.mapY * step / 256
        disc(px, py, 22f, BLACK)
        stroke(ORANGE, 5f)
        canvas.drawCircle(px, py, 22f, paint)
        stroke(GOLD, 2f)
        canvas.drawCircle(px, py, 22f, paint)
        pointer(px, py, 13f, data.facing.toFloat())
        return true
    }

    private fun Pen.pointer(x: Float, y: Float, size: Float, degrees: Float) = rotated(degrees, x, y) {
        path.rewind()
        path.moveTo(x, y - size * 1.22f)
        path.lineTo(x + size, y + size * .8f)
        path.lineTo(x - size, y + size * .8f)
        path.close()
        stroke(BLACK, 4f)
        canvas.drawPath(path, paint)
        fill(GOLD)
        canvas.drawPath(path, paint)
    }

    private fun Pen.gambits(data: FinalFantasyXIIFrame) {
        val i = data.leader.coerceIn(0, FinalFantasyXIIFrame.PARTY - 1)
        val actor = data.actor(i)
        val portrait = when {
            data.guest(i) && actor == 12 -> "guest"
            data.guest(i) -> ""
            actor < 4 -> "faces"
            else -> "others"
        }
        val src = (actor % 4) * 64 + if (actor == 12) 192 else 0
        pictures.part(canvas, portrait, src, 0, src + 64, 48, 0f, top, 326f, at(244f) - top)
        heading("G A M B I T S", 972f, at(50f), 1240f)
        val enabled = data.gambit(i)
        if (enabled) emblem(360f, at(118f), 55f)
        label(name(data, i), if (enabled) 442f else 360f, at(136f), 60f, ICE, width = 430f)
        if (!enabled) label("OFF", 1240f, at(132f), 36f, SILVER, RIGHT)
        val y = at(188f)
        label("HP", 365f, y + 12, 38f, ICE)
        number(data.hp(i), 606f, y, 52f, 156f)
        label("/", 629f, y + 14, 39f, ICE, CENTER)
        number(data.capacity(i), 792f, y, 44f, 146f)
        label("MP", 885f, y + 12, 38f, ICE)
        number(data.mp(i), 1104f, y, 52f, 143f)
        gauge(365f, at(218f), 430f, data.hp(i), data.capacity(i), LIME, 12f)
        gauge(885f, at(218f), 331f, data.mp(i), data.maxMp(i), CYAN, 12f)

        val rules = (0 until FinalFantasyXIIFrame.RULES).filter { data.targetId(it) != 0 }
        val split = rules.size > 6
        val rows = if (split) (rules.size + 1) / 2 else rules.size
        val pitch = min(90f, 365f / rows.coerceAtLeast(1))
        val first = 436f - pitch * rows / 2
        if (rules.isEmpty()) label("No gambits to show", 640f, at(448f), 48f, ICE, CENTER)
        for ((row, rule) in rules.withIndex()) {
            val on = enabled && data.enabled and (1 shl rule) != 0
            val middle = at(first + pitch * (row % rows + .5f))
            val height = pitch * tall * .89f
            val size = min(height * .71f, if (split) 34f else 52f)
            val base = middle + size * .32f
            val ally = data.targetId(rule) >= 0x6075
            if (split) {
                val x = 16f + 630f * (row / rows)
                bevel(x, middle, 618f, height, STEEL, NIGHT)
                bevel(x + 87, middle, 309f, height - 4, if (ally) BLUE else ROSE, if (ally) OCEAN else WINE)
                label(if (on) "ON" else "OFF", x + 43, middle + 9f, 27f, if (on) GOLD else SILVER, CENTER)
                label(data.condition(rule).ifBlank { "?" }, x + 98, base, size, ICE, width = 286f)
                pointer(x + 410, middle, 8f, 90f)
                label(data.command(rule).ifBlank { "?" }, x + 432, base, size, ICE, width = 175f)
                continue
            }
            bevel(66f, middle, 1150f, height, STEEL, NIGHT)
            bevel(201f, middle, 479f, height - 4, if (ally) BLUE else ROSE, if (ally) OCEAN else WINE)
            bevel(90f, middle, 94f, height * .7f, if (on) GOLD else STEEL, if (on) BRASS else NIGHT)
            label(if (on) "ON" else "OFF", 137f, middle + size * .23f, size * .69f, ICE, CENTER)
            label(data.condition(rule).ifBlank { "?" }, 226f, base, size, ICE, width = 434f)
            pointer(706f, middle, min(height * .23f, 13f), 90f)
            val icon = when (data.actionId(rule)) {
                0x96 -> 0
                0xa9 -> 9
                else -> -1
            }
            if (icon >= 0) {
                val top = if (icon == 0) 0 else 40
                pictures.part(canvas, "icons", icon * 19, top, icon * 19 + 19, top + 20, 786 - size / 2, middle - size / 2, size, size)
            }
            label(data.command(rule).ifBlank { "?" }, 836f, base, size, ICE, width = 350f)
        }

        box(left, at(634f), right - left, bottom - at(634f), NIGHT, 0f)
        heading("B A T T L E   L O G", 34f, at(670f), 1242f)
        for (row in 0..1) {
            val text = data.message(row)
            if (text.isNotEmpty()) label(text, 40f, at(724f + row * 52f), 44f, ICE, width = 1194f)
        }
    }

    private fun Pen.bevel(x: Float, y: Float, width: Float, height: Float, light: Int, dark: Int) {
        val radius = min(14f, height / 4)
        val top = y - height / 2
        box(x, top, width, height, BLACK, radius)
        box(x + 1, top + 1, width - 2, height - 3, SILVER, radius)
        fill(light)
        paint.shader = LinearGradient(0f, top, 0f, top + height, light, dark, Shader.TileMode.CLAMP)
        canvas.drawRoundRect(x + 2, top + 3, x + width - 2, top + height - 3, radius, radius, paint)
        paint.shader = null
    }

    private fun Pen.emblem(x: Float, middle: Float, size: Float) {
        if (!pictures.part(canvas, "digits", 221, 6, 245, 28, x, middle - size / 2, size * 1.15f, size)) {
            label("G", x, middle + size * .31f, size, GOLD)
        }
    }

    private fun name(data: FinalFantasyXIIFrame, i: Int): String = when {
        data.guest(i) && data.actor(i) == 12 -> "Vossler"
        data.guest(i) -> "Guest"
        else -> NAMES.getOrNull(data.actor(i)) ?: ""
    }

    private fun Pen.number(value: Int, end: Float, y: Float, height: Float, room: Float) {
        val digits = value.toString()
        if (pictures.widthOf("digits") == null) {
            label(digits, end, y + height * .32f, height, ICE, RIGHT, width = room)
            return
        }
        val w = min(room / digits.length, height * 17 / 23)
        for (i in digits.indices) {
            val src = (digits[i] - '0') * 17
            pictures.part(canvas, "digits", src, 0, src + 17, 23, end - (digits.length - i) * w, y - height / 2, w, height)
        }
    }

    private fun Pen.gauge(x: Float, y: Float, w: Float, value: Int, max: Int, color: Int, h: Float) {
        if (max <= 0) return
        if (h > 4f) {
            box(x - 3, y - 3, w + 6, h + 6, BLACK, 5f)
            box(x - 2, y - 2, w + 4, h + 4, SILVER, 4f)
        }
        box(x, y, w, h, STEEL, 2f)
        if (value > 0) box(x, y, w * value / max, h, color, 2f)
    }

    private companion object {
        val NAMES = listOf("Vaan", "Ashe", "Fran", "Balthier", "Basch", "Penelo", "Reks")
        val BLACK = 0xff05090e.toInt()
        val NIGHT = 0xff0b1428.toInt()
        val ICE = 0xfff5f7ff.toInt()
        val SILVER = 0xffb0c3d2.toInt()
        val BROWN = 0xff281509.toInt()
        val GOLD = 0xffffd346.toInt()
        val BRASS = 0xff80420c.toInt()
        val ORANGE = 0xfff07703.toInt()
        val LIME = 0xffb2d449.toInt()
        val CYAN = 0xff43cdff.toInt()
        val BLUE = 0xff4281b7.toInt()
        val OCEAN = 0xff0c2a4b.toInt()
        val ROSE = 0xffb45f62.toInt()
        val WINE = 0xff44161f.toInt()
        val STEEL = 0xff36506e.toInt()
    }
}
