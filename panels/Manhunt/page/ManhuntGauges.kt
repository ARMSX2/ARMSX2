// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import kotlin.math.floor
import kotlin.math.sqrt

internal class ManhuntGauges : GameGauges() {
    override val bar = BarColours(NIGHT, PAPER, GREEN)

    // The first picture is the weapon currently in hand.
    override val ofScene: Int get() = GamePanelNative.DISC_PART shl 1
    override fun stays(name: String) = name != "weapon"
    override fun needed(v: GamePanelFrame) = if (ManhuntFrame(v).weapon > 0) listOf("weapon") else emptyList()

    override fun recolour(name: String, pixels: IntArray) {
        // The weapon is a greyscale mask on opaque black.
        if (name == "weapon") for (i in pixels.indices) pixels[i] = (pixels[i] and 255) shl 24 or 0xffffff
    }

    override fun Pen.ground() {
        canvas.drawColor(NIGHT)
        for (row in floor(top / 6).toInt()..(bottom / 6).toInt()) line(left, row * 6f, right, row * 6f, 0x0afff9ce)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val data = ManhuntFrame(v)
        val armed = data.weapon > 0
        if (data.radar) objectives(data)
        if (armed) weapon(data)
        val side = !data.radar && !armed
        status(data, if (side) 640f else 1000f, if (data.radar && armed) 370f else 38f, side)
    }

    private fun Pen.objectives(data: ManhuntFrame) {
        val x = 389f
        val y = at(423f)
        val r = grow(336f, 364f)
        label("OBJECTIVES", 46f, at(60f), 36f, PAPER, bold = true)
        line(311f, at(48f), 754f, at(48f), RULE, 3f)
        disc(x, y, r + 5, RIM)
        disc(x, y, r, GLASS)
        for (i in -59..59) {
            val dy = i * r / 60
            val half = sqrt(r * r - dy * dy)
            line(x - half, y + dy, x + half, y + dy, 0x16000000)
        }
        picture("radar", x - r, y - r, r * 2, r * 2)
        disc(x, y, 16f, RIM)
        disc(x, y, 10f, PAPER)
        for (i in 0 until data.goals.coerceIn(0, ManhuntFrame.GOALS)) {
            val px = x + data.right(i).coerceIn(-10000, 10000) * (r - 18) / 10000
            val py = y + data.down(i).coerceIn(-10000, 10000) * (r - 18) / 10000
            val colour = COLOURS[data.colour(i)]
            val direction = data.floor(i).coerceIn(-1, 1)
            if (direction == 0) {
                disc(px, py, 24f, RIM)
                disc(px, py, 17f, colour)
            } else {
                for (sign in listOf(-1, 1)) {
                    line(px, py - 16 * direction, px + 19 * sign, py + 11 * direction, RIM, 20f)
                    line(px, py - 16 * direction, px + 19 * sign, py + 11 * direction, colour, 11f)
                }
            }
        }
    }

    private fun Pen.weapon(data: ManhuntFrame) {
        val compact = data.radar
        val x = if (compact) 1000f else 390f
        val w = if (compact) 456f else 684f
        val y = at(if (compact) 142f else if (data.firearm) 309f else 400f)
        val size = if (compact) 227f * tall else grow(505f, 616f)
        val h = size * .71f
        box(x - w / 2, y - h / 2, w, h, RIM, h / 2)
        box(x - w / 2 + 5, y - h / 2 + 5, w - 10, h - 10, SLOT, h / 2)
        val drawn = picture("weapon", x - size / 2, y - size / 2, size, size, PAPER)
        val caption = when (data.weapon) {
            0x13 -> "SHARD"
            0x21 -> "BAT"
            0x27 -> "REVOLVER"
            0x38 -> "BRICK"
            else -> "WEAPON"
        }
        if (!drawn) label(caption, x, y + 20, 58f, PAPER, CENTER, bold = true, width = w - 64)
        if (data.firearm) {
            val baseline = at(if (compact) 329f else 739f)
            val font = if (compact) 88f else 152f
            val gap = w * .066f
            val room = w * .42f
            label(data.loaded.toString(), x - gap, baseline, font, GREEN, RIGHT, bold = true, width = room)
            label("/", x, baseline, font * .86f, PAPER, CENTER, bold = true)
            label(data.spare.toString(), x + gap, baseline, font, PAPER, bold = true, width = room)
        } else if (drawn) {
            label(caption, x, at(if (compact) 312f else 744f), 42f, PAPER, CENTER, bold = true)
        }
    }

    private fun Pen.status(data: ManhuntFrame, centre: Float, start: Float, alone: Boolean) {
        val y = at(start)
        val h = at(692f) - y
        val size = minOf(h, if (alone) 720f else 386f)
        val pose = POSES.getOrNull(data.pose - 1)
        val body = centre - if (alone) 245f else 143f
        val shown = pose != null && pose in pictures && "legs.$pose" in pictures
        if (shown && pose != null) {
            picture(pose, body - size / 4, y + (h - size) / 2, size / 2, size / 2)
            picture("legs.$pose", body - size / 4, y + h / 2, size / 2, size / 2)
        }
        if (shown && data.triangle) picture("mantri", body - size * .31f, y + (h + size) / 2 - 70, 70f, 70f)
        val mid = centre + if (!shown) 0f else if (alone) 170f else 99f
        val gap = if (alone) 127f else if (shown) 75f else 107f
        meter(mid - gap, y, h, data.health, GREEN, "HEALTH")
        meter(mid + gap, y, h, data.stamina, GOLD, "STAMINA")
    }

    private fun Pen.meter(x: Float, y: Float, h: Float, amount: Int, colour: Int, caption: String) {
        val w = grow(55f, 66f)
        box(x - w / 2 - 5, y - 5, w + 10, h + 10, RIM, 17f)
        box(x - w / 2, y, w, h, 0xff33372a.toInt(), 11f)
        val filled = h * amount.coerceIn(0, 1000) / 1000
        if (filled > 0) {
            box(x - w / 2, y + h - filled, w, filled, colour, 7f)
            line(x - w / 2 + 8, y + h - filled, x - w / 2 + 8, y + h, 0x40ffffff, 4f)
        }
        label(caption, x, at(757f), 30f, colour, CENTER, bold = true, width = 142f)
    }

    private companion object {
        val NIGHT = 0xff131612.toInt()
        val RIM = 0xff050706.toInt()
        val GLASS = 0xff52534d.toInt()
        val SLOT = 0xff263b44.toInt()
        val PAPER = 0xffe7e6cf.toInt()
        val GREEN = 0xffa3c863.toInt()
        val GOLD = 0xffd6c873.toInt()
        val RULE = 0xff646651.toInt()
        val COLOURS = intArrayOf(
            0xff171915.toInt(), PAPER, 0xffef463e.toInt(), 0xffe78425.toInt(),
            GOLD, GREEN, 0xff6879ff.toInt(), 0xff42c7cb.toInt(),
        )
        val POSES = listOf("mansneak", "manrun", "manpickup", "mandrop", "mansquashst", "mansquashen", "manfollow", "manstop", "manuse", "mankick")
    }
}
