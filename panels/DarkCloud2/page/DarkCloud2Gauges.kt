// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT

/** The dungeon map and bag can be browsed without changing the upper screen. */
internal class DarkCloud2Gauges : GameGauges() {
    override val bar = BarColours(LEATHER, IVORY, BRASS)
    private var page = 0
    private var cursor = -1
    private var showBag = false
    private var follow = false

    override fun reset() {
        page = 0
        cursor = -1
        showBag = false
        follow = false
    }

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        val data = DarkCloud2Frame(v)
        val next = data.cursor
        if (data.across == 0 || cursor != next) showBag = next >= 0
        if (data.across == 0) follow = false
        if (next == cursor) return false
        cursor = next
        if (next in 0 until DarkCloud2Frame.SLOTS) page = next / PER_PAGE
        return true
    }

    override fun Pen.ground() {
        canvas.drawColor(LEATHER)
        if (pictures.part(canvas, "leather", 0, 0, 700, 512, -160f, -220f, 1600f, 1170f)) return
        for (r in 435 downTo 405 step 15) {
            disc(158f, 404f, r.toFloat(), SHADOW)
            disc(158f, 404f, r - 4f, BRONZE)
            disc(158f, 404f, r - 9f, LEATHER)
        }
        disc(158f, 404f, 375f, BRONZE)
        disc(158f, 404f, 369f, PLUM)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val bag = DarkCloud2Frame(v)
        val hasMap = bag.across in 1..20 && bag.down in 1..20
        if (hasMap && !showBag) {
            floorMap(bag)
            return
        }
        val slots = (bag.rows * DarkCloud2Frame.COLUMNS).coerceIn(1, DarkCloud2Frame.SLOTS)
        val pages = (slots + PER_PAGE - 1) / PER_PAGE
        page = page.coerceIn(0, pages - 1)
        val start = page * PER_PAGE
        val end = minOf(start + PER_PAGE, slots)
        val names = v.text(GamePanelFrame.POINT_COUNT, bag.nameWords.coerceIn(0, GamePanelFrame.CROWD_COUNT)).split('\n')

        box(20f, at(17f), 214f, 102f * tall, SHADOW, 50f)
        box(24f, at(21f), 206f, 94f * tall, BRONZE, 47f)
        box(28f, at(25f), 198f, 86f * tall, PLUM, 44f)
        val action = if (hasMap) "Map" else "Item"
        label(action, 48f, at(93f) + 4f, 68f, SHADOW, bold = true)
        label(action, 46f, at(93f), 68f, IVORY, bold = true)
        if (hasMap) onTap(20f, at(17f), 214f, 102f * tall, holds = false) { showBag = false }
        arrow(318f, -1, pages)
        arrow(732f, 1, pages)
        box(378f, at(33f), 294f, 68f * tall, PLUM, 26f)
        label("${start + 1}–$end / $slots", 525f, at(82f), 43f, IVORY, CENTER, bold = true, width = 285f)
        health(bag)

        box(20f, at(138f), 1240f, 648f * tall, SHADOW, 26f)
        box(24f, at(142f), 1232f, 640f * tall, BRASS, 23f)
        box(28f, at(146f), 1224f, 632f * tall, BRONZE, 18f)
        box(35f, at(153f), 1210f, 618f * tall, SHADOW, 10f)
        for (x in listOf(34f, 640f, 1246f)) {
            stud(x, at(151f))
            stud(x, at(773f))
        }

        var nameIndex = 0
        for (i in 0 until end) {
            val count = bag.low(i) + (bag.high(i) shl 8) - 1
            val name = if (count < 0) "" else names.getOrNull(nameIndex++).orEmpty().ifBlank { "?" }
            if (i >= start) slot(i, (i - start) / 2, name, count, i == bag.cursor, i + 1 == bag.holder)
        }
    }

    private fun Pen.floorMap(map: DarkCloud2Frame) {
        val width = map.across
        val height = map.down
        val px = map.playerX / 128f
        val pz = map.playerZ / 128f
        var left = px
        var right = px
        var top = pz
        var bottom = pz
        for (i in 0 until width * height) {
            if (map.tile(i) == 0) continue
            left = minOf(left, (i % width).toFloat())
            right = maxOf(right, (i % width).toFloat())
            top = minOf(top, (i / width).toFloat())
            bottom = maxOf(bottom, (i / width).toFloat())
        }

        box(16f, at(16f), 832f, 768f * tall, SHADOW, 26f)
        box(20f, at(20f), 824f, 760f * tall, BRASS, 24f)
        box(23f, at(23f), 818f, 754f * tall, BRONZE, 22f)
        box(30f, at(30f), 804f, 740f * tall, INK_BLUE, 17f)
        for (x in listOf(34f, 830f)) {
            stud(x, at(34f))
            stud(x, at(766f))
        }

        // Fit just the revealed part. A hidden room must not change the scale or center.
        val size = if (follow) 165f else minOf(212f, 740f / (right - left + 1), 685f * tall / (bottom - top + 1))
        val x0 = 432f - (if (follow) px else (left + right) / 2) * size
        val y0 = 400f - (if (follow) pz else (top + bottom) / 2) * size
        val x = x0 + size * px
        val y = y0 + size * pz
        canvas.save()
        canvas.clipRect(40f, at(44f), 824f, at(756f))
        for (i in 0 until width * height) {
            val tile = map.tile(i) - 1
            if (tile !in 0..191) continue
            val tx = x0 + (i % width - .5f) * size
            val ty = y0 + (i / width - .5f) * size
            if (!pictures.cell(canvas, "floor", tile, 16, 16, 16, tx, ty, size, size)) {
                box(tx + 1f, ty + 1f, size - 2f, size - 2f, 0xff447da5.toInt(), 2f)
            }
            if (!map.revealed(i)) box(tx, ty, size, size, 0x82081424.toInt(), 0f)
        }
        for (i in 0 until map.marks.coerceIn(0, DarkCloud2Frame.MARKS)) {
            val mx = x0 + size * map.markX(i) / 128f
            val my = y0 + size * map.markZ(i) / 128f
            val kind = map.kind(i)
            if (kind in MARK_COLOURS.indices) marker(mx, my, MARK_COLOURS[kind])
        }

        // The game's arrow points down at zero yaw.
        val radius = (size * .24f).coerceIn(17f, 30f)
        rotated(-map.heading.toFloat(), x, y) {
            disc(x, y, radius * 1.18f, 0xb4091420.toInt())
            if (!pictures.part(canvas, "frame", 196, 242, 208, 256, x - radius, y - radius, radius * 2, radius * 2)) {
                for (sign in listOf(-1, 1)) {
                    line(x, y + radius * .7f, x + sign * radius * .6f, y - radius * .6f, LIME, 8f)
                }
            }
        }
        canvas.restore()

        val center = 1058f
        box(864f, at(22f), 388f, 756f * tall, SHADOW, 24f)
        box(867f, at(25f), 382f, 750f * tall, PLUM, 21f)
        val heading = if (map.floorNumber > 0) "Floor ${map.floorNumber}" else "Floor Map"
        label(heading, center, at(90f), 42f, BRASS, CENTER, bold = true)
        val lines = labelLines(map.title.ifBlank { "Dungeon" }, 48f, 340f, most = 2, bold = true)
        lines.forEachIndexed { i, text ->
            label(text, center, at(174f + 54f * (i - (lines.size - 1) / 2f)), 48f, IVORY, CENTER, bold = true, width = 340f)
        }
        line(902f, at(241f), 1214f, at(241f), BRONZE, 3f)
        label("Max", 898f, at(305f), 39f, IVORY, bold = true)
        label("${map.health} / ${map.maximum}", 1219f, at(305f), 39f, ICE, RIGHT, bold = true, width = 205f)
        val fraction = (map.health.toFloat() / map.maximum.coerceAtLeast(1)).coerceIn(0f, 1f)
        val barY = at(345f)
        if (!pictures.part(canvas, "frame", 0, 82, 202, 102, 887f, barY - 17f, 343f, 34f)) {
            box(909f, barY - 14f, 303f, 21f, BRONZE, 9f)
        }
        if (fraction > 0f) {
            box(917f, barY - 9f, 287f * fraction, 11f, 0xff399451.toInt(), 4f)
            box(917f, barY - 9f, 287f * fraction, 4f, 0xffa4ef89.toInt(), 2f)
        }
        marker(922f, at(431f), MARK_COLOURS[0])
        label("Monster", 955f, at(444f), 38f, IVORY)
        marker(922f, at(499f), MARK_COLOURS[1])
        label("Chest", 955f, at(512f), 38f, IVORY)
        button(if (follow) "Whole map" else "Follow Max", 610f) { follow = !follow }
        button("Item", 711f) { showBag = true }
    }

    private fun Pen.marker(x: Float, y: Float, colour: Int) {
        disc(x, y, 13f, SHADOW)
        disc(x, y, 10f, colour)
        disc(x - 2.5f, y - 3f, 3f, IVORY)
    }

    private fun Pen.button(text: String, centerY: Float, action: () -> Unit) {
        val y = at(centerY)
        box(890f, y - 40f, 336f, 80f, BRONZE, 38f)
        box(894f, y - 36f, 328f, 72f, LEATHER, 36f)
        label(text, 1058f, y + 15f, 42f, IVORY, CENTER, bold = true)
        onTap(889f, y - 50f, 338f, 100f, holds = false) { action() }
    }

    private fun Pen.stud(x: Float, y: Float) {
        disc(x, y, 13f, SHADOW)
        disc(x, y, 11f, BRONZE)
        disc(x - 2f, y - 2f, 8f, BRASS)
        disc(x - 4f, y - 4f, 3f, IVORY)
    }

    private fun Pen.arrow(x: Float, direction: Int, pages: Int) {
        val y = at(67f)
        disc(x, y, 48f, SHADOW)
        disc(x, y, 44f, BRASS)
        disc(x, y, 40f, BRONZE)
        disc(x, y, 36f, PLUM)
        for (sign in listOf(-1, 1))
            line(x + direction * 14, y, x - direction * 8, y + sign * 19, IVORY, 9f)
        onTap(x - 56f, y - 56f, 112f, 112f, holds = false) { page = (page + direction + pages) % pages }
    }

    private fun Pen.health(bag: DarkCloud2Frame) {
        box(818f, at(14f), 430f, 107f * tall, SHADOW, 22f)
        box(822f, at(18f), 422f, 99f * tall, BRONZE, 19f)
        box(826f, at(22f), 414f, 91f * tall, PLUM, 16f)
        label("Max", 852f, at(70f), 38f, IVORY, bold = true)
        label("${bag.health} / ${bag.maximum}", 1216f, at(70f), 43f, ICE, RIGHT, bold = true, width = 248f)
        box(848f, at(82f), 370f, 21f * tall, BRASS, 10f)
        box(851f, at(85f), 364f, 15f * tall, SHADOW, 7f)
        val fraction = bag.health.toFloat() / bag.maximum.coerceAtLeast(1)
        val w = 360f * fraction.coerceIn(0f, 1f)
        if (w > 0) {
            box(853f, at(87f), w, 11f * tall, 0xff4ba652.toInt(), 5f)
            box(853f, at(87f), w, 4f * tall, 0xff97e579.toInt(), 2f)
        }
    }

    private fun Pen.slot(index: Int, row: Int, name: String, count: Int, selected: Boolean, holder: Boolean) {
        val x = if (index % 2 == 0) 43f else 646f
        val y = at(159f + row * 102)
        val middle = y + 48f * tall
        val color = when {
            selected -> 0xff35445a.toInt()
            count < 0 -> PLUM
            (index + row) % 2 == 0 -> 0xff504440.toInt()
            else -> 0xff443b3b.toInt()
        }
        box(x, y, 591f, 96f * tall, color, 8f)
        if (selected) {
            for (side in 0..1) for (edge in 0..1) {
                val cx = x + 4f + side * 583f
                val cy = y + 4f + edge * (96f * tall - 8f)
                line(cx, cy, cx + 40f * (1 - 2 * side), cy, ICE, 6f)
                line(cx, cy, cx, cy + 27f * (1 - 2 * edge), ICE, 6f)
            }
        }
        disc(x + 52f, middle, 37f, if (selected) ICE else BRONZE)
        disc(x + 52f, middle, 34f, PLUM)
        label("${index + 1}", x + 52f, middle + 12f, 32f, if (selected) ICE else BRASS, CENTER, width = 64f)
        if (count < 0) return
        val size = grow(36f, 40f)
        val showCount = count != 1 || holder
        val width = if (!showCount) 462f else if (count < 100) 385f else 337f
        val lines = labelLines(name, size, width, most = 2, bold = true)
        lines.forEachIndexed { i, text ->
            label(text, x + 106f, middle + size * (i + .34f - (lines.size - 1) / 2f), size, IVORY, bold = true, width = width)
        }
        if (showCount) label("$count", x + 568f, middle + 20f, 57f, BRASS, RIGHT, bold = true, width = 113f)
    }

    private companion object {
        const val INK_BLUE = 0xff101e2b.toInt()
        const val LIME = 0xff6ded55.toInt()
        val MARK_COLOURS = intArrayOf(0xffff3c36.toInt(), 0xffffb330.toInt(), 0xffffe765.toInt(), 0xffff45c4.toInt())
        const val PER_PAGE = 2 * DarkCloud2Frame.COLUMNS
        const val LEATHER = 0xff69452e.toInt()
        const val SHADOW = 0xff190f14.toInt()
        const val PLUM = 0xff2a202f.toInt()
        const val BRONZE = 0xffa16b32.toInt()
        const val BRASS = 0xffffcd76.toInt()
        const val IVORY = 0xfffff3df.toInt()
        const val ICE = 0xffacf0ff.toInt()
    }
}
