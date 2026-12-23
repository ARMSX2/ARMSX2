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

    override fun tap(v: GamePanelFrame, x: Float, y: Float, held: Boolean): Boolean {
        if (v[Field.Room] < 0 || x > LEFT + MAP_WIDTH || y < TOP) return false
        whole = !whole
        return true
    }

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
        val items = List(v[Field.Weapons]) { CaseItem(v, it) }
        val hand = items.find { it.inHand }
        health(v)
        hand(v, hand)
        label("PTAS", LEFT + WIDTH, 58f, 26f, DIM, RIGHT, bold = true)
        label("%,d".format(Locale.US, v[Field.Money]), LEFT + WIDTH, 124f, 60f, GOLD, RIGHT, bold = true, width = 250f)
        map(v)
        val bottom = case(v, items)
        totals(items, hand, bottom + 14f)
    }

    private fun Pen.health(v: GamePanelFrame) {
        val partner = v[Field.PartnerCapacity] > 0
        person("LEON", v[Field.Health], v[Field.Capacity], 1200, 30f, if (partner) 48f else 78f)
        if (partner) person("ASHLEY", v[Field.PartnerHealth], v[Field.PartnerCapacity], 600, 118f, 48f)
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
        label(name, LEFT, y + height / 2 + 10f, 28f, if (color == RED) RED else DIM, bold = true, width = 112f)
        val x = LEFT + 124f
        box(x, y, HEALTH_WIDTH, height, OFF, 10f)
        if (health > 0) box(x, y, (HEALTH_WIDTH * health / most).coerceIn(20f, HEALTH_WIDTH), height, color, 10f)
        for (i in 1 until 10) line(x + HEALTH_WIDTH * i / 10, y, x + HEALTH_WIDTH * i / 10, y + height, GROUND, 3f)
    }

    private fun Pen.hand(v: GamePanelFrame, item: CaseItem?) {
        box(HAND_LEFT, TOP_ROW, HAND_WIDTH, 144f, FRAME, 14f)
        if (item == null) {
            label("NO WEAPON IN HAND", HAND_LEFT + HAND_WIDTH / 2, TOP_ROW + 84f, 32f, DIM, CENTER, bold = true)
            return
        }
        val kind = KINDS[item.number]
        label(name(item.number), HAND_LEFT + 18f, TOP_ROW + 38f, 30f, INK, bold = true, width = HAND_WIDTH - 36f)
        kind?.let { picture(item.number, it, HAND_LEFT + 18f, TOP_ROW + 50f, 205f, 82f) }
        val right = HAND_LEFT + HAND_WIDTH - 18f
        val most = v[Field.Magazine]
        when {
            most < 0 -> label("NO LIMIT", right, TOP_ROW + 110f, 46f, INK, RIGHT, bold = true, width = 210f)
            most == 0 -> label("× ${v[Field.Clip]}", right, TOP_ROW + 122f, 82f, INK, RIGHT, bold = true, width = 210f)
            else -> {
                val color = if (v[Field.Clip] == 0) RED else if (v[Field.Clip] * 4 <= most) ORANGE else INK
                val spare = if (v[Field.Reserve] == 0) RED else DIM
                label("${v[Field.Clip]}", right - 100f, TOP_ROW + 126f, 98f, color, RIGHT, bold = true, width = 125f)
                label("/ ${v[Field.Reserve]}", right - 90f, TOP_ROW + 126f, 46f, spare, bold = true, width = 90f)
            }
        }
    }

    private fun Pen.map(v: GamePanelFrame) {
        box(LEFT, TOP, MAP_WIDTH, BOTTOM - TOP, FRAME, 14f)
        val centre = LEFT + MAP_WIDTH / 2
        val middle = (TOP + BOTTOM) / 2
        val sheets = pictures.numbers("sheets")
        val spot = pictures.numbers("ground")?.let { spot(it, v) }
        if (v[Field.Room] < 0 || sheets == null || spot == null) {
            if (hasNoMap(v, discToCome)) label("NO MAP", centre, middle + 12f, 34f, DIM, CENTER, bold = true)
            return
        }
        canvas.save()
        path.rewind()
        path.moveTo(LEFT + 6f, TOP + 6f)
        path.lineTo(LEFT + MAP_WIDTH - 6f, TOP + 6f)
        path.lineTo(LEFT + MAP_WIDTH - 6f, BOTTOM - 6f)
        path.lineTo(LEFT + 6f, BOTTOM - 6f)
        path.close()
        canvas.clipPath(path)

        // Units of the drawing to one of the map, and the place on the map that comes in the middle.
        var k = 1f / NEAR
        var x = spot[0]
        var y = spot[1]
        val rooms = (0 until sheets.size / SHEET).map { it * SHEET }.filter { shows(v[Field.RoomsShown], sheets[it].toInt()) }
        if (whole && rooms.isNotEmpty()) {
            val left = min(rooms.minOf { sheets[it + 1] }, x)
            val top = min(rooms.minOf { sheets[it + 2] }, y)
            val right = max(rooms.maxOf { sheets[it + 1] + sheets[it + 3] }, x)
            val bottom = max(rooms.maxOf { sheets[it + 2] + sheets[it + 4] }, y)
            k = min(min((MAP_WIDTH - 70f) / (right - left), (BOTTOM - TOP - 110f) / (bottom - top)), k)
            x = (left + right) / 2
            y = (top + bottom) / 2
        }
        for (at in rooms.sortedBy { sheets[it].toInt() == v[Field.Room] }) {
            val room = sheets[at].toInt()
            val color = when {
                room == v[Field.Room] -> HERE
                shows(v[Field.RoomsSealed], room) -> SEALED
                shows(v[Field.RoomsEntered], room) -> ENTERED
                else -> NOT_ENTERED
            }
            picture(
                "room$room", centre + (sheets[at + 1] - x) * k, middle + (sheets[at + 2] - y) * k,
                sheets[at + 3] * k, sheets[at + 4] * k, color,
            )
        }
        signs(v, centre - x * k, middle - y * k, k, if (k * NEAR < .5f) .7f else 1f)
        arrow(centre + (spot[0] - x) * k, middle + (spot[1] - y) * k, spot[2])
        canvas.restore()
        val title = when (v[Field.Scene]) {
            1 -> "VILLAGE"
            in 2..4 -> "CASTLE"
            in 5..10 -> "ISLAND"
            else -> ""
        }
        caption(title, TOP + 14f, 26f)
        caption(I18n.get("secondScreen.gauges.tapZoom"), BOTTOM - 46f, 22f)
    }

    /** Words in a corner of the map, which can lie under them. */
    private fun Pen.caption(text: String, y: Float, size: Float) {
        if (text.isEmpty()) return
        paint.typeface = null
        paint.textSize = size
        box(LEFT + 10f, y, min(paint.measureText(text) * 1.15f, 250f) + 16f, size + 10f, FRAME, 8f)
        label(text, LEFT + 18f, y + size, size, DIM, bold = true, width = 250f)
    }

    /** The goal, the merchants and the typewriters that the game's own map shows now. */
    private fun Pen.signs(v: GamePanelFrame, left: Float, top: Float, k: Float, size: Float) {
        val signs = pictures.numbers("signs") ?: return
        for (at in signs.size - SIGN downTo 0 step SIGN) {
            val number = signs[at + 1].toInt()
            val x = left + signs[at + 2] * k
            val y = top + signs[at + 3] * k
            when (signs[at].toInt()) {
                1 -> if (number == v[Field.Destination]) {
                    disc(x, y, 18f * size, GROUND)
                    disc(x, y, 16f * size, INK)
                    disc(x, y, 12f * size, GOAL)
                }
                2 -> if (shows(v[Field.Merchants], number)) letter("M", x, y, MERCHANT, size)
                4 -> letter("S", x, y, TYPEWRITER, size)
            }
        }
    }

    private fun Pen.letter(letter: String, x: Float, y: Float, color: Int, size: Float) {
        disc(x, y, 16f * size, GROUND)
        disc(x, y, 14f * size, color)
        label(letter, x, y + 8f * size, 23f * size, GROUND, CENTER, bold = true)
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
        val columns = v[Field.CaseColumns].coerceAtLeast(1)
        val rows = v[Field.CaseRows].coerceAtLeast(1)
        val square = min(CASE_WIDTH / columns, CASE_HEIGHT / rows)
        val left = CASE_LEFT + (CASE_WIDTH - square * columns) / 2
        box(left - 5f, TOP, square * columns + 10f, square * rows + 10f, EDGE, 8f)
        val top = TOP + 5f
        box(left, top, square * columns, square * rows, FELT, 4f)
        for (i in 1 until columns) line(left + i * square, top, left + i * square, top + rows * square, GRID, 1.5f)
        for (i in 1 until rows) line(left, top + i * square, left + columns * square, top + i * square, GRID, 1.5f)
        for (item in items) {
            val kind = KINDS[item.number] ?: continue
            val turned = item.quarters % 2 != 0
            val x = left + item.column * square
            val y = top + item.row * square
            val w = (if (turned) kind.rows else kind.columns) * square
            val h = (if (turned) kind.columns else kind.rows) * square
            box(x + 1.5f, y + 1.5f, w - 3f, h - 3f, if (item.inHand) IN_HAND else TILE, 5f)
            canvas.save()
            canvas.rotate(90f * item.quarters, x + w / 2, y + h / 2)
            val wide = kind.columns * square
            val high = kind.rows * square
            if (item.mirrored) canvas.scale(-1f, 1f, x + w / 2, y + h / 2)
            val drawn = picture("item${item.number}", x + (w - wide) / 2, y + (h - high) / 2, wide, high)
            canvas.restore()
            if (!drawn) words(name(item.number), x + 5f, y + 3f, w - 10f, h - if (counts(item, kind)) 26f else 6f)
        }
        // On top of all pictures, since a number can reach into the next square.
        for (item in items) {
            val kind = KINDS[item.number] ?: continue
            if (!counts(item, kind)) continue
            val turned = item.quarters % 2 != 0
            val right = left + (item.column + if (turned) kind.rows else kind.columns) * square - 4f
            val bottom = top + (item.row + if (turned) kind.columns else kind.rows) * square - 5f
            val text = "${item.count}"
            paint.typeface = null
            paint.textSize = 27f
            val width = paint.measureText(text) * 1.1f + 5f
            box(right - width + 2f, bottom - 22f, width, 25f, PLATE, 4f)
            label(text, right, bottom, 27f, if (kind.sort == Sort.Weapon && item.count == 0) RED else INK, RIGHT, bold = true)
        }
        return top + rows * square + 5f
    }

    /** What he has of ammunition, grenades and medicine, in the order of [KINDS], on tiles in at most two rows. */
    private fun Pen.totals(items: List<CaseItem>, hand: CaseItem?, top: Float) {
        val sums = LinkedHashMap<Int, Int>()
        for ((number, kind) in KINDS) {
            if (kind.sort in USED_UP) {
                val sum = items.sumOf { if (it.number == number) it.count.coerceAtLeast(1) else 0 }
                if (sum > 0) sums[number] = sum
            }
        }
        val shown = sums.entries.take(TILES * 2)
        val rows = if (shown.size > TILES) 2 else 1
        val height = (BOTTOM - top - (rows - 1) * GAP) / rows
        val columns = if (rows == 2) (shown.size + 1) / 2 else max(shown.size, 4)
        val width = (CASE_WIDTH - (columns - 1) * GAP) / columns
        shown.forEachIndexed { i, (number, sum) ->
            val x = CASE_LEFT + i % columns * (width + GAP)
            val y = top + i / columns * (height + GAP)
            val loads = hand != null && KINDS[hand.number]?.rounds == number
            box(x, y, width, height, if (loads) IN_HAND else FRAME, 10f)
            val kind = KINDS.getValue(number)
            if (rows == 1 || kind.columns > kind.rows) {
                val size = if (rows == 1) 48f else 38f
                picture(number, kind, x + 6f, y + 6f, width - 12f, height - size - 14f)
                label("$sum", x + width / 2, y + height - 9f, size, INK, CENTER, bold = true, width = width - 10f)
            } else {
                // A narrow picture has room for the number beside it, and can then be as high as the tile.
                picture(number, kind, x + 5f, y + 6f, width * .45f, height - 12f)
                label("$sum", x + width * .72f, y + height / 2 + 14f, 38f, INK, CENTER, bold = true, width = width * .45f)
            }
        }
    }

    /** An item as large as fits in the middle of a rectangle, or its name. */
    private fun Pen.picture(number: Int, kind: Kind, x: Float, y: Float, w: Float, h: Float) {
        val square = min(min(w / kind.columns, h / kind.rows), 70f)
        val wide = square * kind.columns
        val high = square * kind.rows
        if (!picture("item$number", x + (w - wide) / 2, y + (h - high) / 2, wide, high)) words(name(number), x, y, w, h)
    }

    /** Writes [text] in the middle of a rectangle, each word on a line of its own when there is room for that. */
    private fun Pen.words(text: String, x: Float, y: Float, w: Float, h: Float) {
        val words = if (w > h * 2) listOf(text) else text.split(' ')
        val size = min(h / words.size, 26f)
        words.forEachIndexed { i, word ->
            val line = y + h / 2 + (i - (words.size - 1) / 2f) * size + size * .35f
            label(word, x + w / 2, line, size * .9f, INK, CENTER, bold = true, width = w)
        }
    }

    internal enum class Sort { Weapon, Part, Ammunition, Grenade, Medicine, Food }

    /** An item of the case: its name in the game, its size in squares, and for a weapon the number of its rounds. */
    internal class Kind(val name: String, val columns: Int, val rows: Int, val sort: Sort, val rounds: Int = -1)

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
        private const val TOP_ROW = 24f
        private const val HEALTH_WIDTH = 330f
        private const val HAND_LEFT = 520f
        private const val HAND_WIDTH = 450f
        private const val TOP = 184f
        private const val BOTTOM = 776f
        private const val MAP_WIDTH = 550f
        private const val CASE_LEFT = 610f
        private const val CASE_WIDTH = 630f
        private const val CASE_HEIGHT = 390f
        private const val TILES = 8
        private const val GAP = 8f

        /** Units of the game's map to one of the drawing, near the player. */
        private const val NEAR = 16f

        /** How many numbers there are in a row of each list that comes with the map. */
        private const val SHEET = 5
        private const val SIGN = 4
        private const val GROUND_ROW = 16

        private val USED_UP = setOf(Sort.Ammunition, Sort.Grenade, Sort.Medicine)

        /** Stands for more than there can be: the weapon never runs out. */
        private const val ENDLESS = 1023

        private fun shows(rooms: Int, room: Int) = rooms ushr room and 1 != 0

        fun name(number: Int): String = KINDS[number]?.name ?: "Item"

        /** Whether there is no map and none to come: he has none yet, or the disc gives none. One that loads is not missing. */
        internal fun hasNoMap(v: GamePanelFrame, discToCome: Boolean) = v[Field.Room] < 0 || !discToCome

        /**
         * Where the player is on the map: across, down, and which way he looks in degrees from up. It goes by the triangle of
         * the room he stands on. Of two above each other that is the one nearest to his height. The last of a room's, which
         * is around everything, counts only without another.
         */
        internal fun spot(ground: FloatArray, v: GamePanelFrame): FloatArray? {
            val x = v[Field.East].toFloat()
            val z = -v[Field.North].toFloat()
            var row = -1
            var nearest = Float.MAX_VALUE
            for (at in 0..ground.size - GROUND_ROW step GROUND_ROW) {
                if (ground[at].toInt() != v[Field.Room]) continue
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
                val away = if (last) Float.MAX_VALUE else abs(height - v[Field.Height])
                if (row >= 0 && away >= nearest) continue
                row = at
                nearest = away
            }
            if (row < 0) return null
            val facing = v[Field.Facing] * PI / 180
            val east = sin(facing).toFloat()
            val south = -cos(facing).toFloat()
            val (xx, xz, x0) = ground.slice(row + 10..row + 12)
            val (zx, zz, z0) = ground.slice(row + 13..row + 15)
            val look = atan2(xx * east + xz * south, -(zx * east + zz * south)) * 180 / PI
            return floatArrayOf(xx * x + xz * z + x0, zx * x + zz * z + z0, look.toFloat())
        }

        /** Whether an item has a number in the case. The game has none on a weapon that never runs out. */
        internal fun counts(item: CaseItem, kind: Kind) =
            item.count != ENDLESS && (kind.sort == Sort.Weapon || kind.sort == Sort.Ammunition || item.count > 1)

        /** Everything that can lie in the case, by its number, in the order of the tiles. */
        internal val KINDS: Map<Int, Kind> = linkedMapOf(
            4 to Kind("Handgun Ammo", 2, 1, Sort.Ammunition), 24 to Kind("Shotgun Shells", 2, 1, Sort.Ammunition),
            7 to Kind("Rifle Ammo", 2, 1, Sort.Ammunition), 32 to Kind("TMP Ammo", 2, 1, Sort.Ammunition),
            0 to Kind("Magnum Ammo", 2, 1, Sort.Ammunition), 70 to Kind("Mine-Darts", 2, 1, Sort.Ammunition),
            26 to Kind("Handcannon Ammo", 2, 1, Sort.Ammunition),
            106 to Kind("Chicago Typewriter Ammo", 2, 1, Sort.Ammunition),
            17 to Kind("Bowgun Bolts", 4, 1, Sort.Ammunition), 114 to Kind("Arrows", 4, 1, Sort.Ammunition),
            1 to Kind("Hand Grenade", 1, 2, Sort.Grenade), 2 to Kind("Incendiary Grenade", 1, 2, Sort.Grenade),
            14 to Kind("Flash Grenade", 1, 2, Sort.Grenade),
            5 to Kind("First Aid Spray", 1, 2, Sort.Medicine), 21 to Kind("Mixed Herbs (G+R+Y)", 1, 2, Sort.Medicine),
            20 to Kind("Mixed Herbs (G+R)", 1, 2, Sort.Medicine), 22 to Kind("Mixed Herbs (G+Y)", 1, 2, Sort.Medicine),
            168 to Kind("Mixed Herbs (R+Y)", 1, 2, Sort.Medicine), 6 to Kind("Green Herb", 1, 2, Sort.Medicine),
            18 to Kind("Green Herb (x2)", 1, 2, Sort.Medicine), 19 to Kind("Green Herb (x3)", 1, 2, Sort.Medicine),
            25 to Kind("Red Herb", 1, 2, Sort.Medicine), 28 to Kind("Yellow Herb", 1, 2, Sort.Medicine),
            149 to Kind("Black Bass", 1, 3, Sort.Food), 151 to Kind("Black Bass (L)", 2, 6, Sort.Food),
            8 to Kind("Chicken Egg", 1, 1, Sort.Food), 9 to Kind("Brown Chicken Egg", 1, 1, Sort.Food),
            10 to Kind("Gold Chicken Egg", 1, 1, Sort.Food), 12 to Kind("Plaga Sample", 1, 2, Sort.Part),
            35 to Kind("Handgun", 3, 2, Sort.Weapon, 4), 33 to Kind("Punisher", 3, 2, Sort.Weapon, 4),
            64 to Kind("Punisher", 3, 2, Sort.Weapon, 4), 34 to Kind("Punisher w/ Silencer", 2, 2, Sort.Weapon, 4),
            37 to Kind("Red9", 4, 2, Sort.Weapon, 4), 39 to Kind("Blacktail", 3, 2, Sort.Weapon, 4),
            3 to Kind("Matilda", 5, 2, Sort.Weapon, 4), 41 to Kind("Broken Butterfly", 4, 2, Sort.Weapon, 0),
            42 to Kind("Killer7", 4, 2, Sort.Weapon, 0), 44 to Kind("Shotgun", 8, 2, Sort.Weapon, 24),
            148 to Kind("Riot Gun", 8, 2, Sort.Weapon, 24), 45 to Kind("Striker", 5, 2, Sort.Weapon, 24),
            71 to Kind("Shotgun", 6, 2, Sort.Weapon, 24), 46 to Kind("Rifle", 9, 1, Sort.Weapon, 7),
            47 to Kind("Rifle (semi-auto)", 7, 2, Sort.Weapon, 7), 48 to Kind("TMP", 3, 2, Sort.Weapon, 32),
            62 to Kind("Custom TMP", 4, 2, Sort.Weapon, 32), 52 to Kind("Chicago Typewriter", 7, 3, Sort.Weapon, 106),
            83 to Kind("Chicago Typewriter", 7, 3, Sort.Weapon, 106), 54 to Kind("Mine Thrower", 5, 2, Sort.Weapon, 70),
            55 to Kind("Handcannon", 4, 2, Sort.Weapon, 26), 53 to Kind("Rocket Launcher", 8, 2, Sort.Part),
            23 to Kind("Rocket Launcher (Special)", 8, 2, Sort.Part), 109 to Kind("Infinite Launcher", 8, 2, Sort.Part),
            65 to Kind("P.R.L. 412", 7, 3, Sort.Part), 16 to Kind("Bowgun", 5, 3, Sort.Weapon, 17),
            82 to Kind("Krauser's Bow", 7, 3, Sort.Weapon, 114), 56 to Kind("Combat Knife", 1, 3, Sort.Part),
            63 to Kind("Silencer (Handgun)", 2, 1, Sort.Part), 66 to Kind("Stock (Red9)", 3, 1, Sort.Part),
            67 to Kind("Stock (TMP)", 2, 2, Sort.Part), 68 to Kind("Scope (Rifle)", 3, 1, Sort.Part),
            69 to Kind("Scope (semi-auto rifle)", 3, 1, Sort.Part), 170 to Kind("Scope (Mine Thrower)", 2, 2, Sort.Part),
            197 to Kind("Infrared Scope", 3, 1, Sort.Part),
        )
    }
}
