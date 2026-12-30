// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT

internal class FinalFantasyXIIGauges : GameGauges() {
    override val bar = BarColours(NIGHT, ICE, GOLD)
    override val ofScene: Int get() = GamePanelNative.DISC_PART shl 3
    override fun stays(name: String) = name != "guest"
    override fun needed(v: GamePanelFrame) = if (FinalFantasyXIIFrame(v).scene == 13) listOf("guest") else emptyList()

    override fun recolour(name: String, pixels: IntArray) {
        if (name != "digits") return
        for (i in pixels.indices) {
            val shade = pixels[i] and 255
            val ink = if (i % 256 >= 221) {
                (minOf(shade * 4 / 3, 255) shl 16) or (shade shl 8) or (shade / 4)
            } else {
                (shade * 4 / 5 shl 16) or (shade shl 8) or minOf(shade * 9 / 8, 255)
            }
            pixels[i] = (pixels[i] and -0x1000000) or ink
        }
    }

    override fun Pen.ground() {
        canvas.drawColor(NIGHT)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val party = FinalFantasyXIIFrame(v)
        val count = party.members.coerceIn(1, FinalFantasyXIIFrame.PARTY)
        val large = count <= 2
        val start = if (large) 32f else 78f
        val pitch = (768f - start) / count
        if (!large) {
            val header = at(56f)
            label("PARTY", 40f, header, 34f, GOLD, bold = true)
            label("HP", 786f, header, 34f, GOLD, CENTER, bold = true)
            label("MP", 1144f, header, 34f, GOLD, CENTER, bold = true)
        }
        for (i in 0 until count) {
            val y = at(start + pitch * (i + .5f))
            val half = pitch * tall / 2
            val leader = i == party.leader
            if (leader) box(24f, y - half + 2, 1232f, half * 2 - 4, SELECTED, 0f)
            box(24f, y - half, 1232f, 2f, RULE, 0f)
            if (leader) box(24f, y - half, 6f, half * 2, GOLD, 0f)
            val actor = party.actor(i)
            val guest = party.guest(i)
            val portrait = when {
                guest && actor == 12 -> "guest"
                guest -> ""
                actor < 4 -> "faces"
                else -> "others"
            }
            val x = if (guest) 192 else (actor % 4) * 64
            val height = (2 * half - 22).coerceAtMost(if (large) 330f else 156f)
            val width = height * 4 / 3
            val portraitX = if (large) 272f else 146f
            val show = pictures.part(canvas, portrait, x, 0, x + 64, 48, portraitX - width / 2, y - height / 2, width, height)
            val left = if (!show) 58f else if (large) 536f else 268f
            val name = when {
                guest && actor == 12 -> "Vossler"
                guest -> "Guest"
                else -> NAMES.getOrNull(actor) ?: ""
            }
            val caption = if (large) y - half * .47f else y
            val flags = leader || guest || party.gambit(i)
            val titleY = if (flags) caption - 8 else caption + 15
            val end = if (large) 1238f else 514f
            label(name, left, titleY, if (large) 82f else 58f, ICE, bold = true, width = end - left)
            if (party.gambit(i) && !pictures.part(canvas, "digits", 221, 6, 245, 28, left, caption + 4, 48f, 44f)) {
                label("G", left, caption + 38, 38f, GOLD, bold = true)
            }
            if (leader || (guest && actor == 12)) {
                val role = if (leader) "LEADER" else "GUEST"
                val roleX = if (party.gambit(i)) left + 62 else left
                label(role, roleX, caption + 37, 28f, if (leader) GOLD else BLUE, bold = true)
            }

            val charge = party.charge(i)
            if (charge >= 0) gauge(left, caption + 52, end - left, charge / 1000f, if (charge == 1000) GOLD else LIME)
            val numbers = if (large) y + half * .49f else y
            if (large) {
                label("HP", 786f, numbers - 51, 30f, GOLD, CENTER, bold = true)
                label("MP", 1144f, numbers - 51, 30f, GOLD, CENTER, bold = true)
            }
            val hp = party.hp(i)
            val cap = party.capacity(i).coerceAtLeast(1)
            number(hp, 770f, numbers, 80f, 226f)
            label("/", 793f, numbers + 16, 42f, BLUE, CENTER)
            number(cap, 993f, numbers, 59f, 176f)
            number(party.mp(i), 1238f, numbers, 80f, 206f)
            gauge(544f, numbers + 52, 449f, hp.toFloat() / cap, if (hp * 4 <= cap) RED else GOLD)
        }
        val end = at(start + count * pitch)
        box(24f, end, 1232f, 2f, RULE, 0f)
    }

    private fun Pen.number(value: Int, end: Float, y: Float, height: Float, room: Float) {
        val digits = value.toString()
        if (pictures.widthOf("digits") == null) {
            label(digits, end, y + height * .32f, height, ICE, RIGHT, width = room)
            return
        }
        val w = minOf(room / digits.length, height * 17 / 23)
        for (i in digits.indices) {
            val src = (digits[i] - '0') * 17
            pictures.part(canvas, "digits", src, 0, src + 17, 23, end - (digits.length - i) * w, y - height / 2, w, height)
        }
    }

    private fun Pen.gauge(x: Float, y: Float, w: Float, fraction: Float, color: Int) {
        box(x, y, w, 9f, RULE, 0f)
        if (fraction > 0f) box(x, y, w * fraction, 9f, color, 0f)
    }

    private companion object {
        val NAMES = listOf("Vaan", "Ashe", "Fran", "Balthier", "Basch", "Penelo", "Reks")
        val NIGHT = 0xff0a1222.toInt()
        val SELECTED = 0xff1e3e5d.toInt()
        val ICE = 0xffe0efff.toInt()
        val BLUE = 0xffa0d1ff.toInt()
        val GOLD = 0xffffdb70.toInt()
        val LIME = 0xffb2d449.toInt()
        val RULE = 0xff36506e.toInt()
        val RED = 0xffec765c.toInt()
    }
}
