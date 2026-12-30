// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import kotlin.math.min

/**
 * Magna Carta: Tears of Blood. On the way: the name of the place and the money, the party with the faces, health, level and experience
 * of the game's own menu, its small map and the chi of the eight elements. In a fight: the gauges for leadership of both sides, those
 * who fight, and the chi.
 */
internal class MagnaGauges : GameGauges() {
    override fun stays(name: String): Boolean = name != "map"

    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        add(Item.Party)
        if ("lights" in pictures) add(Item.Energy)
        if ("map" in pictures) add(Item.Map)
    }

    override val bar = BarColours(GROUND, TEXT, GOLD)

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
        // It goes on from the panel's bar to the page.
        val side = right - left
        picture("wall", left, 400f - side / 2, side, side)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val members = List(v[Field.Members].coerceAtMost(MEMBERS)) { Member(v.values[Field.Points.ordinal + it * MEMBER], v.values[Field.Points.ordinal + it * MEMBER + 1]) }
        if (v[Field.InFight] != 0) fight(v, members.filter { it.fights }) else walk(v, members)
    }

    /** One of the party, as the reader packs it. */
    private class Member(who: Int, health: Int) {
        val who = who and 0xff
        val level = who shr 8 and 0xff
        val gained = who shr 16 and 0xff
        val fights = who and FIGHTS != 0
        val health = health and 0xffff
        val most = (health ushr 16).coerceAtLeast(1)
    }

    // ---- On the way ----------------------------------------------------------------------------------------------------

    private fun Pen.walk(v: GamePanelFrame, members: List<Member>) {
        val y0 = at(16f)
        val y1 = at(784f)
        val head = grow(84f, 100f)
        val low = grow(128f, 160f)
        val base = y0 + head * .72f
        val money = write(LETTERS, "${v[Field.Money]} Sid", EDGE, base, 58f * tall, TEXT, RIGHT, 420f)
        sign(COINS, EDGE - money - 74f * tall, y0 + head * .5f - 30f * tall, 63f * tall, 57f * tall)
        write(LETTERS, v.text(TEXT_AT, TEXT_SIZE), LEFT, base, 74f * tall, GOLD, width = EDGE - LEFT - money - 110f * tall)
        val chi = v[Field.MagnaChi] != -1
        if (chi) chi(v, y1 - low, low)

        val fighters = members.filter { it.fights }
        val others = members.filter { !it.fights }
        val top = y0 + head + 6f
        val rows = (others.size + 3) / 4
        val small = grow(96f, 116f)
        val end = y1 - (if (chi) low + GAP else 0f) - rows * (small + GAP)
        val map = v[Field.Scene] > 0
        val wide = if (map) PLATE else EDGE - LEFT
        val slots = fighters.size.coerceIn(2, 3)
        val high = (end - top - (slots - 1) * GAP) / slots
        fighters.forEachIndexed { i, member -> plate(member, LEFT, top + i * (high + GAP), wide, high) }
        if (map) map(v, LEFT + PLATE + GAP, top, EDGE - LEFT - PLATE - GAP, end - top)
        val w = (EDGE - LEFT - 3 * GAP) / 4
        others.forEachIndexed { i, member -> small(member, LEFT + i % 4 * (w + GAP), end + GAP + i / 4 * (small + GAP), w, small) }
    }

    /** One who fights, as in the game's menu: brown, with the face at the right. */
    private fun Pen.plate(member: Member, x: Float, y: Float, w: Float, h: Float) {
        back(x, y, w, h, 0)
        val face = min(h * FACE_WIDE / FACE_HIGH, w * .4f)
        face(member.who, x + w - face, y + h - face * FACE_HIGH / FACE_WIDE, face)
        val left = x + 26f
        val room = w - face - 40f
        write(LETTERS, NAMES.getOrElse(member.who) { "" }, left, y + h * .27f, min(h * .27f, 64f), TEXT, width = room)
        val line = y + h * .56f
        sign(HP, left, line - 34f, 58f, 36f)
        write(LETTERS, "${member.health}/${member.most}", left + room, line, min(h * .27f, 64f), color(member), RIGHT, room - 70f)
        gauge(left, line + h * .05f, room, h * .075f, member)
        val base = y + h * .88f
        sign(LV, left, base - 32f, 58f, 32f)
        write(LETTERS, "${member.level}", left + 70f, base, min(h * .22f, 52f), TEXT)
        val exp = min(room - 250f, 290f)
        sign(EXP, left + room - exp - 90f, base - 32f, 82f, 32f)
        steps(member.gained, left + room - exp, base - 34f, exp, 38f)
    }

    /** One who does not fight now. */
    private fun Pen.small(member: Member, x: Float, y: Float, w: Float, h: Float) {
        back(x, y, w, h, 1)
        val face = h * FACE_WIDE / FACE_HIGH
        face(member.who, x + w - face, y, face)
        val room = w - face - 26f
        write(LETTERS, NAMES.getOrElse(member.who) { "" }, x + 18f, y + h * .36f, 38f, TEXT, width = room)
        gauge(x + 18f, y + h * .46f, room, 9f, member)
        sign(LV, x + 18f, y + h * .88f - 26f, 47f, 26f)
        write(LETTERS, "${member.level}", x + 74f, y + h * .88f, 40f, TEXT)
    }

    private fun Pen.back(x: Float, y: Float, w: Float, h: Float, row: Int) {
        if (!pictures.part(canvas, "plates", 0, row * (PLATES_HIGH + 2) * 4, PLATES_WIDE * 4, (row * (PLATES_HIGH + 2) + PLATES_HIGH) * 4, x, y, w, h))
            box(x, y, w, h, if (row == 0) BROWN else GREY, 4f)
    }

    private fun Pen.face(who: Int, x: Float, y: Float, w: Float) {
        pictures.cell(canvas, "faces", who.coerceIn(0, FACES - 1), FACES, FACE_WIDE * 3, FACE_HIGH * 3, x, y, w, w * FACE_HIGH / FACE_WIDE)
    }

    private fun Pen.gauge(x: Float, y: Float, w: Float, h: Float, member: Member) {
        box(x, y, w, h, EMPTY, 0f)
        box(x, y, w * member.health.coerceAtMost(member.most) / member.most, h, color(member).takeIf { it != TEXT } ?: HEALTH, 0f)
    }

    private fun color(member: Member) = if (member.health * 4 <= member.most) RED else TEXT

    /** The ten lights of the game for the way to the next level. */
    private fun Pen.steps(percent: Int, x: Float, y: Float, w: Float, h: Float) {
        sign(DARK, x, y, w, h)
        val lit = (percent / 10).coerceIn(0, 10) * 6
        if (lit > 0) sign(intArrayOf(LIT[0], LIT[1], lit, LIT[3]), x, y, w * lit / LIT[2], h)
    }

    /** A part of the game's picture of signs, by its place there. */
    private fun Pen.sign(part: IntArray, x: Float, y: Float, w: Float, h: Float, color: Int = 0) =
        pictures.part(canvas, "signs", part[0] * 3, part[1] * 3, (part[0] + part[2]) * 3, (part[1] + part[3]) * 3, x, y, w, h, color)

    // ---- The chi -------------------------------------------------------------------------------------------------------

    /** The eight elements in the order of the game, each with its light: there are four, from nothing to the most. */
    private fun Pen.chi(v: GamePanelFrame, y: Float, h: Float) {
        box(LEFT, y, EDGE - LEFT, h, SHADE, 6f)
        val w = (EDGE - LEFT) / ORDER.size
        ORDER.forEachIndexed { i, element ->
            val there = v[Field.MagnaChi] ushr element * 4 and 15
            val light = when { there >= 6 -> FULL; there >= 4 -> MUCH; there >= 2 -> SOME; else -> NONE }
            val side = min(h, w - 6f)
            element(element, light, LEFT + (i + .5f) * w - side / 2, y + (h - side) / 2, side)
        }
    }

    /** The letter of an element on one of its lights, as large as the game has them to each other. */
    private fun Pen.element(element: Int, light: IntArray, x: Float, y: Float, side: Float) {
        val w = side * light[2] / FULL[2]
        val h = side * light[3] / FULL[2]
        pictures.part(canvas, "lights", light[0], light[1], light[0] + light[2], light[1] + light[3], x + (side - w) / 2, y + (side - h) / 2, w, h)
        val letter = side * .5f
        sign(intArrayOf(25 * (ORDER.size - 1 - element), 79, 24, 20), x + side / 2 - letter * .6f, y + (side - letter) / 2, letter * 1.2f, letter)
    }

    // ---- The map -------------------------------------------------------------------------------------------------------

    /** What the game's small map shows: as much of its picture around the player, turned in the same way. */
    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        box(x, y, w, h, SHADE, 6f)
        val turn = v[Field.MagnaTurn]
        val lying = turn % 2 == 0
        val across = if (lying) SEEN else SEEN_HIGH
        val down = if (lying) SEEN_HIGH else SEEN
        val u = v[Field.East] / 16f
        val t = v[Field.North] / 16f
        val from = (u - across / 2).coerceIn(0f, SIDE - 1 - across)
        val over = (t - down / 2).coerceIn(0f, SIDE - 1 - down)
        val k = min(w / (SEEN + SIGN), h / (SEEN_HIGH + SIGN))
        canvas.save()
        canvas.translate(x + w / 2, y + h / 2)
        canvas.rotate(turn * 90f)
        canvas.scale(k, k)
        canvas.translate(-from - across / 2, -over - down / 2)
        canvas.save()
        canvas.clipRect(from, over, from + across, over + down)
        picture("map", 0f, 0f, SIDE, SIDE)
        canvas.restore()
        for (i in 0 until v[Field.Nearby].coerceAtMost(MARKS)) {
            val place = v.values[Field.Points.ordinal + MARK_AT + i * 2]
            val kind = v.values[Field.Points.ordinal + MARK_AT + i * 2 + 1]
            val mark = KINDS.getOrNull(kind and 0xff) ?: continue
            val markX = (place shr 16) / 16f
            val markY = place.toShort() / 16f
            if (markX in from..from + across && markY in over..over + down) mark(mark, markX, markY, if (kind and 0xff == DOOR) (kind shr 8).toFloat() else -turn * 90f)
        }
        mark(PLAYER, u, t, v[Field.Facing].toFloat())
        canvas.restore()
    }

    private fun Pen.mark(part: IntArray, x: Float, y: Float, degrees: Float) {
        canvas.save()
        canvas.rotate(degrees, x, y)
        // The game draws a sign as large as it is on a map that is twice as large as its picture.
        sign(part, x - part[2] / 4f, y - part[3] / 4f, part[2] / 2f, part[3] / 2f)
        canvas.restore()
    }

    // ---- A fight -------------------------------------------------------------------------------------------------------

    private fun Pen.fight(v: GamePanelFrame, fighters: List<Member>) {
        val y0 = at(16f)
        val y1 = at(784f)
        val lead = grow(136f, 170f)
        val low = grow(128f, 160f)
        leadership(v, y0, lead)
        chi(v, y1 - low, low)
        val top = y0 + lead + GAP
        val slots = fighters.size.coerceIn(2, 3)
        val high = (y1 - low - top - slots * GAP) / slots
        fighters.forEachIndexed { i, member -> fighter(v, member, Field.Points.ordinal + FIGHTER_AT + i * FIGHTER, top + i * (high + GAP), high) }
    }

    /** One who fights: health at the left, and at the right the style and the skill that comes next, with its element and its buttons. */
    private fun Pen.fighter(v: GamePanelFrame, member: Member, at: Int, y: Float, h: Float) {
        val skill = v.values[at]
        if (skill and CHOSEN != 0) box(LEFT - 6f, y - 5f, EDGE - LEFT + 12f, h + 10f, GOLD, 6f)
        back(LEFT, y, EDGE - LEFT, h, 0)
        val face = min(h * FACE_WIDE / FACE_HIGH, 250f)
        face(member.who, EDGE - face, y + h - face * FACE_HIGH / FACE_WIDE, face)
        val left = LEFT + 26f
        val large = min(h * .3f, 72f)
        write(LETTERS, NAMES.getOrElse(member.who) { "" }, left, y + h * .32f, min(h * .27f, 60f), TEXT, width = 480f)
        val base = y + h * .7f
        sign(HP, left, base - 36f, 58f, 36f)
        write(LETTERS, "${member.health}/${member.most}", left + 480f, base, large, color(member), RIGHT, 410f)
        gauge(left, y + h * .79f, 480f, h * .09f, member)

        val middle = left + 520f
        val room = EDGE - face - middle - 6f
        write(LETTERS, v.text(at - Field.Points.ordinal + 1 + NAME, NAME), middle, y + h * .32f, min(h * .22f, 46f), GOLD, width = room)
        val element = (skill and 15) - 1
        if (element !in 0 until ORDER.size) return
        val side = min(h * .34f, 78f)
        element(element, MUCH, middle, y + h * .57f - side / 2, side)
        write(LETTERS, v.text(at - Field.Points.ordinal + 1, NAME), middle + side + 8f, y + h * .63f, min(h * .24f, 52f), TEXT, width = room - side - 8f)
        if (skill and KNOWN == 0) return
        val button = min(h * .23f, 56f)
        for (i in 0..2) sign(if (skill shr 4 + i and 1 != 0) CROSS else CIRCLE, middle + side + 8f + i * (button + 10f), y + h * .71f, button, button)
    }

    /** The two gauges of the game, the enemy's with its end at the right. The marks show what one turn takes. */
    private fun Pen.leadership(v: GamePanelFrame, y: Float, h: Float) {
        box(LEFT, y, EDGE - LEFT, h, SHADE, 6f)
        val wide = EDGE - LEFT - 84f - 24f
        for ((i, one) in listOf(Triple(Field.MagnaFoeLead, Field.MagnaFoeLeadCost, THEIRS), Triple(Field.MagnaLead, Field.MagnaLeadCost, OURS)).withIndex()) {
            val (value, cost, color) = one
            val top = y + h * (.14f + i * .42f)
            val high = h * .24f
            val x = LEFT + 84f
            write(LETTERS, if (i == 0) "E" else "P", LEFT + 24f, top + high * .5f + 20f, 60f, TEXT)
            box(x, top, wide, high, EMPTY, 0f)
            val long = wide * v[value].coerceIn(0, 1000) / 1000
            box(if (i == 0) x + wide - long else x, top, long, high, color, 0f)
            if (v[cost] > 20) {
                for (at in v[cost]..1000 step v[cost]) box((if (i == 0) x + wide - wide * at / 1000 else x + wide * at / 1000) - 3f, top - 6f, 6f, high + 12f, GOLD, 0f)
            }
        }
    }

    internal companion object {
        // MAGNA_LETTERS, 24 to a row.
        val LETTERS = RoadLettering(
            "letters", " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~", 24, 72, 78, top = 12, base = 60,
            gap = 2, space = 18, loose = true,
        )

        /** By the number that the game gives everybody. */
        private val NAMES = listOf("Calintz", "Reith", "", "", "Azel", "Raul", "Rianna", "Haren", "Eonis", "Justina", "Maya", "Chris", "Serina")
        const val MEMBERS = 11
        const val MEMBER = 2
        const val FIGHTS = 1 shl 24
        const val TEXT_AT = 22
        const val TEXT_SIZE = 6
        const val MARK_AT = 28
        const val MARKS = 18
        const val FIGHTER_AT = MARK_AT
        const val FIGHTER = 11
        const val NAME = 5
        const val KNOWN = 1 shl 7
        const val CHOSEN = 1 shl 8

        // Faces and plates in dots of the game's pictures.
        const val FACES = 13
        const val FACE_WIDE = 79
        const val FACE_HIGH = 68
        private const val PLATES_WIDE = 137
        private const val PLATES_HIGH = 35

        // Parts of the picture "signs": left, top, width and height.
        private val HP = intArrayOf(1, 102, 21, 13)
        private val LV = intArrayOf(26, 103, 20, 11)
        private val EXP = intArrayOf(220, 86, 31, 12)
        private val DARK = intArrayOf(193, 221, 61, 10)
        private val LIT = intArrayOf(193, 211, 61, 10)
        private val COINS = intArrayOf(199, 78, 21, 19)
        private val CROSS = intArrayOf(122, 0, 21, 20)
        private val CIRCLE = intArrayOf(143, 0, 21, 20)
        private val PLAYER = intArrayOf(118, 99, 14, 20)

        /** The signs on the map, by the numbers of the game. */
        private val KINDS = listOf(
            intArrayOf(147, 101, 7, 7), intArrayOf(90, 103, 12, 12), intArrayOf(136, 101, 8, 8), intArrayOf(137, 111, 5, 5), intArrayOf(186, 168, 11, 11),
            intArrayOf(75, 103, 14, 14), intArrayOf(103, 103, 12, 12), intArrayOf(147, 110, 8, 8), intArrayOf(198, 168, 8, 8),
        )
        private const val DOOR = 5

        /** From left to right as the game has them. */
        private val ORDER = listOf(7, 1, 3, 0, 6, 5, 2, 4)

        // Parts of the picture "lights".
        private val NONE = intArrayOf(90, 0, 36, 36)
        private val SOME = intArrayOf(90, 36, 36, 36)
        private val MUCH = intArrayOf(90, 72, 36, 36)
        private val FULL = intArrayOf(0, 1, 44, 48)

        // The map: how large its picture is, and how much of it the game shows.
        private const val SIDE = 128f
        private const val SEEN = 73f
        private const val SEEN_HIGH = 54f
        private const val SIGN = 8f // so that a sign on the edge is whole

        private const val LEFT = 24f
        private const val EDGE = 1256f
        private const val GAP = 12f
        private const val PLATE = 640f

        private const val GROUND = 0xff0d0b09.toInt()
        private const val SHADE = 0xa0050403.toInt()
        private const val TEXT = 0xfff6f1e6.toInt()
        private const val GOLD = 0xffe8c078.toInt()
        private const val HEALTH = 0xffe89a3c.toInt()
        private const val RED = 0xffff5038.toInt()
        private const val EMPTY = 0xff2a231c.toInt()
        private const val BROWN = 0xff5c4526.toInt()
        private const val GREY = 0xff33312e.toInt()
        private const val OURS = 0xffe8b838.toInt()
        private const val THEIRS = 0xffd05030.toInt()
    }
}
