// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.i18n.I18n
import java.util.Locale
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/**
 * Resident Evil 4: health of the player and of his partner, the weapon in hand, pesetas, the area's map, and the attaché case
 * as it is packed. What he has of each kind of ammunition, grenade and medicine is added up below the case.
 */
internal class ResidentEvilGauges : GameGauges() {
    /** Whether the map shows the whole area and not only what is near the player. */
    private var whole = false

    // The map and the case take the height below the first row. Where there is much, the case also gets more of the width.
    private val Pen.upper get() = at(184f)
    private val Pen.lower get() = at(776f)
    private val Pen.mapWidth get() = grow(550f, 490f)
    private val Pen.caseLeft get() = LEFT + mapWidth + 20f
    private val Pen.caseWidth get() = LEFT + WIDTH - caseLeft

    // The game has the items in memory from its start on, all of them.
    override val ofScene: Int get() = GamePanelNative.DISC_PART
    override fun stays(name: String): Boolean = name.startsWith("item")

    // One hall is on the maps of two areas. The rooms and the marks have other numbers on each map.
    override fun beside(scene: Int, other: Int): Boolean = scene in 6..7 && other in 6..7
    override val ofMap: List<Field>
        get() = listOf(
            Field.Scene, Field.Room, Field.RoomsShown, Field.RoomsEntered, Field.RoomsSealed, Field.Destination, Field.Merchants,
        )

    override val bar = BarColours(GROUND, INK, ORANGE)

    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Health, Item.Weapon, Item.Ammunition)

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = ResidentEvil4Frame(v)
        val items = List(panel.weapons) { CaseItem(v, it) }
        val hand = items.find { it.inHand }
        health(v)
        hand(v, hand)
        label("PTAS", LEFT + WIDTH, at(58f), 28f * tall, DIM, RIGHT, bold = true)
        label("%,d".format(Locale.US, panel.money), LEFT + WIDTH, at(126f), 62f * tall, GOLD, RIGHT, bold = true, width = 250f)
        map(v)
        val bottom = case(v, items)
        totals(items, hand, bottom + 14f * tall)
    }

    private fun Pen.health(v: GamePanelFrame) {
        val panel = ResidentEvil4Frame(v)
        val partner = panel.partnerCapacity > 0
        person("LEON", panel.health, panel.capacity, 1200, at(30f), if (partner) 52f * tall else 84f * tall)
        if (partner) person("ASHLEY", panel.partnerHealth, panel.partnerCapacity, 600, at(112f), 52f * tall)
    }

    /**
     * The game has no number for health, only a gauge that turns orange and then red. It does that by what each had [first],
     * however much the yellow herbs have added since.
     */
    private fun Pen.person(name: String, health: Int, most: Int, first: Int, y: Float, height: Float) {
        val color = when {
            health * 3 >= first * 2 -> GREEN
            health * 3 >= first -> ORANGE
            else -> RED
        }
        label(name, LEFT, y + height / 2 + 10f * tall, 28f * tall, if (color == RED) RED else DIM, bold = true, width = 114f * tall)
        val x = LEFT + 124f * tall
        val width = HAND_LEFT - 26f - x
        box(x, y, width, height, OFF, 10f)
        if (health > 0) box(x, y, (width * health / most).coerceIn(20f, width), height, color, 10f)
        for (i in 1 until 10) line(x + width * i / 10, y, x + width * i / 10, y + height, GROUND, 3f)
    }

    private fun Pen.hand(v: GamePanelFrame, item: CaseItem?) {
        val panel = ResidentEvil4Frame(v)
        val y = at(24f)
        box(HAND_LEFT, y, HAND_WIDTH, 144f * tall, FRAME, 14f)
        if (item == null) {
            label("NO WEAPON IN HAND", HAND_LEFT + HAND_WIDTH / 2, y + 84f * tall, 34f * tall, DIM, CENTER, bold = true, width = HAND_WIDTH - 36f)
            return
        }
        label(name(item.number), HAND_LEFT + 18f, y + 38f * tall, 33f * tall, INK, bold = true, width = HAND_WIDTH - 36f)
        picture(item.number, HAND_LEFT + 14f, y + 50f * tall, 186f, 82f * tall)
        val right = HAND_LEFT + HAND_WIDTH - 18f
        val most = panel.magazine
        when {
            most < 0 -> label("NO LIMIT", right, y + 110f * tall, 46f, INK, RIGHT, bold = true, width = 210f)
            most == 0 -> label("× ${panel.clip}", right, y + 122f * tall, 82f * tall, INK, RIGHT, bold = true, width = 210f)
            else -> {
                val color = if (panel.clip == 0) RED else if (panel.clip * 4 <= most) ORANGE else INK
                val spare = if (panel.reserve == 0) RED else DIM
                label("${panel.clip}", right - 100f, y + 128f * tall, grow(98f, 118f), color, RIGHT, bold = true, width = 130f)
                label("/ ${panel.reserve}", right - 92f, y + 128f * tall, grow(46f, 56f), spare, bold = true, width = 92f)
            }
        }
    }

    private fun Pen.map(v: GamePanelFrame) {
        val panel = ResidentEvil4Frame(v)
        val width = mapWidth
        val height = lower - upper
        box(LEFT, upper, width, height, FRAME, 14f)
        if (panel.room >= 0) onTap(LEFT, upper, width, height) { whole = !whole }
        val centre = LEFT + width / 2
        val middle = upper + height / 2
        val sheets = pictures.numbers("sheets")
        val spot = pictures.numbers("ground")?.let { spot(it, v) }
        if (panel.room < 0 || sheets == null || spot == null) {
            if (hasNoMap(v, discToCome)) label("NO MAP", centre, middle + 12f, 34f * tall, DIM, CENTER, bold = true)
            return
        }
        canvas.save()
        path.rewind()
        path.moveTo(LEFT + 6f, upper + 6f)
        path.lineTo(LEFT + width - 6f, upper + 6f)
        path.lineTo(LEFT + width - 6f, lower - 6f)
        path.lineTo(LEFT + 6f, lower - 6f)
        path.close()
        canvas.clipPath(path)

        // Units of the drawing to one of the map, and the place on the map that comes in the middle.
        var k = 1f / NEAR
        var x = spot[0]
        var y = spot[1]
        val rooms = (0 until sheets.size / SHEET).map { it * SHEET }.filter { shows(panel.roomsShown, sheets[it].toInt()) }
        if (whole && rooms.isNotEmpty()) {
            val left = min(rooms.minOf { sheets[it + 1] }, x)
            val top = min(rooms.minOf { sheets[it + 2] }, y)
            val right = max(rooms.maxOf { sheets[it + 1] + sheets[it + 3] }, x)
            val bottom = max(rooms.maxOf { sheets[it + 2] + sheets[it + 4] }, y)
            k = min(min((width - 70f) / (right - left), (height - 130f * tall) / (bottom - top)), k)
            x = (left + right) / 2
            y = (top + bottom) / 2
        }
        for (at in rooms.sortedBy { sheets[it].toInt() == panel.room }) {
            val room = sheets[at].toInt()
            val color = when {
                room == panel.room -> HERE
                shows(panel.roomsSealed, room) -> SEALED
                shows(panel.roomsEntered, room) -> ENTERED
                else -> NOT_ENTERED
            }
            picture(
                "room$room", centre + (sheets[at + 1] - x) * k, middle + (sheets[at + 2] - y) * k,
                sheets[at + 3] * k, sheets[at + 4] * k, color,
            )
        }
        signs(v, centre - x * k, middle - y * k, k)
        arrow(centre + (spot[0] - x) * k, middle + (spot[1] - y) * k, spot[2])
        canvas.restore()
        val title = when (panel.scene) {
            1 -> "VILLAGE"
            in 2..4 -> "CASTLE"
            in 5..10 -> "ISLAND"
            else -> ""
        }
        caption(title, upper + 12f, 30f * tall)
        caption(I18n.get("secondScreen.gauges.tapZoom"), lower - 22f - 28f * tall, 28f * tall)
    }

    /** Words in a corner of the map, which can lie under them. */
    private fun Pen.caption(text: String, y: Float, size: Float) {
        if (text.isEmpty()) return
        paint.typeface = null
        paint.textSize = size
        val most = mapWidth - 40f
        box(LEFT + 10f, y, min(paint.measureText(text) * 1.15f, most) + 16f, size + 10f, FRAME, 8f)
        label(text, LEFT + 18f, y + size, size, DIM, bold = true, width = most)
    }

    /** The goal, the merchants and the typewriters that the game's own map shows now. */
    private fun Pen.signs(v: GamePanelFrame, left: Float, top: Float, k: Float) {
        val panel = ResidentEvil4Frame(v)
        val signs = pictures.numbers("signs") ?: return
        for (at in signs.size - SIGN downTo 0 step SIGN) {
            val number = signs[at + 1].toInt()
            val x = left + signs[at + 2] * k
            val y = top + signs[at + 3] * k
            when (signs[at].toInt()) {
                1 -> if (number == panel.destination) {
                    disc(x, y, 21f, GROUND)
                    disc(x, y, 19f, INK)
                    disc(x, y, 14f, GOAL)
                }
                2 -> if (shows(panel.merchants, number)) sign("M", x, y, MERCHANT, k)
                4 -> sign("S", x, y, TYPEWRITER, k)
            }
        }
    }

    /** A letter on its colour, or only the colour on a map of the whole area, where a letter would be too small. */
    private fun Pen.sign(letter: String, x: Float, y: Float, color: Int, k: Float) {
        if (k * NEAR < .5f) {
            disc(x, y, 11f, GROUND)
            disc(x, y, 9f, color)
            return
        }
        disc(x, y, 20f, GROUND)
        disc(x, y, 18f, color)
        label(letter, x, y + 10f, 28f, GROUND, CENTER, bold = true)
    }

    private fun Pen.arrow(x: Float, y: Float, degrees: Float) {
        canvas.save()
        canvas.rotate(degrees, x, y)
        path.rewind()
        path.moveTo(x, y - 23f)
        path.lineTo(x + 17f, y + 18f)
        path.lineTo(x, y + 9f)
        path.lineTo(x - 17f, y + 18f)
        path.close()
        stroke(GROUND, 9f)
        canvas.drawPath(path, paint)
        fill(PLAYER)
        canvas.drawPath(path, paint)
        canvas.restore()
    }

    /** The case with everything in its place, as the game shows it when it is open. Returns where it ends. */
    private fun Pen.case(v: GamePanelFrame, items: List<CaseItem>): Float {
        val panel = ResidentEvil4Frame(v)
        val columns = panel.caseColumns.coerceAtLeast(1)
        val rows = panel.caseRows.coerceAtLeast(1)
        val square = min(caseWidth / columns, 390f * tall / rows)
        val left = caseLeft + (caseWidth - square * columns) / 2
        box(left - 5f, upper, square * columns + 10f, square * rows + 10f, EDGE, 8f)
        val top = upper + 5f
        box(left, top, square * columns, square * rows, FELT, 4f)
        for (i in 1 until columns) line(left + i * square, top, left + i * square, top + rows * square, GRID, 1.5f)
        for (i in 1 until rows) line(left, top + i * square, left + columns * square, top + i * square, GRID, 1.5f)
        val sizes = pictures.numbers("itemsizes")
        for (item in items) {
            val size = size(sizes, item.number) ?: continue
            val turned = item.quarters % 2 != 0
            val x = left + item.column * square
            val y = top + item.row * square
            val w = (if (turned) size.rows else size.columns) * square
            val h = (if (turned) size.columns else size.rows) * square
            box(x + 1.5f, y + 1.5f, w - 3f, h - 3f, if (item.inHand) IN_HAND else TILE, 5f)
            canvas.save()
            canvas.rotate(90f * item.quarters, x + w / 2, y + h / 2)
            val wide = size.columns * square
            val high = size.rows * square
            if (item.mirrored) canvas.scale(-1f, 1f, x + w / 2, y + h / 2)
            val drawn = picture("item${item.number}", x + (w - wide) / 2, y + (h - high) / 2, wide, high)
            canvas.restore()
            if (!drawn) words(name(item.number), x + 5f, y + 3f, w - 10f, h - if (counts(item)) 32f else 6f)
        }
        // On top of all pictures, since a number can reach into the next square.
        for (item in items) {
            if (!counts(item)) continue
            val size = size(sizes, item.number) ?: continue
            val turned = item.quarters % 2 != 0
            val right = left + (item.column + if (turned) size.rows else size.columns) * square - 4f
            val bottom = top + (item.row + if (turned) size.columns else size.rows) * square - 5f
            val text = "${item.count}"
            paint.typeface = null
            paint.textSize = 32f
            val width = paint.measureText(text) * 1.1f + 5f
            box(right - width + 2f, bottom - 26f, width, 29f, PLATE, 4f)
            label(text, right, bottom, 32f, if (item.count == 0 && KINDS[item.number]?.sort == Sort.Weapon) RED else INK, RIGHT, bold = true)
        }
        return top + rows * square + 5f
    }

    /** What he has of ammunition, grenades and medicine, in the order of [KINDS], on tiles in as many rows as give the largest ones. */
    private fun Pen.totals(items: List<CaseItem>, hand: CaseItem?, top: Float) {
        val sums = LinkedHashMap<Int, Int>()
        for ((number, kind) in KINDS) {
            if (kind.sort in USED_UP) {
                val sum = items.sumOf { if (it.number == number) it.count.coerceAtLeast(1) else 0 }
                if (sum > 0) sums[number] = sum
            }
        }
        val shown = sums.entries.take(TILES)
        fun columns(rows: Int) = max((shown.size + rows - 1) / rows, if (rows == 1) 4 else 1)
        fun width(rows: Int) = (caseWidth - (columns(rows) - 1) * GAP) / columns(rows)
        fun height(rows: Int) = (lower - top - (rows - 1) * GAP) / rows
        val rows = (1..3).maxBy { min(width(it), height(it) - 50f * tall) }
        val columns = columns(rows)
        val width = width(rows)
        val height = height(rows)
        val size = (height * .3f).coerceIn(38f, 48f * tall)
        shown.forEachIndexed { i, (number, sum) ->
            val x = caseLeft + i % columns * (width + GAP)
            val y = top + i / columns * (height + GAP)
            val loads = hand != null && KINDS[hand.number]?.rounds == number
            box(x, y, width, height, if (loads) IN_HAND else FRAME, 10f)
            val lies = size(pictures.numbers("itemsizes"), number)?.let { it.columns > it.rows } ?: true
            if (height > width || lies) {
                picture(number, x + 6f, y + 6f, width - 12f, height - size - 14f)
                label("$sum", x + width / 2, y + height - 9f * tall, size, INK, CENTER, bold = true, width = width - 10f)
            } else {
                // A narrow picture has room for the number beside it, and can then be as high as the tile.
                picture(number, x + 5f, y + 6f, width * .45f, height - 12f)
                label("$sum", x + width * .72f, y + height / 2 + size * .36f, size, INK, CENTER, bold = true, width = width * .45f)
            }
        }
    }

    /** An item as large as fits in the middle of a rectangle, or its name. */
    private fun Pen.picture(number: Int, x: Float, y: Float, w: Float, h: Float) {
        val (columns, rows) = size(pictures.numbers("itemsizes"), number) ?: return
        val square = min(min(w / columns, h / rows), 70f * tall)
        val wide = square * columns
        val high = square * rows
        if (!picture("item$number", x + (w - wide) / 2, y + (h - high) / 2, wide, high)) words(name(number), x, y, w, h)
    }

    /** Writes [text] in the middle of a rectangle, each word on a line of its own when there is room for that. */
    private fun Pen.words(text: String, x: Float, y: Float, w: Float, h: Float) {
        val words = if (w > h * 2) listOf(text) else text.split(' ')
        val size = min(h / words.size, 34f)
        words.forEachIndexed { i, word ->
            val line = y + h / 2 + (i - (words.size - 1) / 2f) * size + size * .35f
            label(word, x + w / 2, line, size * .9f, INK, CENTER, bold = true, width = w)
        }
    }

    internal enum class Sort { Weapon, Ammunition, Grenade, Medicine, Other }

    /** An item of the case: its name in the game, and for a weapon the number of its rounds. */
    internal class Kind(val sort: Sort, val name: String = "", val rounds: Int = -1)

    /** How many squares of the case an item takes when it is not turned. */
    internal data class Size(val columns: Int, val rows: Int)

    companion object {
        private const val GROUND = 0xff14100c.toInt()
        private const val FRAME = 0xff2b231b.toInt()
        private const val OFF = 0xff40352a.toInt()
        private const val INK = 0xfff3ebdd.toInt()
        private const val DIM = 0xffb5a692.toInt()
        private const val GOLD = 0xfff0cd7a.toInt()
        private const val GREEN = 0xff5cb446.toInt()
        private const val ORANGE = 0xffef9530.toInt()
        private const val RED = 0xffff5a48.toInt()
        private const val PLATE = 0xb014100c.toInt()
        private const val EDGE = 0xff7d776c.toInt()
        private const val FELT = 0xff211d1a.toInt()
        private const val GRID = 0xff3a342e.toInt()
        private const val TILE = 0xff4b4236.toInt()
        private const val IN_HAND = 0xff7a6a2c.toInt()
        private const val HERE = 0xffe2c08f.toInt()
        private const val ENTERED = 0xff9a8064.toInt()
        private const val NOT_ENTERED = 0xff8f3424.toInt()
        private const val SEALED = 0xff4a332c.toInt()
        private const val PLAYER = 0xff48dfd0.toInt()
        private const val GOAL = 0xffe0281e.toInt()
        private const val MERCHANT = 0xffe0a5dc.toInt()
        private const val TYPEWRITER = 0xff9fd0c4.toInt()

        private const val LEFT = 40f
        private const val WIDTH = 1200f
        private const val HAND_LEFT = 520f
        private const val HAND_WIDTH = 450f
        private const val TILES = 16
        private const val GAP = 8f

        /** Units of the game's map to one of the drawing, near the player. */
        private const val NEAR = 16f

        /** How many numbers there are in a row of each list that comes with the map. */
        private const val SHEET = 5
        private const val SIGN = 4
        private const val GROUND_ROW = 16

        /** The same of the list of the items' sizes. */
        private const val ITEM_SIZE = 3

        private val USED_UP = setOf(Sort.Ammunition, Sort.Grenade, Sort.Medicine)

        /** Stands for more than there can be: the weapon never runs out. */
        private const val ENDLESS = 1023

        private fun shows(rooms: Int, room: Int) = rooms ushr room and 1 != 0

        fun name(number: Int): String = KINDS[number]?.name.orEmpty()

        /** The size of an item from the list that comes with the pictures, or null before it is there. */
        internal fun size(sizes: FloatArray?, number: Int): Size? {
            val at = (0 until (sizes?.size ?: 0) step ITEM_SIZE).find { sizes!![it].toInt() == number } ?: return null
            return Size(sizes!![at + 1].toInt(), sizes[at + 2].toInt())
        }

        /** Whether there is no map and none to come: he has none yet, or the disc gives none. One that loads is not missing. */
        internal fun hasNoMap(v: GamePanelFrame, discToCome: Boolean) = ResidentEvil4Frame(v).room < 0 || !discToCome

        /**
         * Where the player is on the map: across, down, and which way he looks in degrees from up. It goes by the triangle of
         * the room he stands on. Of two above each other that is the one nearest to his height. The last of a room's, which
         * is around everything, counts only without another.
         */
        internal fun spot(ground: FloatArray, v: GamePanelFrame): FloatArray? {
            val panel = ResidentEvil4Frame(v)
            val x = panel.east.toFloat()
            val z = -panel.north.toFloat()
            var row = -1
            var nearest = Float.MAX_VALUE
            for (at in 0..ground.size - GROUND_ROW step GROUND_ROW) {
                if (ground[at].toInt() != panel.room) continue
                // Twice the area between his place and each side, which has the same sign for all while he is inside.
                fun part(a: Int, b: Int) =
                    (ground[at + a] - x) * (ground[at + b + 2] - z) - (ground[at + b] - x) * (ground[at + a + 2] - z)
                val first = part(4, 7)
                val second = part(7, 1)
                val third = part(1, 4)
                if (min(first, min(second, third)) < 0 && max(first, max(second, third)) > 0) continue
                val sum = ground[at + 2] * first + ground[at + 5] * second + ground[at + 8] * third
                val height = sum / (first + second + third)
                val last = at + GROUND_ROW >= ground.size || ground[at + GROUND_ROW] != ground[at]
                val away = if (last) Float.MAX_VALUE else abs(height - panel.height)
                if (row >= 0 && away >= nearest) continue
                row = at
                nearest = away
            }
            if (row < 0) return null
            val facing = panel.facing * PI / 180
            val east = sin(facing).toFloat()
            val south = -cos(facing).toFloat()
            val (xx, xz, x0) = ground.slice(row + 10..row + 12)
            val (zx, zz, z0) = ground.slice(row + 13..row + 15)
            val look = atan2(xx * east + xz * south, -(zx * east + zz * south)) * 180 / PI
            return floatArrayOf(xx * x + xz * z + x0, zx * x + zz * z + z0, look.toFloat())
        }

        /** Whether an item has a number in the case. The game has none on a weapon that never runs out. */
        internal fun counts(item: CaseItem): Boolean {
            val sort = KINDS[item.number]?.sort
            return item.count != ENDLESS && (sort == Sort.Weapon || sort == Sort.Ammunition || item.count > 1)
        }

        private fun several(sort: Sort, vararg numbers: Int) = Array(numbers.size) { numbers[it] to Kind(sort) }

        /**
         * What the page knows of the items besides their pictures, by their number, in the order of the tiles. A name shows
         * only while the item is in hand.
         */
        internal val KINDS: Map<Int, Kind> = linkedMapOf(
            // For handguns, shotguns, rifles, the TMP, magnums, the mine thrower, the handcannon and the typewriter.
            *several(Sort.Ammunition, 4, 24, 7, 32, 0, 70, 26, 106),
            1 to Kind(Sort.Grenade, "Hand Grenade"), 2 to Kind(Sort.Grenade, "Incendiary Grenade"),
            14 to Kind(Sort.Grenade, "Flash Grenade"),
            // The spray, the mixed herbs from the best on, and the single ones.
            *several(Sort.Medicine, 5, 21, 20, 22, 168, 6, 18, 19, 25, 28),
            8 to Kind(Sort.Other, "Chicken Egg"), 9 to Kind(Sort.Other, "Brown Chicken Egg"),
            10 to Kind(Sort.Other, "Gold Chicken Egg"),
            35 to Kind(Sort.Weapon, "Handgun", 4), 33 to Kind(Sort.Weapon, "Punisher", 4),
            64 to Kind(Sort.Weapon, "Punisher", 4), 37 to Kind(Sort.Weapon, "Red9", 4),
            39 to Kind(Sort.Weapon, "Blacktail", 4), 3 to Kind(Sort.Weapon, "Matilda", 4),
            41 to Kind(Sort.Weapon, "Broken Butterfly", 0), 42 to Kind(Sort.Weapon, "Killer7", 0),
            44 to Kind(Sort.Weapon, "Shotgun", 24), 148 to Kind(Sort.Weapon, "Riot Gun", 24),
            45 to Kind(Sort.Weapon, "Striker", 24), 46 to Kind(Sort.Weapon, "Rifle", 7),
            47 to Kind(Sort.Weapon, "Rifle (semi-auto)", 7), 48 to Kind(Sort.Weapon, "TMP", 32),
            52 to Kind(Sort.Weapon, "Chicago Typewriter", 106), 83 to Kind(Sort.Weapon, "Chicago Typewriter", 106),
            54 to Kind(Sort.Weapon, "Mine Thrower", 70), 55 to Kind(Sort.Weapon, "Handcannon", 26),
            53 to Kind(Sort.Other, "Rocket Launcher"), 23 to Kind(Sort.Other, "Rocket Launcher (Special)"),
            109 to Kind(Sort.Other, "Infinite Launcher"), 65 to Kind(Sort.Other, "P.R.L. 412"),
        )
    }
}
