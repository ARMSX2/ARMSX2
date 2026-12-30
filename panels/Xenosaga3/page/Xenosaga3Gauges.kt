// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT

/** The field party and the human battle display. */
internal class Xenosaga3Gauges : GameGauges() {
    override val bar = BarColours(NIGHT, LILAC, CYAN)

    override fun draws(pictures: Pictures): Set<Item> =
        if ("turns" in pictures && "digits" in pictures && "letters" in pictures && (0..4).all { "faces$it" in pictures })
            setOf(Item.Turns, Item.Party)
        else emptySet()

    // The game stores W after the full stop and uses the cell after V for the party marker.
    override val gameFont = GameFont(
        "letters", GameFont.Grid("ABCDEFGHIJKLMNOPQRSTUV+XYZ/-:.W!abcdefghijklmnopqrstuvwxyz", 16, 16, 16),
        capital = 10f, base = 12f, gap = -1, space = 6, stretch = .88f,
        under = GameFont.Under("letters edge", NIGHT), narrowest = .64f,
    )

    override fun pictures(textures: Map<String, Bitmap>) = buildMap {
        putAll(textures)
        // Separate the light ink from the dark border so each value can use its status colour.
        fun type(name: String, pixels: IntArray, height: Int) {
            put("$name edge", Bitmap.createBitmap(pixels, 256, height, Bitmap.Config.ARGB_8888))
            for (i in pixels.indices) {
                val alpha = ((pixels[i] and 255) - 23).coerceAtLeast(0) * 255 / 232
                pixels[i] = (alpha shl 24) or 0xffffff
            }
            put(name, Bitmap.createBitmap(pixels, 256, height, Bitmap.Config.ARGB_8888))
        }
        val caps = textures["caps"]
        val lower = textures["lower"]
        if (caps != null && lower != null) {
            val pixels = IntArray(256 * 64)
            caps.getPixels(pixels, 0, 256, 0, 0, 256, 32)
            lower.getPixels(pixels, 256 * 32, 256, 0, 0, 256, 32)
            type("letters", pixels, 64)
        }
        textures["figures"]?.let {
            val pixels = IntArray(256 * 17)
            it.getPixels(pixels, 0, 256, 0, 32, 256, 17)
            type("digits", pixels, 17)
        }
    }

    override fun Pen.ground() {
        canvas.drawColor(NIGHT)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val data = Xenosaga3Frame(v)
        val members = data.members.coerceIn(1, Xenosaga3Frame.PARTY)
        val groups = if (members > Xenosaga3Frame.ATTACKERS) 2 else 1
        val heading = if ("roles" in pictures) 0f else 50f * tall
        val gap = 14f * tall
        val footer = if (data.etherCost > 0 || data.boostCost > 0) 84f else 0f
        val battle = data.inFight != 0
        if (battle) turns(data)
        var y = at(if (battle) 188f else 20f)
        val target = battle && data.targetIcon in 4..6
        val right = if (target) 797f else 1255f
        if (target) targetWindow(data, y, at(780f - footer) - y - 3f)
        val step = (at(780f - footer) - y - heading * groups - gap * (groups - 1)) / members
        for (i in 0 until members) {
            val front = i < Xenosaga3Frame.ATTACKERS
            if (i == 0 || i == Xenosaga3Frame.ATTACKERS) {
                if (!front) y += gap
                val count = if (front) minOf(members, Xenosaga3Frame.ATTACKERS) else members - i
                section(front, y, heading, step * count)
                y += heading
            }
            val h = step - 3f
            panel(67f, y, right - 67f, h)
            val name = name(data, i)
            if (members == 1 && !target) {
                solo(data, name, y, h)
            } else {
                val center = y + h / 2
                val size = (h * if (battle) .32f else .402f).coerceIn(32f, if (target) 42f else 75f)
                val width = minOf(if (target) 139f else 218f, (h - 5f) * .92f)
                val x = if (portrait(data.portrait(i), 70f, center, width, false)) 93f + width else 96f
                val title = y + h * (if (battle) .225f else .285f) - if (h < 62f) 3f else 0f
                badge(x + size * .44f, title, size * .9f, i == data.leader)
                val rankX = if (target) 521f else 702f
                label(name, x + size * 1.15f, title + size * .305f, size * .89f, LILAC, width = rankX - 20f - x - size * 1.15f)
                rank(data, i, rankX, title, right - rankX - 26f, size)
                val base = y + h * (if (battle) .715f else .842f) + if (h < 62f) 1f else 0f
                val split = if (target) x + (right - x) * .54f else 736f + (x - 220f) * .48f
                meter("HP", data.health(i), data.maxHealth(i), x, base, split - x - 12f, size)
                meter("EP", data.ether(i), data.maxEther(i), split + 15f, base, right - 36f - split, size)
            }
            if (battle) {
                if (i + 1 == data.actor) box(67f, y, right - 70f, 4f, CYAN, 0f)
                val limit = data.breaking(i)
                if (limit > 0) {
                    val left = if (target) 232f else if (members == 1) 104f else 310f
                    label("BL", left, y + h - 11f, 27f, CYAN, width = 70f)
                    gauge(left + 74f, y + h - 20f, right - 113f - left, 15f, data.strain(i) * 1000 / limit)
                }
            }
            y += step
        }
        val both = data.etherCost > 0 && data.boostCost > 0
        val w = if (both) 598f else 1220f
        if (data.etherCost > 0) action(34f, w, data.healing, "EP", data.etherCost)
        if (data.boostCost > 0) action(1254f - w, w, data.special, "BOOST", data.boostCost, data.element)
    }

    private fun Pen.targetWindow(data: Xenosaga3Frame, y: Float, h: Float) {
        panel(811f, y, 444f, h)
        val side = minOf(219f, h * .42f)
        enemy(data.targetIcon, 1033f - side / 2, y + h * .035f, side, side)
        label(data.targetName, 1033f, y + h * .562f, grow(44f, 51f), LILAC, CENTER, width = 405f)
        label("HP", 836f, y + h * .694f, 35f, CYAN)
        gauge(836f, y + h * .75f, 391f, 29f, data.targetHealth)
        label("BREAK", 836f, y + h * .877f, 35f, CYAN)
        gauge(836f, y + h * .932f, 391f, 29f, data.targetBreak)
    }

    private fun Pen.enemy(icon: Int, x: Float, y: Float, w: Float, h: Float) {
        val left = 64 + (icon - 4) * 26
        if (!pictures.part(canvas, "turns", left, 0, left + 26, 44, x, y, w, h))
            label("BMG"[icon - 4].toString(), x + w / 2, y + h * .68f, w * .52f, WHITE, CENTER)
    }

    private fun name(data: Xenosaga3Frame, i: Int) = buildString {
        for (j in 0 until Xenosaga3Frame.LETTERS) {
            val c = data.letter(i, j)
            if (c == 0) break
            append(c.toChar())
        }
    }

    private fun Pen.turns(data: Xenosaga3Frame) {
        val center = at(80f)
        for (i in 0 until Xenosaga3Frame.TURNS) {
            val turn = data.turn(i)
            if (turn == 0) break
            val x = 34f + 116f * i
            val active = i == 0 && turn == data.actor
            val rim = if (active) WHITE else if (i + 1 == data.targetTurn) CYAN else RIM
            box(x, at(20f), 111f, 120f * tall, rim, 0f)
            box(x + 3f, at(20f) + 3f, 105f, 120f * tall - 6f, WINDOW, 0f)
            if (turn <= Xenosaga3Frame.ATTACKERS) {
                if (!portrait(data.portrait(turn - 1), x + 4f, center, 103f, false)) {
                    val lines = name(data, turn - 1).chunked(4)
                    for ((line, text) in lines.withIndex())
                        label(text, x + 55f, center + 10f + 36f * line - 18f * (lines.size - 1),
                            30f, LILAC, CENTER, width = 102f)
                }
            } else if (turn in 4..6) {
                enemy(turn, x + 4f, at(24f), 103f, 112f * tall)
            }
            if (active && !pictures.part(canvas, "turns", 66, 48, 125, 62, x, at(144f), 111f, 27f * tall))
                label("ACT", x + 55f, at(169f), 30f, CYAN, CENTER, width = 110f)
        }
        panel(737f, at(20f), 517f, 150f * tall)
        label("BOOST", 752f, at(54f), 32f, CYAN)
        for (side in 0..1) {
            val max = data.boostMax(side)
            if (max !in 3..9) continue
            val y = at(99f + 49f * side)
            val color = if (side == 0) VIOLET else RED
            label(if (side == 0) "PLAYER" else "ENEMY", 752f, y, 32f, color, width = 158f)
            val step = 209f / max
            for (i in 0 until max) {
                val x = 921f + step * i
                box(x, y - 24f, step - 4f, 23f, NIGHT, 0f)
                val filled = (100 * (data.boost(side) - i) + data.charge(side)).coerceIn(0, 100)
                if (filled > 0) box(x, y - 24f, (step - 4f) * filled / 100f, 23f, color, 0f)
            }
            label("${data.boost(side)}/$max", 1235f, y, 39f, WHITE, RIGHT, true, 96f, DIGITS)
        }
    }

    private fun Pen.action(x: Float, w: Float, name: String, unit: String, cost: Int, element: Int = 0) {
        panel(x, at(710f), w, 70f * tall)
        val base = at(758f)
        val space = if (unit == "EP") 164f else 240f
        if (unit == "EP") {
            label("+", x + 34f, base, 46f, CYAN, CENTER, true)
        } else {
            val left = when (element) {
                1 -> 52 // Physical
                2 -> 68 // Fire
                8 -> 84 // Ice
                else -> 0
            }
            if (left > 0) pictures.part(canvas, "icons", left, 23, left + 16, 39, x + 13f, at(723f), 43f, 43f * tall)
        }
        label(name, x + 69f, base, grow(44f, 53f), LILAC, width = w - space - 82f)
        val inset = if (cost < 10) 70f else 99f
        label(unit, x + w - inset, base, grow(34f, 38f), CYAN, RIGHT, true, space - inset)
        label("$cost", x + w - 15f, base, grow(46f, 52f), WHITE, RIGHT, true, inset - 22f, DIGITS)
    }

    private fun Pen.panel(x: Float, y: Float, w: Float, h: Float) {
        box(x, y, w, h, WINDOW, 0f)
        box(x, y, w, 2f, RIM, 0f)
        box(x, y + 2f, 2f, h - 2f, RIM, 0f)
        box(x + w - 3f, y, 3f, h, NIGHT, 0f)
        box(x, y + h - 4f, w, 4f, NIGHT, 0f)
    }

    private fun Pen.section(front: Boolean, y: Float, heading: Float, height: Float) {
        val accent = if (front) RED else BLUE
        box(34f, y + heading, 23f, height - 3f, accent, 0f)
        box(34f, y + heading, 4f, height - 3f, 0x55ffffff, 0f)
        if (heading > 0f) {
            label(if (front) "ATTACKER" else "RESERVE", 35f, y + heading * .74f, 37f * tall, WHITE)
            return
        }
        val middle = y + height * .5f
        val length = minOf(height - 4f, if (front) 247f else 218f)
        rotated(90f, 45f, middle) {
            pictures.part(canvas, "roles", 174, if (front) 32 else 43, if (front) 252 else 243, if (front) 43 else 54,
                45f - length / 2, middle - 16f, length, 32f)
        }
    }

    private fun Pen.solo(data: Xenosaga3Frame, name: String, y: Float, h: Float) {
        val center = y + h * .16f
        val left = if (portrait(data.portrait(0), 70f, center, minOf(180f, h * .225f), true)) 277f else {
            badge(121f, center, 78f, true)
            198f
        }
        label(name, left, center + 32f, 96f, LILAC, bold = true, width = 758f - left)
        rank(data, 0, 779f, center, 417f, 69f)
        box(84f, y + h * .31f, 1096f, 3f, RIM, 0f)
        meter("HP", data.health(0), data.maxHealth(0), 104f, y + h * .58f, 1096f, grow(118f, 144f))
        meter("EP", data.ether(0), data.maxEther(0), 104f, y + h * .9f, 1096f, grow(118f, 144f))
    }

    private fun Pen.portrait(number: Int, x: Float, center: Float, width: Float, leader: Boolean): Boolean {
        if (number !in 1..Xenosaga3Frame.PARTY) return false
        val slot = number - 1
        val left = slot % 4 * 32
        val h = width / .92f
        if (!pictures.part(canvas, "faces${slot / 2}", left, 8, left + 32, 56, x, center - h / 2, width, h)) return false
        if (leader) {
            val size = (width * .4f).coerceIn(32f, 58f)
            badge(x + size / 2, center + (h - size) / 2, size, true)
        }
        return true
    }

    private fun Pen.badge(x: Float, y: Float, size: Float, leader: Boolean) {
        if (leader) {
            if (pictures.part(canvas, "icons", 84, 39, 98, 53, x - size / 2, y - size / 2, size, size)) return
            box(x - size / 2, y - size / 2, size, size, LILAC, 4f)
            box(x - size / 2 + 3, y - size / 2 + 3, size - 6, size - 6, 0xff40629b.toInt(), 2f)
            label("L", x, y + size * .29f, maxOf(26f, size * .82f), WHITE, CENTER, bold = true)
        } else {
            val dot = size * .22f
            for (sign in listOf(-1, 1)) {
                box(x + sign * dot * 1.5f - dot / 2, y - dot / 2, dot, dot, LILAC, 0f)
                box(x - dot / 2, y + sign * dot * 1.5f - dot / 2, dot, dot, BLUE, 0f)
            }
        }
    }

    private fun Pen.rank(data: Xenosaga3Frame, i: Int, x: Float, y: Float, w: Float, size: Float) {
        val text = size.coerceAtLeast(32f)
        label("LV", x + w * .54f, y + text * .28f, (text * .72f).coerceAtLeast(26f), CYAN, width = w * .21f)
        label("${data.level(i)}", x + w, y + text * .34f, text, VIOLET, RIGHT, true, w * .24f, DIGITS)
        gauge(x, y, w * .47f, text * .46f, data.progress(i))
    }

    internal fun healthColor(value: Int, maximum: Int) = when {
        value == 0 -> RED
        value * 4 <= maximum -> 0xffffdd54.toInt()
        else -> WHITE
    }

    private fun Pen.meter(kind: String, value: Int, maximum: Int, x: Float, y: Float, w: Float, size: Float) {
        if (maximum <= 0) return
        val color = if (kind == "HP") healthColor(value, maximum) else WHITE
        label(kind, x, y - size * .05f, (size * .71f).coerceAtLeast(26f), CYAN, width = w * .19f)
        label("$value", x + w * .55f, y, size, color, RIGHT, true, w * .35f, DIGITS)
        label("/ $maximum", x + w * .55f, y, size, WHITE, width = w * .45f, font = DIGITS)
    }

    private fun Pen.gauge(x: Float, y: Float, w: Float, h: Float, progress: Int) {
        box(x - 2f, y - h / 2 - 2f, w + 4f, h + 4f, RIM, h)
        box(x, y - h / 2, w, h, NIGHT, h)
        if (progress <= 0) return
        val filled = (w - 10f) * progress.coerceAtMost(1000) / 1000f
        if (!pictures.part(canvas, "bars", 55, 3, 94, 10, x + 5f, y - h * .42f, filled, h * .84f))
            box(x + 5f, y - h * .25f, filled, h * .5f, CYAN, h)
    }

    private companion object {
        const val NIGHT = 0xff010104.toInt()
        val DIGITS = GameFont(
            "digits", GameFont.Grid("1234567890/", 11, 13, 17), capital = 12f, base = 14f, gap = -1,
            steady = true, narrowest = .68f, under = GameFont.Under("digits edge", NIGHT),
        )
        const val WINDOW = 0xff15161e.toInt()
        const val RIM = 0xff626576.toInt()
        const val WHITE = 0xfff4f6ff.toInt()
        const val LILAC = 0xffc1b9ed.toInt()
        const val VIOLET = 0xffa6acff.toInt()
        const val CYAN = 0xff77ceca.toInt()
        const val RED = 0xffc0384d.toInt()
        const val BLUE = 0xff5863bf.toInt()
    }
}
