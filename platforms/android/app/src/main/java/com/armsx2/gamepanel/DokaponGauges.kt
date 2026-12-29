// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The current turn above the other players, in the order the game puts them on the board. */
internal class DokaponGauges : GameGauges() {
    override val bar = BarColours(SEA, PAPER, GOLD)

    override fun Pen.ground() {
        box(left, top, right - left, bottom - top, SEA, 0f)
        for (i in -12..20) {
            val x = i * 100f
            line(x, top, x + bottom - top, bottom, 0x162997cd, 65f)
            line(x, top, x - bottom + top, bottom, 0x162997cd, 65f)
        }
    }

    private fun Pen.card(x: Float, y: Float, w: Float, h: Float) {
        box(x, at(y + 5), w, h * tall, 0x9507152d.toInt(), 44f)
        box(x, at(y), w, h * tall, BROWN, 44f)
        box(x + 4, at(y) + 4, w - 8, h * tall - 8, AMBER, 40f)
        box(x + 8, at(y) + 8, w - 16, h * tall - 20, GOLD, 36f)
        box(x + 14, at(y) + 14, w - 28, h * tall - 32, PAPER, 30f)
        box(x + 31, at(y) + 16, w - 62, 5f, 0xccffffff.toInt(), 3f)
    }

    private fun Pen.face(face: Int, x: Float, y: Float, radius: Float) {
        disc(x, at(y), radius, BROWN)
        disc(x, at(y), radius - 4f, GOLD)
        disc(x, at(y), radius - 9f, SEA)
        val index = face and 255
        val sx = index % 7 * 33
        val sy = index / 7 * 39
        val r = (radius - 6f) * 0.85f
        if (!pictures.part(canvas, "face${face ushr 8}", sx, sy, sx + 32, sy + 37, x - r, at(y) - r, 2 * r, 2 * r)) {
            label("${(face ushr 8) + 1}P", x, at(y) + r * 0.33f, r, PAPER, Pen.CENTER, true)
        }
    }

    private fun Pen.caption(word: String, sx: Int, sy: Int, end: Int, x: Float, y: Float, width: Float, h: Float) {
        if (!pictures.part(canvas, "labels", sx, sy, end, sy + 15, x, at(y), width, h * tall)) {
            label(word, x + width / 2, at(y + h * 0.86f), h * tall, BROWN, Pen.CENTER, true, width)
        }
    }

    private fun Pen.health(x: Float, y: Float, w: Float, h: Float, amount: Int) {
        if (!pictures.part(canvas, "labels", 0, 226, 146, 254, x, at(y), w, h * tall)) {
            label("HP", x + w * 0.085f, at(y + h * 0.72f), 32f * tall, BROWN, Pen.CENTER, true, w * 0.16f)
            box(x + w * 0.175f, at(y + h * 0.1f), w * 0.8f, h * tall * 0.8f, BROWN, 4f)
        }
        val left = x + w * (26f / 146)
        val full = w * (110f / 146)
        val top = at(y + h * (7f / 28))
        val depth = h * tall * (9f / 28)
        box(left, top, full, depth, WELL, 0f)
        if (amount <= 0) return
        val fill = amount.coerceIn(0, 110)
        val colour = fill * 1020 / 110
        val red = (510 - colour).coerceIn(0, 255)
        val green = minOf(colour, 1020 - colour, 255)
        val blue = (colour - 510).coerceIn(0, 255)
        val width = full * fill / 110
        box(left, top, width, depth, 0xff000000.toInt() or (red shl 16) or (green shl 8) or blue, 0f)
        box(left, top, width, depth * 0.28f, 0x42ffffff, 0f)
        box(left, top + depth * 0.75f, width, depth * 0.25f, 0x49000000, 0f)
    }

    private fun Pen.calendar(v: GamePanelFrame) {
        val day = v[Field.Day]
        val flags = v[Field.Condition]
        val notice = when {
            flags and 2 != 0 -> 1
            flags and 4 != 0 -> 2
            flags and 8 != 0 -> if (day == 0) 0 else 3
            flags and 16 != 0 -> 4
            flags and 32 != 0 -> 5
            day == 0 -> 0
            day == 6 -> 6
            else -> -1
        }
        val y = if (notice < 0) 308f else 255f
        if (!pictures.part(canvas, "calendar", 0, 118, 146, 186, 54f, at(y), 348f, 154f * tall)) {
            box(54f, at(y), 348f, 154f * tall, GOLD)
            label("WEEK", 145f, at(y + 62), 34f * tall, BROWN, Pen.CENTER, true)
        }
        label(v[Field.Points].toString(), 207f, at(y + 121), 58f * tall, BROWN, Pen.RIGHT, true, 114f)
        val sx = DAY_X[day]
        val sy = DAY_Y[day]
        if (!pictures.part(canvas, "calendar", sx, sy, sx + 81, sy + 35, 224f, at(y + 41), 180f, 78f * tall)) {
            label(DAYS[day], 313f, at(y + 101), 54f * tall, SEA, Pen.CENTER, true, 160f)
        }
        if (notice >= 0) {
            val tag = NOTICES[notice]
            val w = minOf(304f, tag[2] * 4f)
            val h = w * tag[3] / tag[2]
            if (!pictures.part(
                    canvas, "shops", tag[0], tag[1], tag[0] + tag[2], tag[1] + tag[3],
                    228f - w / 2, at(462f - h / 2), w, h * tall,
                )
            ) {
                label(SHOPS[notice], 228f, at(477f), 38f * tall, BROWN, Pen.CENTER, true, 340f)
            }
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val data = v.values
        val p = Field.Points.ordinal
        val current = p + 8
        val rank = if (v[Field.Rank] == v[Field.Members]) 3 else (v[Field.Rank] - 1).coerceIn(0, 2)
        fun colour(i: Int) = when (data[p + 5] ushr (2 * i) and 3) {
            1 -> 0xff087538.toInt()
            2 -> RED
            else -> BROWN
        }

        card(24f, 20f, 1232f, 538f)
        face(data[current], 140f, 127f, grow(83f, 94f))
        caption("PLAYER", 147, 91, 196, 254f, 63f, 148f, 42f)
        if (!pictures.part(canvas, "places", RANK_X[rank], 0, RANK_X[rank] + RANK_W[rank], 31, 418f, at(46f), 118f, 76f * tall)) {
            label(PLACES[rank], 478f, at(105f), 54f * tall, RED, Pen.CENTER, true, 120f)
        }
        caption("Lv.", 213, 69, 236, 573f, 65f, 68f, 42f)
        label(v[Field.Level].toString(), 728f, at(109f), 66f * tall, BROWN, Pen.RIGHT, true, 82f)
        label(v.text(11, 11), 250f, at(196f), grow(82f, 100f), BROWN, bold = true, width = 478f)
        caption("MONEY", 197, 91, 253, 1011f, 60f, 195f, 49f)
        val money = v[Field.Money]
        label("${money}G", 1208f, at(196f), grow(77f, 94f), if (money < 0) RED else BROWN, Pen.RIGHT, true, 444f)
        line(61f, at(228f), 1219f, at(228f), AMBER, 4f)
        line(419f, at(245f), 419f, at(522f), AMBER, 3f)
        calendar(v)

        label(v[Field.Health].toString(), 792f, at(321f), grow(100f, 122f), BROWN, Pen.RIGHT, true, 299f)
        label("/", 833f, at(317f), 76f * tall, AMBER, Pen.CENTER, true)
        label(v[Field.Capacity].toString(), 1198f, at(321f), grow(100f, 122f), colour(4), Pen.RIGHT, true, 312f)
        health(446f, 334f, 772f, 92f, data[current + 2])
        for (i in 0..3) {
            val x = 445f + i * 193f
            val sx = if (i % 2 == 0) 147 else 174
            caption(STATS[i], sx, 108 + (i / 2) * 16, sx + 25, x, 464f, 70f, 42f)
            label(data[p + i + 1].toString(), x + 172f, at(506f), 64f * tall, colour(i), Pen.RIGHT, true, 98f)
        }

        val others = (v[Field.Members] - 1).coerceIn(1, 3)
        val step = 1248f / others
        for (i in 0 until others) {
            val row = current + 14 * (i + 1)
            val x = 24f + i * step
            val w = step - 16f
            card(x, 580f, w, 196f)
            val large = others == 1
            val start = x + if (large) 238f else 144f
            face(data[row], x + if (large) 122f else 81f, if (large) 677f else 650f, if (large) 80f else grow(49f, 60f))
            label(v.text(row + 3 - p, 11), start, at(646f), grow(46f, 59f), BROWN, bold = true, width = x + w - 28f - start)
            caption("Lv.", 213, 69, 236, start, 659f, 61f, 38f)
            label(data[row + 1].toString(), x + w - 35f, at(696f), 46f * tall, BROWN, Pen.RIGHT, true, 86f)
            val from = if (large) start else x + 22f
            health(from, 702f, x + w - 22f - from, 60f, data[row + 2])
        }
    }

    private companion object {
        const val BROWN = 0xff412419.toInt()
        const val RED = 0xffb63226.toInt()
        const val AMBER = 0xffdd8520.toInt()
        const val GOLD = 0xffffce50.toInt()
        const val PAPER = 0xfffff4c3.toInt()
        const val SEA = 0xff113559.toInt()
        const val WELL = 0xff37261a.toInt()
        val STATS = arrayOf("AT", "DF", "MG", "SP")
        val PLACES = arrayOf("1st", "2nd", "3rd", "Last")
        val RANK_X = intArrayOf(0, 47, 93, 136)
        val RANK_W = intArrayOf(45, 44, 41, 46)
        val DAYS = arrayOf("Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat")
        val DAY_X = intArrayOf(82, 0, 82, 164, 0, 82, 0)
        val DAY_Y = intArrayOf(72, 0, 0, 0, 36, 36, 72)
        val SHOPS = arrayOf("All Shops Closed", "Wabbit", "Chimp", "Bargain!", "Closed Temporarily", "On Strike", "Special Sale")
        val NOTICES = arrayOf(
            intArrayOf(139, 0, 62, 25), intArrayOf(194, 69, 53, 19), intArrayOf(139, 69, 55, 19),
            intArrayOf(139, 106, 62, 17), intArrayOf(139, 25, 74, 27), intArrayOf(139, 52, 70, 17), intArrayOf(139, 88, 84, 18),
        )
    }
}
