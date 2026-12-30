// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.RadialGradient
import android.graphics.Shader
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import kotlin.math.floor

internal class ManhuntGauges : GameGauges() {
    override val bar = BarColours(NIGHT, PAPER, GREEN)
    override val gameFont = GameFont(
        "manhunt",
        GameFont.Rows(
            32,
            GameFont.Row(0, "!'()+,-./012345", 9, 13, 91, 96, 97, 104, 106, 112, 126, 137, 140, 143, 146, 157, 160, 164, 167, 176,
                177, 187, 190, 198, 201, 212, 215, 226, 227, 240, 243, 254),
            GameFont.Row(32, "6789:?ABCDEFGHIJ", 2, 13, 16, 26, 29, 41, 44, 56, 58, 62, 105, 115, 118, 131, 134, 146, 149, 161,
                164, 176, 179, 190, 193, 203, 206, 218, 220, 233, 236, 240, 243, 253),
            GameFont.Row(64, "KLMNOPQRSTUVWXYZ", 1, 14, 16, 26, 29, 46, 49, 61, 64, 77, 79, 91, 93, 106, 109, 123, 126, 137,
                139, 151, 154, 166, 169, 181, 184, 202, 205, 217, 220, 233, 236, 247),
            GameFont.Row(96, "abcdefghijklmnopq", 56, 66, 69, 79, 82, 91, 94, 104, 107, 117, 120, 127, 129, 139, 142, 151,
                154, 159, 162, 167, 169, 179, 182, 185, 188, 203, 206, 216, 219, 229, 231, 242, 244, 253),
            GameFont.Row(128, "rstuvwxyz", 2, 9, 12, 22, 25, 31, 34, 43, 46, 56, 59, 74, 77, 87, 89, 100, 103, 112),
        ),
        capital = 18f, base = 26f, gap = 3, space = 10, steady = true, stretch = .94f,
    )

    override fun draws(pictures: Pictures) = buildSet {
        add(Item.Health)
        add(Item.Stamina)
        if ("radar" in pictures) add(Item.Map)
        if ("weapon" in pictures) {
            add(Item.Weapon)
            add(Item.Ammunition)
        }
        if ("mantri" in pictures && POSES.all { it in pictures && "legs.$it" in pictures }) add(Item.Camouflage)
    }

    override val ofScene: Int get() = GamePanelNative.DISC_PART shl 1
    override fun stays(name: String) = name != "weapon"
    override fun needed(v: GamePanelFrame) = if (ManhuntFrame(v).weapon > 0) listOf("weapon") else emptyList()

    override fun recolour(name: String, pixels: IntArray) {
        // The weapon is a greyscale mask on opaque black.
        if (name == "weapon") for (i in pixels.indices) pixels[i] = (pixels[i] and 255) shl 24 or 0xffffff
    }

    // A fence and hoop behind the glass. They stay still when the radar turns.
    override fun Pen.ground() {
        fill(NIGHT)
        paint.shader = RED_LIGHT
        canvas.drawPaint(paint)
        paint.shader = null
        val rail = 0x504e4441
        canvas.save()
        path.rewind()
        path.moveTo(left, 25f)
        path.lineTo(530f, 320f)
        path.lineTo(510f, bottom)
        path.lineTo(left, bottom)
        path.close()
        canvas.clipPath(path)
        for (i in -24..22) {
            val x = i * 58f
            line(x, -50f, x + 720, 980f, rail, 3f)
            line(x, -50f, x - 860, 980f, rail, 3f)
        }
        canvas.restore()
        line(left, 25f, 530f, 320f, 0x825c4c48.toInt(), 16f)
        line(91f, 96f, 32f, bottom + 16, 0x725c4c48, 29f)
        path.rewind()
        path.moveTo(509f, -65f)
        path.lineTo(725f, 66f)
        path.lineTo(732f, 199f)
        path.lineTo(509f, 115f)
        path.close()
        fill(0x625e514b)
        canvas.drawPath(path, paint)
        line(597f, 135f, 595f, 62f, NIGHT, 10f)
        line(595f, 62f, 683f, 109f, NIGHT, 10f)
        line(683f, 109f, 684f, 158f, NIGHT, 10f)
        path.rewind()
        path.moveTo(637f, 172f)
        path.cubicTo(647f, 117f, 872f, 143f, 811f, 176f)
        path.cubicTo(771f, 202f, 637f, 188f, 637f, 172f)
        stroke(0xff251b1a.toInt(), 10f)
        canvas.drawPath(path, paint)
        for (i in 0..5) {
            line(654f + i * 19, 180f, 726f + i * 9, 281f, 0x514c3935, 3f)
            line(801f - i * 19, 180f, 730f - i * 9, 281f, 0x514c3935, 3f)
        }
        for (i in floor(left / 160).toInt()..(right / 160).toInt()) {
            for (j in floor(top / 160).toInt()..(bottom / 160).toInt()) {
                picture("noise", i * 160f, j * 160f, 160f, 160f, 0x56000000)
            }
        }
        for (j in floor(top / 5).toInt()..(bottom / 5).toInt()) {
            val y = j * 5f
            line(left, y, right, y, if (j % 37 == 0) 0x1debd6c9 else 0x18000000, 1.5f)
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val data = ManhuntFrame(v)
        label(if (data.level > 0) "CAM ${data.level}" else "CAM", 46f, at(70f), 62f, PAPER, width = 300f)
        if (data.title.isNotBlank()) label(data.title, 1234f, at(70f), 62f, PAPER, RIGHT, width = 840f)
        val armed = data.weapon > 0
        if (data.radar) radar(data)
        val centre = if (data.radar || armed) 1010f else 640f
        status(data, centre, data.radar && armed)
        if (armed) weapon(data)
    }

    private fun Pen.radar(data: ManhuntFrame) {
        val x = 376f
        val y = at(409f)
        val r = grow(282f, 344f)
        disc(x, y, r, 0x625c5958)
        val outer = r * 1.05f
        if (!picture("radar", x - outer, y - outer, outer * 2, outer * 2)) {
            stroke(RIM, 12f)
            canvas.drawCircle(x, y, r, paint)
        }
        if (data.noise > 0) {
            stroke((data.pulse.coerceAtMost(128) * 255 / 128 shl 24) or 0xde3831, 6f)
            canvas.drawCircle(x, y, r * data.noise / 1000, paint)
        }
        val unit = (r - 14) / 10000
        var alert = -1
        for (i in 0 until data.contacts.coerceIn(0, ManhuntFrame.CONTACTS)) {
            val px = x + data.contactX(i) * unit
            val py = y + data.contactY(i) * unit
            val mode = data.alert(i)
            if (mode == 3) {
                disc(px, py, 12f, RIM)
                continue
            }
            val alpha = data.opacity(i).coerceAtMost(100) * 255 / 100 shl 24
            if (alpha == 0) continue
            alert = maxOf(alert, mode)
            val colour = alpha or ALERTS[mode]
            if (data.rim(i)) {
                disc(px, py, 15f, alpha)
                disc(px, py, 10f, colour)
            } else {
                val floor = data.above(i)
                rotated(if (floor == 0) data.heading(i) / 10f else if (floor > 0) 0f else 180f, px, py) {
                    path.rewind()
                    path.moveTo(px, py - 24)
                    path.lineTo(px - 18, py + 19)
                    path.lineTo(px + 18, py + 19)
                    path.close()
                    stroke(alpha, 10f)
                    canvas.drawPath(path, paint)
                    fill(colour)
                    canvas.drawPath(path, paint)
                }
            }
        }
        for (i in 0 until data.goals.coerceIn(0, ManhuntFrame.GOALS)) {
            val px = x + data.right(i).coerceIn(-10000, 10000) * unit
            val py = y + data.down(i).coerceIn(-10000, 10000) * unit
            val colour = COLOURS[data.colour(i)]
            val direction = data.floor(i).coerceIn(-1, 1)
            if (direction == 0) {
                disc(px, py, 19f, RIM)
                disc(px, py, 14f, colour)
            } else {
                for (sign in listOf(-1, 1)) {
                    line(px, py - 16 * direction, px + 19 * sign, py + 11 * direction, RIM, 20f)
                    line(px, py - 16 * direction, px + 19 * sign, py + 11 * direction, colour, 11f)
                }
            }
        }
        disc(x, y, 13f, RIM)
        disc(x, y, 8f, PAPER)
        if (alert >= 0) {
            box(x - 244, at(748f) - 41, 488f, 62f, 0xcd050303.toInt(), 0f)
            label(WARNINGS[alert], x, at(753f), 48f, PAPER, CENTER, width = 462f)
        }
    }

    private fun Pen.status(data: ManhuntFrame, centre: Float, compact: Boolean) {
        val y = at(if (compact) 144f else 171f)
        val h = at(if (compact) 432f else 627f) - y
        val size = minOf(h * 1.06f, 495f)
        val pose = POSES.getOrNull(data.pose - 1)
        val shown = pose != null && pose in pictures && "legs.$pose" in pictures
        if (shown && pose != null) {
            val body = centre - if (compact) 58f else 87f
            fun image(tint: Int) {
                picture(pose, body - size / 4, y + (h - size) / 2, size / 2, size / 2, tint)
                picture("legs.$pose", body - size / 4, y + h / 2, size / 2, size / 2, tint)
            }
            image(0)
            if (data.shadow) image(0xa4001018.toInt())
            if (data.triangle) picture("mantri", body - size * .35f, y + h - 69f, 70f, 70f)
        }
        val gap = if (compact) 26f else 39f
        val mid = centre + if (!shown) 0f else if (compact) 109f else 142f
        meter(mid - gap, y, h, data.health, if (data.hurt) RED else GREEN, gap)
        meter(mid + gap, y, h, data.stamina, GOLD, gap)
        val baseline = at(if (compact) 500f else if (data.radar) 710f else 755f)
        if (data.pose > 0) {
            label(if (data.shadow) "In shadow" else "In light", centre, baseline, 45f, PAPER, CENTER)
        } else {
            label("Health", centre - 93, baseline, 36f, PAPER, CENTER, width = 168f)
            label("Stamina", centre + 93, baseline, 36f, PAPER, CENTER, width = 168f)
        }
        if (data.radar) label(if (data.sound) "Noise" else "Quiet", centre, at(if (compact) 549f else 763f), 43f, PAPER, CENTER)
    }

    private fun Pen.meter(x: Float, y: Float, h: Float, amount: Int, colour: Int, gap: Float) {
        val w = gap * 1.05f
        box(x - w / 2 - 7, y - 7, w + 14, h + 14, RIM, 12f)
        box(x - w / 2, y, w, h, 0xff363221.toInt(), 6f)
        val filled = h * amount.coerceIn(0, 1000) / 1000
        if (filled > 0) {
            box(x - w / 2, y + h - filled, w, filled, colour, 6f)
            line(x - w / 2 + 4, y + h - filled, x - w / 2 + 4, y + h, 0x21ffffff, 3f)
        }
    }

    private fun Pen.weapon(data: ManhuntFrame) {
        val compact = data.radar
        val x = if (compact) 1010f else 390f
        val w = if (compact) 406f else 620f
        val hasIcon = "weapon" in pictures
        val y = at(if (!compact) 337f else if (data.firearm) 622f else if (hasIcon) 643f else 733f)
        val h = if (compact) grow(102f, 129f) else grow(236f, 294f)
        val start = x - w / 2
        val colour = SLOTS.getOrElse(data.slot) { SLOTS[0] }
        box(start, y - h / 2, w, h, RIM, h / 2)
        box(x, y - h / 2, w / 2, h, RIM, 4f)
        box(start + 6, y - h / 2 + 6, w - 12, h - 12, colour, h / 2)
        box(x, y - h / 2 + 6, w / 2 - 6, h - 12, colour, 0f)
        val size = h * if (data.firearm) 1.0f else 1.27f
        val drawn = picture("weapon", x - size / 2, y - size / 2, size, size, PAPER)
        val caption = data.weaponName.ifBlank {
            when (data.weapon) {
                0x13 -> "Glass Shard"
                0x21 -> "Blackjack"
                0x27 -> "Revolver"
                0x38 -> "Brick"
                else -> "Weapon"
            }
        }
        val titleY = if (!drawn) y + 16 else at(if (!compact) 535f else if (data.firearm) 720f else 754f)
        label(caption, x, titleY, if (compact) 43f else 56f, PAPER, CENTER, width = w - 24)
        if (data.firearm) {
            val baseline = at(if (compact) 777f else 685f)
            val font = if (compact) 59f else 130f
            label("${data.loaded}/${data.spare}", x, baseline, font, PAPER, CENTER, width = w - 24)
        }
    }

    private companion object {
        const val NIGHT = 0xff0e0a0a.toInt()
        const val RIM = 0xff030303.toInt()
        const val PAPER = 0xffede9e4.toInt()
        const val GREEN = 0xff749737.toInt()
        const val GOLD = 0xffbaa147.toInt()
        const val RED = 0xffe74a3d.toInt()
        val RED_LIGHT = RadialGradient(1130f, 405f, 565f, intArrayOf(0xff751514.toInt(), 0xff460e0e.toInt(), NIGHT), null, Shader.TileMode.CLAMP)
        val COLOURS = intArrayOf(0xff171915.toInt(), PAPER, RED, 0xffe78425.toInt(), GOLD, GREEN, 0xff6879ff.toInt(), 0xff42c7cb.toInt())
        val SLOTS = intArrayOf(0xff263b44.toInt(), 0xff532023.toInt(), 0xff203843.toInt(), 0xff1d3214.toInt(), 0xff504612.toInt())
        val ALERTS = intArrayOf(0xf2e92a, 0xe98819, 0xe3392f)
        val WARNINGS = listOf("Hunter unaware", "Hunter suspicious", "Hunter alerted")
        val POSES = listOf("mansneak", "manrun", "manpickup", "mandrop", "mansquashst", "mansquashen", "manfollow", "manstop", "manuse", "mankick")
    }
}
