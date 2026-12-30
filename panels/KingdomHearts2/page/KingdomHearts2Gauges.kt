// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.i18n.I18n
import kotlin.math.cos
import kotlin.math.min
import kotlin.math.sin

/**
 * Kingdom Hearts II: the room's map with the keyblade where the player is, and the game's own gauges of Sora and his friends,
 * larger. In a fight the game puts the map away, and the gauges take the whole page.
 */
internal class KingdomHearts2Gauges : GameGauges() {
    /** Whether the map shows only what is near the player. */
    private var near = false
    private var health = -1
    private var hurtUntil = 0L
    private var hurt = false

    /** Where the player is on the map. */
    private class Spot(v: GamePanelFrame) {
        val east = KingdomHearts2Frame(v).east
        val north = KingdomHearts2Frame(v).north
        val facing = KingdomHearts2Frame(v).facing.toFloat()
    }

    /**
     * Where he was when the game last had its map, and when that was. It puts the map away as soon as enemies are near, which can
     * be for a moment only. So the page keeps it a little longer, and is not turned over each time.
     */
    private var last: Spot? = null
    private var lastAt = 0L

    /** The map and the faces, which are the first of the game's pictures in memory. */
    override val changing get() = (GamePanelNative.DISC_PART shl 1) or (GamePanelNative.DISC_PART shl 2)

    /** The faces are mostly the same in the next room, and the game's own gauges would be there until they are found again. */
    override val ofScene get() = changing
    override fun stays(name: String): Boolean = name != "area" && name != "land" && name != "extent"

    override fun painted(v: GamePanelFrame): Int = KingdomHearts2Frame(v).room * 31 + KingdomHearts2Frame(v).face

    override val bar = BarColours(GROUND, INK, GOLD)

    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        val gauges = "arc" in pictures
        if (gauges && "sora0" in pictures) {
            add(Item.Health)
            add(Item.Magic)
            add(Item.Energy)
        }
        if (gauges && ("friend0" in pictures || "friend1" in pictures)) add(Item.Party)
        if ("area" in pictures) add(Item.Map)
    }

    /** His face shows it for a moment when he is hit. */
    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        val panel = KingdomHearts2Frame(v)
        val mapped = last != null
        if (panel.radar != 0) {
            last = Spot(v)
            lastAt = now
        } else if (now - lastAt >= KEEPS_MAP_MS) last = null
        if (health >= 0 && panel.health < health) hurtUntil = now + 700
        health = panel.health
        val before = hurt
        hurt = now < hurtUntil
        return hurt != before || (mapped && last == null)
    }

    override fun reset() {
        last = null
        health = -1
        hurtUntil = 0
        hurt = false
    }

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = KingdomHearts2Frame(v)
        val spot = if (panel.radar != 0) Spot(v) else last
        val exploring = spot != null
        if (spot != null) map(spot)
        val x = if (exploring) pick(960f, 990f) else 640f
        val name = WORLDS.getOrElse(panel.world) { "" }
        label(name, x, pick(76f, -44f), if (exploring) pick(50f, 54f) else 60f, INK, CENTER, bold = true, width = if (exploring) pick(560f, 500f) else 1100f)
        val friends = panel.members.coerceIn(0, 2)
        val size = if (exploring) pick(4.3f, 4.8f) else pick(5f, 6.4f)
        for (i in 0 until friends) {
            val apart = if (exploring) pick(280f, 250f) else pick(270f, 320f)
            val middle = if (exploring) x else pick(285f, 330f)
            friend(v, i, middle + (i - (friends - 1) / 2f) * apart, if (exploring) pick(206f, 140f) else pick(236f, 160f), size)
        }
        if (exploring) sora(v, pick(1090f, 1108f), if (friends == 0) pick(446f, 420f) else pick(576f, 600f), pick(3.3f, 3f)) else sora(v, 880f, pick(546f, 640f), pick(5f, 5.6f))
    }

    // ---- The map ----

    private fun Pen.map(spot: Spot) {
        val top = pick(24f, -98f)
        val bottom = pick(776f, 898f)
        val right = pick(650f, 710f)
        box(LEFT, top, right - LEFT, bottom - top, EDGE, 10f)
        onTap(LEFT, top, right - LEFT, bottom - top) { near = !near }
        canvas.save()
        canvas.clipRect(LEFT + 5f, top + 5f, right - 5f, bottom - 5f)
        if (!picture("land", LEFT, top, right - LEFT, bottom - top)) box(LEFT, top, right - LEFT, bottom - top, LAND, 0f)
        // The middle of the room on the picture, and its size.
        val extent = pictures.numbers("extent") ?: floatArrayOf(0f, 0f, 200f, 200f)
        val whole = min((right - LEFT - 60f) / extent[2], (bottom - top - 110f) / extent[3]).coerceAtMost(8f)
        val k = if (near) (whole * 2f).coerceAtLeast(5f) else whole
        val east = spot.east * k / 10
        val south = -spot.north * k / 10
        val x = (LEFT + right) / 2 - if (near) east else extent[0] * k
        val y = (top + bottom) / 2 - if (near) south else extent[1] * k
        pictures.around(canvas, "area", x, y, k)
        canvas.save()
        canvas.rotate(spot.facing, x + east, y + south)
        if (!picture("key", x + east - 22f, y + south - 32f, 44f, 64f)) disc(x + east, y + south, 14f, GOLD)
        canvas.restore()
        label(I18n.get("secondScreen.gauges.tapZoom"), LEFT + 26f, bottom - 26f, pick(26f, 28f), INK, width = 300f)
        canvas.restore()
    }

    // ---- The gauges. Their places are in the pixels of the game's sheet, from the middle of the ring, and k units large. ----

    /**
     * A part of a ring made of a [quarter] that reaches from the left to the top. Degrees go clockwise from the left. Without the
     * picture it is plain, [radius] pixels wide on the outside.
     */
    private fun Pen.ring(quarter: String, x: Float, y: Float, k: Float, side: Float, from: Float, to: Float, plain: Int, tint: Int = 0) {
        for (i in 0..5) {
            val start = maxOf(from, i * 90f)
            val end = min(to, i * 90f + 90f)
            if (end <= start) continue
            // Quarters that go on into the next one overlap a little, or a line would show between them.
            val over = if (end < to) 1f else 0f
            canvas.save()
            path.rewind()
            path.moveTo(x, y)
            for (step in 0..6) {
                val turn = Math.toRadians((start + (end + over - start) * step / 6).toDouble())
                path.lineTo(x - cos(turn).toFloat() * side * k * 1.1f, y - sin(turn).toFloat() * side * k * 1.1f)
            }
            path.close()
            canvas.clipPath(path)
            canvas.rotate(i * 90f, x, y)
            if (over > 0f) canvas.translate(k * .1f, k * .1f)
            if (!picture(quarter, x - side * k, y - side * k, side * k, side * k, tint)) {
                stroke(plain, side * k * .3f)
                canvas.drawCircle(x, y, side * k * .85f, paint)
            }
            canvas.restore()
        }
    }

    private fun Pen.sora(v: GamePanelFrame, x: Float, y: Float, k: Float) {
        val panel = KingdomHearts2Frame(v)
        val low = panel.health * 4 <= panel.capacity
        val shown = panel.shown
        disc(x, y, 31f * k, DARK)
        if (shown and HEALTH != 0) health(v, x, y, k, low)
        if (shown and MAGIC != 0) magic(v, x, y, k)
        if (panel.changed != 0) drive(v, x, y, k)
        val face = if (hurt) "sora1" else if (low) "sora2" else "sora0"
        picture(face, x - 34f * k, y - 56f * k, 66f * k, 89f * k)
    }

    /** Three quarters of the ring are 60 points. What is more goes on to the left along the bottom. */
    private fun Pen.health(v: GamePanelFrame, x: Float, y: Float, k: Float, low: Boolean) {
        val panel = KingdomHearts2Frame(v)
        val most = panel.capacity
        val left = panel.health
        ring("arcBack", x, y, k, 44f, 0f, min(most, 60) * 4.5f, BACK, if (low) DANGER else 0)
        ring("arc", x, y, k, 42f, 0f, min(left, 60) * 4.5f, GREEN)
        if (most <= 60) return
        val each = min(2.9f, 118f / (most - 60))
        box(x - (most - 60) * each * k - k, y + 33f * k, (most - 60) * each * k + k, 11f * k, if (low) DANGER else BLACK, 0f)
        if (left > 60 && !picture("tail", x - (left - 60) * each * k, y + 34f * k, (left - 60) * each * k, 9f * k)) {
            box(x - (left - 60) * each * k, y + 34f * k, (left - 60) * each * k, 9f * k, GREEN, 0f)
        }
    }

    private fun Pen.magic(v: GamePanelFrame, x: Float, y: Float, k: Float) {
        val panel = KingdomHearts2Frame(v)
        val right = x - 40f * k
        val length = 82f * k
        val top = y + 22f * k
        box(right - length - k, top, length + 2 * k, 9f * k, BLACK, k)
        val charging = panel.charging
        if (charging > 0) {
            box(right - length, top + k, length, 7f * k, SPENT, 0f)
            box(right - length * charging / 1000, top + k, length * charging / 1000, 7f * k, PINK, 0f)
        } else {
            val part = length * panel.magic / panel.magicCap.coerceAtLeast(1)
            if (part > 0 && !picture("mpFill", right - part, top + k, part, 7f * k)) box(right - part, top + k, part, 7f * k, BLUE, 0f)
        }
        picture(if (charging > 0) "mpLow" else "mp", x - 40f * k, y + 20f * k, 24f * k, 12f * k)
    }

    /** The drive he has gathered, or the time that is left of a form or of a friend he has called. */
    private fun Pen.drive(v: GamePanelFrame, x: Float, y: Float, k: Float) {
        val panel = KingdomHearts2Frame(v)
        val normal = panel.changed == 1
        val top = y - 3f * k
        val left = x - 83f * k
        when (panel.changed) {
            1 -> picture("drive", left - 38f * k, top, 38f * k, 23f * k)
            2 -> picture("form", left - 38f * k, top + 10f * k, 38f * k, 12f * k)
            else -> picture("summon", left - 38f * k, top + 10f * k, 38f * k, 12f * k)
        }
        val full = panel.condition != 0
        val part = if (full) 1f else panel.energy / 1000f
        if (!picture(if (normal) "drivePlate" else "formPlate", left, top, 65f * k, 23f * k)) box(left, top + 9f * k, 48f * k, 10f * k, BACK, 0f)
        canvas.save()
        canvas.clipRect(left, top, left + 48f * k * part, top + 23f * k)
        if (!picture(if (normal) "driveFill" else "formFill", left, top + k, 48f * k, 18f * k)) box(left, top + 10f * k, 48f * k, 8f * k, GOLD, 0f)
        canvas.restore()
        val number = panel.level.coerceIn(0, 9)
        picture((if (normal) "n" else "f") + number, left + 45f * k, top + k, DIGITS[number] * k, 19f * k)
        if (normal && full) picture("max", left + 7f * k, top + 5f * k, 33f * k, 13f * k)
    }

    /** A friend's ring: health on the left and magic on the right, both from the bottom up. */
    private fun Pen.friend(v: GamePanelFrame, index: Int, x: Float, y: Float, k: Float) {
        val panel = KingdomHearts2Frame(v)
        val health = panel.friendHealth(index).toFloat() / panel.friendCapacity(index).coerceAtLeast(1)
        val magic = panel.friendMagic(index).toFloat() / panel.friendMagicCap(index).coerceAtLeast(1)
        val number = panel.friendNumber(index)
        disc(x, y, 16f * k, DARK)
        ring("ringBack", x, y, k, 22f, 0f, 360f, BACK)
        ring("ringHealth", x, y, k, 21f, 270f, 270f + 180f * health, GREEN)
        ring("ringMagic", x, y, k, 21f, 270f - 180f * magic, 270f, BLUE)
        val side = 36f * k
        picture(if (health > 0) "friend$number" else "down$number", x - side / 2, y - side / 2, side, side)
    }

    private companion object {
        const val HEALTH = 1
        const val MAGIC = 2
        const val LEFT = 30f
        const val KEEPS_MAP_MS = 1000L

        /** How wide the digits of the drive gauge are. */
        val DIGITS = floatArrayOf(17f, 13f, 19f, 18f, 18f, 18f, 18f, 16f, 19f, 19f)

        /** By their numbers in the game. */
        val WORLDS = arrayOf(
            "", "", "Twilight Town", "", "Hollow Bastion", "Beast's Castle", "Olympus Coliseum", "Agrabah", "The Land of Dragons",
            "100 Acre Wood", "Pride Lands", "Atlantica", "Disney Castle", "Timeless River", "Halloween Town", "", "Port Royal",
            "Space Paranoids", "The World That Never Was",
        )

        const val GROUND = 0xff10183a.toInt()
        const val EDGE = 0xff8b93b8.toInt()
        const val LAND = 0xff241c2a.toInt()
        const val DARK = 0xff1b2144.toInt()
        const val INK = 0xffe8ecff.toInt()
        const val GOLD = 0xffffc83c.toInt()
        const val BLACK = 0xff08090f.toInt()
        const val BACK = 0xff2a2a2e.toInt()
        const val DANGER = 0xffa01414.toInt()
        const val GREEN = 0xff6ad61c.toInt()
        const val BLUE = 0xff1c78f0.toInt()
        const val SPENT = 0xff5c0a18.toInt()
        const val PINK = 0xffff50d8.toInt()
    }
}
