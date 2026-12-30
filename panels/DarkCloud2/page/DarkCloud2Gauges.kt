// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT

/** The dungeon map takes the character's place in the Item menu. */
internal class DarkCloud2Gauges : GameGauges() {
    override val bar = BarColours(LEATHER, IVORY, BRASS)
    override val gameFont = GameFont(
        // The English sheet skips the backslash, so 'a' starts the third row.
        "type", GameFont.Grid((' '..'~').filter { it != '\\' }.joinToString(""), 32, 16, 22),
        capital = 15f, base = 18f, gap = 2, space = 6, stretch = 1.23f, steady = true,
        under = GameFont.Under("type", 0xff080309.toInt(), 1f, 1.4f), narrowest = .68f,
    )
    private var page = 0
    private var cursor = -1
    private var showBag = false
    private var follow = false
    private var onFloor = false
    private var equipped = false

    override fun draws(pictures: Pictures): Set<Item> {
        if (!onFloor || showBag || "frame" !in pictures || "floor" !in pictures) return emptySet()
        return if (equipped && "items" in pictures && "weapons" in pictures)
            setOf(Item.Map, Item.Health, Item.Weapon)
        else setOf(Item.Map)
    }

    override fun pictures(textures: Map<String, Bitmap>) = buildMap {
        putAll(textures)
        // These two sprites use additive blending on the game's screen.
        fun glow(name: String, sheet: String, x: Int, y: Int, w: Int, h: Int, color: Int, strength: Int) {
            val image = textures[sheet] ?: return
            val pixels = IntArray(w * h)
            image.getPixels(pixels, 0, w, x, y, w, h)
            for (i in pixels.indices) {
                val alpha = ((pixels[i] and 255) * strength).coerceAtMost(255)
                pixels[i] = (alpha shl 24) or color
            }
            put(name, Bitmap.createBitmap(pixels, w, h, Bitmap.Config.ARGB_8888))
        }
        glow("shine", "menu", 4, 8, 18, 16, 0xffe5ff, 2)
        glow("selected", "frame", 133, 203, 51, 51, 0xbcefff, 1)
        textures["floor"]?.let { sheet ->
            // Android filters across cell boundaries. Double the tiles to sharpen
            // the walls and repeat the outermost pixel on every side.
            val pixels = IntArray(sheet.width * sheet.height)
            sheet.getPixels(pixels, 0, sheet.width, 0, 0, sheet.width, sheet.height)
            val width = 16 * STRIDE
            val height = 12 * STRIDE
            fun source(p: Int) = p / STRIDE * 16 + ((p % STRIDE - 1) / 2).coerceIn(0, 15)
            val tiles = IntArray(width * height) { pixels[source(it / width) * sheet.width + source(it % width)] }
            put("floor", Bitmap.createBitmap(tiles, width, height, Bitmap.Config.ARGB_8888))
        }
        textures["type"]?.let { sheet ->
            // Leave a transparent line above and below each 20-pixel row.
            val pixels = IntArray(sheet.width * 66)
            for (row in 0..2)
                sheet.getPixels(pixels, (row * 22 + 1) * sheet.width, sheet.width, 0, row * 20, sheet.width, 20)
            for (i in pixels.indices) {
                val alpha = ((pixels[i] ushr 24) * 3 / 2).coerceAtMost(255)
                pixels[i] = (alpha shl 24) or 0xffffff
            }
            put("type", Bitmap.createBitmap(pixels, sheet.width, 66, Bitmap.Config.ARGB_8888))
        }
    }

    override fun reset() {
        page = 0
        cursor = -1
        showBag = false
        follow = false
        onFloor = false
        equipped = false
    }

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        val data = DarkCloud2Frame(v)
        onFloor = data.across in 1..20 && data.down in 1..20
        equipped = data.fighter in 0..1 && data.active in 0..2 && data.whpMax(0) > 0 && data.whpMax(1) > 0
        val next = data.cursor
        if (data.across == 0 || cursor != next) showBag = next >= 0
        if (data.across == 0) follow = false
        if (next == cursor) return false
        cursor = next
        if (next in 0 until DarkCloud2Frame.SLOTS) page = next / PER_PAGE
        return true
    }

    override fun Pen.ground() {
        canvas.drawColor(PLUM)
        // Center the cutout in the Item menu over the map.
        if (!pictures.part(canvas, "leather", 0, 0, 700, 512, 640f - 340f * 3.9f,
                at(406f - 209f * 2.49f), 700f * 3.9f, 512f * 2.49f * tall)) {
            canvas.drawColor(LEATHER)
            canvas.save()
            canvas.scale(1f, .64f * tall, 640f, 400f)
            disc(640f, 400f, 658f, BRONZE)
            disc(640f, 400f, 646f, BRASS)
            disc(640f, 400f, 634f, PLUM)
            canvas.restore()
        }
        rotated(-45f, 156f, at(230f)) {
            picture("shine", -42f, at(230f) - 82f, 396f, 164f)
        }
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
        label(action, 46f, at(93f), 68f, IVORY, bold = true)
        if (hasMap) onTap(20f, at(17f), 214f, 102f * tall, holds = false) { showBag = false }
        arrow(318f, -1, pages)
        arrow(732f, 1, pages)
        box(378f, at(33f), 294f, 68f * tall, PLUM, 26f)
        label("${start + 1}-$end / $slots", 525f, at(82f), 43f, IVORY, CENTER, bold = true, width = 285f)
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
        holders(map)
        pictures.part(canvas, "menu", 0, 32, 231, 65, 638f, at(35f), 590f, 69f * tall)
        val area = map.area.ifBlank { if (map.floorNumber > 0) "Floor ${map.floorNumber}" else "Dungeon" }
        label(area, 930f, at(84f), 51f, IVORY, CENTER, width = 524f)
        label(map.title, 640f, at(189f), 54f, IVORY, CENTER, width = 960f)
        val equipped = map.fighter in 0..1
        val end = if (equipped) 485f else 742f
        val goals = map.timeLimit > 0
        val bottom = if (goals) end - 53f else end
        layout(map, 200f, bottom)
        onTap(84f, at(200f), 1112f, (bottom - 200f) * tall, holds = false) { follow = !follow }
        if (goals) medals(map, at(end - 15f))
        if (equipped) gauges(map)
    }

    private fun Pen.holders(map: DarkCloud2Frame) {
        val y = at(74f)
        val sockets = pictures.part(canvas, "frame", 236, 0, 384, 46, 146f, y - 51f, 399.6f, 120f)
        for (i in 0..2) {
            val x = 200f + i * 113.4f
            if (!sockets) socket(x, y, 51f)
            icon(map.icon(i), x, y, 84f)
            if (i == map.active && !picture("selected", x - 70f, y - 70f, 140f, 140f))
                disc(x, y - 52f, 8f, ICE)
            if (map.quantity(i) > 1) digits(map.quantity(i).toString(), x + 5f, y + 61f, 72f, 24f)
        }
        onTap(130f, y - 72f, 440f, 148f, holds = false) { showBag = true }
    }

    private fun Pen.socket(x: Float, y: Float, r: Float) {
        disc(x, y, r, BRASS)
        disc(x, y, r - 4f, LEATHER)
        disc(x, y, r - 8f, PLUM)
    }

    private fun Pen.icon(number: Int, x: Float, y: Float, size: Float) {
        if (number !in 1..384) return
        val sheet = if (number <= 192) "weapons" else "items"
        pictures.cell(canvas, sheet, (number - 1) % 192, 8, 32, 32, x - size / 2, y - size / 2, size, size)
    }

    private fun Pen.layout(map: DarkCloud2Frame, start: Float, end: Float) {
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

        // Scale only from discovered tiles. Tapping the map follows the player.
        val room = (end - start) * tall
        val fit = minOf(1060f / (right - left + 1), (room - 6f) / (bottom - top + 1))
        val size = if (follow) maxOf(140f, fit * 1.6f) else fit
        val x0 = 640f - (if (follow) px else (left + right) / 2) * size
        val y0 = at((start + end) / 2) - (if (follow) pz else (top + bottom) / 2) * size
        val x = x0 + size * px
        val y = y0 + size * pz
        canvas.save()
        canvas.clipRect(84f, at(start), 1196f, at(end))
        for (i in 0 until width * height) {
            val tile = map.tile(i) - 1
            if (tile !in 0..191) continue
            val tx = x0 + (i % width - .5f) * size
            val ty = y0 + (i / width - .5f) * size
            val u = tile % 16 * STRIDE + 1
            val v = tile / 16 * STRIDE + 1
            if (!pictures.part(canvas, "floor", u, v, u + 32, v + 32, tx, ty, size, size)) {
                box(tx + 1f, ty + 1f, size - 2f, size - 2f, 0xff447da5.toInt(), 2f)
            }
            if (!map.revealed(i)) box(tx, ty, size, size, 0x82081424.toInt(), 0f)
        }
        for (i in 0 until map.marks.coerceIn(0, DarkCloud2Frame.MARKS)) {
            val mx = x0 + size * map.markX(i) / 128f
            val my = y0 + size * map.markZ(i) / 128f
            val kind = map.kind(i)
            if (kind in MARK_COLOURS.indices) marker(mx, my, kind, (size * .22f).coerceIn(4f, 7f))
        }

        // The game's arrow points down at zero yaw.
        val radius = (size * .36f).coerceIn(15f, 22f)
        rotated(-map.heading.toFloat(), x, y) {
            if (!pictures.part(canvas, "frame", 196, 242, 208, 256, x - radius, y - radius, radius * 2, radius * 2)) {
                for (sign in listOf(-1, 1)) {
                    line(x, y + radius * .7f, x + sign * radius * .6f, y - radius * .6f, LIME, 8f)
                }
            }
        }
        canvas.restore()

    }

    private fun Pen.marker(x: Float, y: Float, kind: Int, r: Float) {
        val color = MARK_COLOURS[kind]
        if (kind == 1) {
            rotated(45f, x, y) {
                box(x - r, y - r, 2 * r, 2 * r, SHADOW, 1f)
                box(x - r + 1, y - r + 1, 2 * r - 2, 2 * r - 2, color, 1f)
            }
        } else {
            disc(x, y, r + 1, SHADOW)
            disc(x, y, r, color)
        }
    }

    private fun Pen.medals(map: DarkCloud2Frame, y: Float) {
        val minutes = map.timeLimit / 60
        val seconds = map.timeLimit % 60
        val limit = if (seconds == 0) "$minutes min" else "$minutes:" + seconds.toString().padStart(2, '0')
        fun goal(x: Float, width: Float, bit: Int, text: String) {
            val earned = map.medals and bit != 0
            val left = if (earned) 146 else 124
            if (!pictures.part(canvas, "medals", left, 0, left + 22, 22, x, y - 32f, 45f, 41f)) {
                disc(x + 22f, y - 12f, 19f, BRONZE)
                disc(x + 22f, y - 12f, 16f, if (earned) BRASS else SHADOW)
            }
            label(text, x + 56f, y, 39f, IVORY, width = width)
        }
        goal(100f, 270f, 0x10, "Defeat all in $limit")
        goal(460f, 190f, 0x80, if (map.spheda) "Clear Spheda" else "???")
        goal(744f, 402f, 0x08, CHALLENGES.getOrNull(map.challenge) ?: "???")
    }

    private fun Pen.gauges(map: DarkCloud2Frame) {
        label(if (map.fighter == 1) "Monica" else "Maximilian", 133f, at(540f), 57f, IVORY)
        val y = at(524f)
        for (side in listOf(-1, 1)) {
            val x = 1026f + side * 20f
            line(1026f, y - 20f, x, y - 16f, BRONZE, 7f)
            line(x, y - 16f, x, y, BRONZE, 7f)
            line(x, y, 1026f, y + 20f, BRONZE, 7f)
        }
        line(1026f, y - 18f, 1026f, y + 17f, BRASS, 5f)
        line(1008f, y - 4f, 1044f, y - 4f, BRASS, 5f)
        label(map.defense.toString().padStart(2, '0'), 1066f, y + 14f, 46f, IVORY, width = 118f)

        val top = at(552f)
        val h = 52f * tall
        if (pictures.part(canvas, "frame", 0, 140, 23, 161, 103f, top, 73f, h)) {
            pictures.part(canvas, "frame", 23, 140, 173, 161, 176f, top, 914f, h)
            pictures.part(canvas, "frame", 173, 140, 202, 161, 1090f, top, 88f, h)
        } else {
            box(118f, top + 5f, 1046f, h * .52f, BRONZE, 12f)
            box(128f, top + 9f, 1026f, h * .52f - 8f, SHADOW, 9f)
        }
        gauge(176f, at(565f), 959f, 15f * tall, map.health, map.maximum, 162, 168, 0xff4ba652.toInt())
        digits("${map.health}/${map.maximum}", 1037f, at(597f), 222f)
        weapon(map, 0)
        weapon(map, 1)
    }

    private fun Pen.weapon(map: DarkCloud2Frame, i: Int) {
        val left = i == 0
        val x = if (left) 138f else 505f
        val y = if (left) 609f else 627f
        val row = if (left) 46 else 96
        val socketX = if (left) 217f else 1051f
        val socketY = at(y + if (left) 77f else 52f)
        val start = if (left) 281f else 564f
        val top = y + if (left) 15f else 96f
        val width = if (left) 380f else 404f
        if (!pictures.part(canvas, "frame", 236, row, 384, row + 49, x, at(y), if (left) 580f else 636f, 132f * tall)) {
            socket(socketX, socketY, 66f)
            box(start - 5f, at(top - 5f), width + 10f, 31f * tall, LEATHER, 8f)
        }
        if (map.whpMax(i) == 0) return
        icon(map.icon(i + 3), socketX, socketY, 109f)
        gauge(start, at(top), width, 9f * tall, map.whp(i), map.whpMax(i), 178, 182, 0xffee3925.toInt())
        gauge(start + 6f, at(top + 12f), width, 8f * tall, map.abs(i), 1000, 182, 185, ICE)
        digits("${map.whp(i)}/${map.whpMax(i)}", if (left) 412f else 842f, at(y + if (left) 67f else 60f), 207f)
    }

    private fun Pen.gauge(x: Float, y: Float, w: Float, h: Float, amount: Int, max: Int, top: Int, bottom: Int, color: Int) {
        val width = w * (amount.toFloat() / max.coerceAtLeast(1)).coerceIn(0f, 1f)
        if (width > 0f && !pictures.part(canvas, "frame", 71, top, 77, bottom, x, y, width, h))
            box(x, y, width, h, color, 3f)
    }

    private fun Pen.digits(text: String, x: Float, y: Float, width: Float, size: Float = 31f) {
        val step = minOf(size, width / text.length)
        if (!pictures.text(canvas, DIGITS, text, x - step * text.length / 2, y - size / 2, step, size, 0))
            label(text, x, y + 12f, 36f, ICE, CENTER, width = width)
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
        if (bag.fighter !in 0..1) return
        box(818f, at(14f), 430f, 107f * tall, SHADOW, 22f)
        box(822f, at(18f), 422f, 99f * tall, BRONZE, 19f)
        box(826f, at(22f), 414f, 91f * tall, PLUM, 16f)
        label(if (bag.fighter == 1) "Monica" else "Max", 852f, at(70f), 38f, IVORY, bold = true)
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
        const val STRIDE = 34
        val DIGITS = Sheet("frame", "0123456789/", 11, 12, 12, top = 232)
        val CHALLENGES = arrayOf(
            "???", "Items only", "Max's right-hand weapon only", "Max's gun only", "Monica's sword only",
            "Monica's magic only", "Ridepod only", "Monster transformation only", "No healing",
        )
        const val LIME = 0xff6ded55.toInt()
        val MARK_COLOURS = intArrayOf(0xffff3c36.toInt(), 0xffffb330.toInt(), 0xffffe765.toInt(), 0xffff45c4.toInt())
        const val PER_PAGE = 2 * DarkCloud2Frame.COLUMNS
        const val LEATHER = 0xff69452e.toInt()
        const val SHADOW = 0xff190f14.toInt()
        const val PLUM = 0xff231627.toInt()
        const val BRONZE = 0xffa16b32.toInt()
        const val BRASS = 0xffffcd76.toInt()
        const val IVORY = 0xfffff3df.toInt()
        const val ICE = 0xffacf0ff.toInt()
    }
}
