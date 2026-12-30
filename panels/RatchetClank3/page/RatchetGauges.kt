// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.LinearGradient
import android.graphics.Path
import android.graphics.Shader
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.INK
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.i18n.I18n
import java.util.Locale
import kotlin.math.ceil
import kotlin.math.cos
import kotlin.math.min
import kotlin.math.sin

/**
 * Ratchet & Clank: Up Your Arsenal: nanotech, bolts, the area's map, and the weapons, in the game's letters. Nanotech, the bolts and the weapon in
 * hand are the game's own gauges, larger: its plates, its icons and its digits. Below the weapon every other one the player owns has a place,
 * which stays the same while he switches and shoots, and is red when it runs low.
 */
internal class RatchetGauges : GameGauges() {
    /** The number of the weapon last held. It stays on the page while the wrench or a gadget is in his hand, for he draws it next. */
    private var last = 0

    /** Whether the map shows only what is near the player. */
    private var near = false

    /** The map, which is the first of the game's pictures in memory. */
    override val changing get() = GamePanelNative.DISC_PART shl 1

    override fun painted(v: GamePanelFrame): Int = RatchetClank3Frame(v).unexplored + 1

    /**
     * The map comes with the ground he has seen in white and the rest of it in grey, which the game darkens too. The icons
     * are grey, for the game to draw twice as bright and in one colour.
     */
    override fun recolour(name: String, pixels: IntArray) {
        if (name == "area") {
            for (i in pixels.indices) if (pixels[i] != 0) pixels[i] = if (pixels[i] == WHITE) SEEN else UNSEEN
        } else if (name == "bolt" || name.toIntOrNull() != null) {
            for (i in pixels.indices) {
                val light = ((pixels[i] and 0xff) * 2).coerceAtMost(255)
                pixels[i] = (pixels[i] and ALPHA) or (light shl 16) or (light * 0xc8 / 255 shl 8) or light * 0x6e / 255
            }
        }
    }

    override val gameFont: GameFont get() = WIDE

    private val larger = LargerLetters(WIDE, NARROW, DIGITS)

    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = larger.of(textures)

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        val panel = RatchetClank3Frame(v)
        if (panel.selected >= 0) last = Gun(v, panel.selected).number
        return false
    }

    override fun reset() {
        last = 0
    }

    override val bar = BarColours(GROUND, INK, ORANGE)

    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Health, Item.Money, Item.Weapon)

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = RatchetClank3Frame(v)
        nanotech(v)
        bolts(v)
        map(v)
        val guns = List(panel.weapons) { Gun(v, it) }
        hand(card(v, guns), panel.held)
        all(guns)
    }

    /** What the large card shows: a weapon, the number of something else that he has or holds, or both. */
    internal class Card(val gun: Gun?, val item: Int?)

    /** Without a weapon it is the wrench at least, which he always has. */
    internal fun card(v: GamePanelFrame, guns: List<Gun>): Card {
        val gun = guns.find { it.inHand } ?: guns.find { it.number == last }
        return Card(gun, RatchetClank3Frame(v).held.takeIf { it in OTHERS } ?: WRENCH.takeIf { gun == null })
    }

    // ---- The game's gauges ----

    /**
     * The game draws each of its gauges on a plate, a flat shape in a colour that lets the game through, with lines on it. All places on
     * a plate are in pixels of the game's picture, 640 by 480 of them, from the plate's upper left corner.
     */
    private class Plate(
        /** Which of the shapes it is: GamePanels::Corner::plate. The lines are the next one. */
        val shape: Int,
        val width: Float, val height: Float,
        /** How far its second end is from the first one, in the shape's own units. */
        val length: Float = 0f,
    ) {
        val paths = arrayOf(Path(), Path())
        var left = 0f
        var top = 0f
        var right = 1f
        var bottom = 1f

        /** Takes the shape from the numbers of the picture "plates": for each corner the shape, the end that it belongs to, and its place there. */
        fun read(numbers: FloatArray) {
            fun x(row: Int) = numbers[row * CORNER + 2] + numbers[row * CORNER + 1] * length
            fun y(row: Int) = numbers[row * CORNER + 3]
            val rows = 0 until numbers.size / CORNER
            val lines = rows.filter { numbers[it * CORNER].toInt() == shape + 1 }
            if (lines.isEmpty()) return
            left = lines.minOf(::x)
            top = lines.minOf(::y)
            right = lines.maxOf(::x)
            bottom = lines.maxOf(::y)
            for ((layer, path) in paths.withIndex()) {
                path.rewind()
                for (piece in rows.filter { numbers[it * CORNER].toInt() == shape + layer }.chunked(4)) {
                    // All of them go round the same way, so that none takes a part of its neighbour away.
                    val turn = piece.indices.sumOf { i ->
                        val next = piece[(i + 1) % piece.size]
                        (x(piece[i]) * y(next) - x(next) * y(piece[i])).toDouble()
                    }
                    (if (turn < 0) piece.reversed() else piece).forEachIndexed { i, row ->
                        if (i == 0) path.moveTo(x(row), y(row)) else path.lineTo(x(row), y(row))
                    }
                    path.close()
                }
            }
        }
    }

    private val nanotechPlate = Plate(0, 190f, 54f)
    private val weaponPlate = Plate(2, 196f, 51.6f, 3240f)
    private val boltPlate = Plate(4, 154f, 51.6f, -2528f)
    private var platesFrom: FloatArray? = null

    private fun Pen.plate(plate: Plate, x: Float, y: Float, k: Float) {
        val numbers = pictures.numbers("plates")
        if (numbers == null) {
            box(x, y, plate.width * k, plate.height * k, FRAME, 18f)
            return
        }
        if (numbers !== platesFrom) {
            for (each in arrayOf(nanotechPlate, weaponPlate, boltPlate)) each.read(numbers)
            platesFrom = numbers
        }
        canvas.save()
        canvas.translate(x, y)
        canvas.scale(plate.width * k / (plate.right - plate.left), plate.height * k / (plate.bottom - plate.top))
        canvas.translate(-plate.left, -plate.top)
        fill(PLATE)
        canvas.drawPath(plate.paths[0], paint)
        fill(LINES)
        canvas.drawPath(plate.paths[1], paint)
        canvas.restore()
    }

    /** A text whose capitals are [high] pixels of the game's picture. */
    private fun Pen.gameLabel(
        s: String, x: Float, y: Float, high: Float, k: Float, color: Int = CREAM, align: android.graphics.Paint.Align = CENTER, room: Float = Float.MAX_VALUE,
        font: GameFont = WIDE,
    ) = label(s, x, y, GameFont.size(high * k), color, align, width = room * k, font = font)

    private var shade: LinearGradient? = null
    private var shadeFrom = 0f
    private var shadeTo = 0f

    /** The game's bar gets lighter from its start to its end, however long it is. */
    private fun Pen.lit(x: Float, y: Float, w: Float, h: Float) {
        if (shade == null || shadeFrom != x || shadeTo != x + w) {
            shadeFrom = x
            shadeTo = x + w
            shade = LinearGradient(x, 0f, x + w, 0f, BAR_START, BAR_END, Shader.TileMode.CLAMP)
        }
        fill(BAR_END)
        paint.shader = shade
        canvas.drawRect(x, y, x + w, y + h, paint)
        paint.shader = null
    }

    private fun Pen.nanotech(v: GamePanelFrame) {
        val panel = RatchetClank3Frame(v)
        val k = mapWidth / nanotechPlate.width
        val x = mapLeft
        val y = start
        plate(nanotechPlate, x, y, k)
        val most = panel.capacity.coerceAtLeast(1)
        val full = (panel.health.toFloat() / most).coerceIn(0f, 1f) * 147.5f
        box(x + (22.2f + full) * k, y + 7f * k, (147.5f - full) * k, 24f * k, EMPTY, 0f)
        if (full > 0) lit(x + 22.2f * k, y + 7f * k, full * k, 24f * k)

        // At least two digits, as the game has them.
        val health = "%02d".format(Locale.ROOT, panel.health.coerceIn(0, 999))
        gameLabel(health, x + 75f * k, y + 29.3f * k, 20.3f, k, room = 58f, font = DIGITS)
        gameLabel("/$most", x + 105f * k, y + 28.5f * k, 12.6f, k, align = android.graphics.Paint.Align.LEFT, room = 58f, font = NARROW)

        gameLabel("EXP", x + 51f * k, y + 51.2f * k, 7.5f, k)
        val need = panel.experienceCap
        val done = if (need > 0) (panel.experience.toFloat() / need).coerceIn(0f, 1f) else 1f
        if (done > 0) box(x + 72.7f * k, y + 45.8f * k, 82f * done * k, 3.8f * k, ICON, 0f)
    }

    /** The bolts, and beside them in numbers what the thin line of the gauge above says. */
    private fun Pen.bolts(v: GamePanelFrame) {
        val panel = RatchetClank3Frame(v)
        val k = pick(2f, 2.3f)
        val w = boltPlate.width * k
        val x = mapLeft + mapWidth - w
        val y = row
        plate(boltPlate, x, y, k)
        gameLabel("${panel.money}", x + 95.4f * k, y + 25.4f * k, 12f, k, align = RIGHT, room = 80f)
        picture("bolt", x + (122.6f - 18.5f) * k, y + (25.7f - 17f) * k, 37f * k, 34f * k)

        val need = panel.experienceCap
        val room = mapWidth - w - 24f
        label("NEXT LEVEL", mapLeft + 4f, y + pick(38f, 44f), pick(28f, 32f), DIM, width = room, font = NARROW)
        label(if (need > 0) "${panel.experience}/$need" else "MAX", mapLeft + 4f, y + pick(80f, 92f), pick(38f, 44f), CREAM, width = room)
    }

    // ---- The map ----

    private fun Pen.map(v: GamePanelFrame) {
        val panel = RatchetClank3Frame(v)
        val left = mapLeft
        val top = mapTop
        val right = left + mapWidth
        val bottom = end
        box(left, top, right - left, bottom - top, FRAME, 18f)
        val centre = (left + right) / 2
        val middle = (top + bottom) / 2
        if (panel.unexplored < 0) {
            label("NO MAP OF THIS AREA", centre, middle + 12f, pick(34f, 40f), DIM, CENTER, width = right - left - 40f)
            return
        }
        onTap(left, top, right - left, bottom - top) { near = !near }
        canvas.save()
        path.rewind()
        path.moveTo(left + 6f, top + 6f)
        path.lineTo(right - 6f, top + 6f)
        path.lineTo(right - 6f, bottom - 6f)
        path.lineTo(left + 6f, bottom - 6f)
        path.close()
        canvas.clipPath(path)
        // Units to a pixel of the map, and the player's place from the map's centre.
        val k = if (near) pick(3f, 3.4f) else (min(right - left, bottom - top) - 12f) / 512
        val east = panel.east * k / 100
        val south = -panel.north * k / 100
        val x = if (near) centre - east else centre
        val y = if (near) middle - south else middle
        pictures.around(canvas, "area", x, y, k)
        label(I18n.get("secondScreen.gauges.tapZoom"), left + 18f, bottom - 18f, pick(28f, 32f), DIM, width = pick(250f, 330f), font = NARROW)
        enlarged(pick(1f, 1.2f), x + east, y + south) { arrow(x + east, y + south, panel.facing.toFloat()) }
        canvas.restore()
    }

    private fun Pen.arrow(x: Float, y: Float, degrees: Float) {
        canvas.save()
        canvas.rotate(degrees, x, y)
        path.rewind()
        path.moveTo(x, y - 21f)
        path.lineTo(x + 15f, y + 16f)
        path.lineTo(x, y + 8f)
        path.lineTo(x - 15f, y + 16f)
        path.close()
        stroke(GROUND, 8f)
        canvas.drawPath(path, paint)
        fill(WHITE)
        canvas.drawPath(path, paint)
        canvas.restore()
    }

    /**
     * The weapon in his hand on the game's plate, or the one he will draw next. While he holds something else, that has the line above it, and the
     * weapon is dull, so that nothing moves when he swings the wrench between two shots.
     */
    private fun Pen.hand(card: Card, held: Int) {
        val k = gunsWidth / weaponPlate.width
        val x = gunsLeft
        val y = start + TITLE
        val gun = card.gun
        val other = OTHERS[card.item]
        val title = other ?: gun?.let(::name) ?: ""
        val symbol = if (card.item == WRENCH && gun != null) 46f else 0f
        val wide = label(title, x + 4f, start + 40f, 42f, if (other == null || card.item == held) ORANGE else DIM, width = gunsWidth - 8f - symbol)
        if (symbol > 0) wrench(x + wide + 18f, start + 8f, 34f, ORANGE)
        plate(weaponPlate, x, y, k)
        if (gun == null) {
            if (card.item == WRENCH) wrench(x + 19f * k, y + 11f * k, 29f * k, CREAM)
            return
        }
        val color = if (runsLow(gun)) RED else if (gun.inHand) CREAM else DIM
        picture("${gun.number}", x + 14.7f * k, y + 8.6f * k, 37f * k, 34f * k)
        if (gun.most > 0) gameLabel("${gun.left}/${gun.most}", x + 119.2f * k, y + 25.1f * k, 12.6f, k, color, room = 118f)
        else gameLabel("NO AMMO NEEDED", x + 119.2f * k, y + 24f * k, 9f, k, DIM, room = 118f, font = NARROW)
        gameLabel("V${gun.version}", x + 164.7f * k, y + 47.4f * k, 9.4f, k, if (gun.inHand) CREAM else DIM, room = 32f)
        // How far it is to its next version, in the slanted window below the number.
        val from = 63.5f
        val until = from + 65f * gun.progress / 100
        path.rewind()
        path.moveTo(x + from * k, y + 45.4f * k)
        path.lineTo(x + (from + 5.5f) * k, y + 40.2f * k)
        path.lineTo(x + (until + 5.5f) * k, y + 40.2f * k)
        path.lineTo(x + until * k, y + 45.4f * k)
        path.close()
        fill(ICON)
        if (gun.progress > 0) canvas.drawPath(path, paint)
    }

    /** All his weapons in the order of the game's own menu, on tiles as large as there is room for. */
    private fun Pen.all(guns: List<Gun>) {
        if (guns.isEmpty()) return
        val columns = if (guns.size > 10) pick(5f, 4f).toInt() else if (guns.size > pick(3f, 4f)) ceil(guns.size / 2f).toInt() else pick(3f, 2f).toInt()
        val rows = (guns.size + columns - 1) / columns
        val width = (gunsWidth - (columns - 1) * GAP) / columns
        val top = start + TITLE + weaponPlate.height * gunsWidth / weaponPlate.width + 16f
        val height = ((end - top + GAP) / rows - GAP).coerceAtMost(pick(200f, 300f))
        guns.forEachIndexed { i, gun ->
            val x = gunsLeft + i % columns * (width + GAP)
            val y = top + i / columns * (height + GAP)
            if (gun.inHand) box(x - 4f, y - 4f, width + 8f, height + 8f, ORANGE, 18f)
            box(x, y, width, height, if (runsLow(gun)) ALARM else FRAME, 14f)
            val side = min(width - 12f, height - 50f)
            icon(gun, x + (width - side) / 2, y + (height - 38f - side) / 2, side)
            if (gun.most > 0) label("${gun.left}", x + width / 2, y + height - 14f, 36f, CREAM, CENTER, width = width - 12f)
        }
    }

    /** The game's picture of a weapon, or its name on a plain tile until there is one. */
    private fun Pen.icon(gun: Gun, x: Float, y: Float, side: Float) {
        if (picture("${gun.number}", x, y, side, side)) return
        val words = (NAMES[gun.number]?.first ?: "WEAPON").split(' ')
        if (side < 120) {
            // There is no room for more of it.
            label(words[0].take(4), x + side / 2, y + side / 2 + 11f, 32f, INK, CENTER, width = side)
            return
        }
        val size = side / 4
        words.forEachIndexed { i, word ->
            label(word, x + side / 2, y + side / 2 + (i - (words.size - 1) / 2f) * size + size * .35f, size, INK, CENTER, width = side)
        }
    }

    /** A plain drawing: the game shows no picture of the wrench. */
    private fun Pen.wrench(x: Float, y: Float, side: Float, color: Int) {
        val k = side / 100
        line(x + 17 * k, y + 85 * k, x + 49 * k, y + 51 * k, color, 15 * k)
        path.rewind()
        // The jaws are open to the upper right.
        for (i in 0..24) {
            val angle = Math.toRadians(-5.0 + i * 280 / 24)
            val px = x + (66 + 21 * cos(angle).toFloat()) * k
            val py = y + (34 + 21 * sin(angle).toFloat()) * k
            if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
        }
        stroke(color, 15 * k)
        canvas.drawPath(path, paint)
    }

    private fun name(gun: Gun): String {
        val (first, fifth) = NAMES[gun.number] ?: return "WEAPON"
        return when (gun.version) {
            1 -> first
            in 2..4 -> "$first V${gun.version}"
            5 -> fifth
            else -> "${LATER.getOrNull(gun.version - 6) ?: ""} $fifth".trim()
        }
    }

    private fun runsLow(gun: Gun) = gun.most > 0 && gun.left * 4 <= gun.most

    private companion object {
        const val WRENCH = 9

        /** What the game calls the things he holds that are no weapons, by their numbers. */
        val OTHERS = mapOf(
            WRENCH to "OMNIWRENCH", 11 to "HYPERSHOT", 18 to "REFRACTOR", 20 to "THE HACKER", 26 to "THE HACKER",
            30 to "TYHRRA-GUISE", 31 to "WARP PAD", 35 to "PDA",
        )

        /** The game's two fonts. It writes titles and numbers in the wide one, and everything else in the narrow one, each with a shadow. */
        val WIDE = GameFont(
            "wide", GameFont.Table("wide letters"), capital = 11f, base = 14f, gap = 1, stretch = 1.09f,
            under = GameFont.Under("wide", 0x80000000.toInt(), 3f, 2f), scale = 4, blur = .5f,
        )
        val NARROW = GameFont(
            "narrow", GameFont.Table("narrow letters"), capital = 11f, base = 13f, gap = 1, stretch = 1.09f,
            under = GameFont.Under("narrow", 0x80000000.toInt(), 2f, 1.5f), scale = 4, blur = .5f,
        )

        /** The large digits of the nanotech gauge. */
        val DIGITS = GameFont(
            "digits", GameFont.Rows(32, GameFont.Row(0, "0123456789", *IntArray(20) { (it + 1) / 2 * 32 })), capital = 31f, base = 31f, gap = 5,
            stretch = 1.19f, under = GameFont.Under("digits", 0x80000000.toInt(), 3f, 3f), scale = 4, blur = .5f,
        )

        /** The numbers of GamePanels::Corner. */
        const val CORNER = 4

        // The colours that the game gives to its gauges.
        const val CREAM = 0xfffecb65.toInt()
        const val PLATE = 0x66b76514
        const val LINES = 0x66de9922
        const val BAR_START = 0xc0b76514.toInt()
        const val BAR_END = 0xc0ffcc66.toInt()
        const val EMPTY = 0xb2000000.toInt()
        const val ICON = 0xe0ffc86e.toInt()

        const val GROUND = 0xff1d1108.toInt()
        const val FRAME = 0xff38220f.toInt()
        const val ALARM = 0xff93261b.toInt()
        const val DIM = 0xffc4ae96.toInt()
        const val ORANGE = 0xffffa63d.toInt()
        const val RED = 0xffff6550.toInt()
        const val WHITE = 0xffffffff.toInt()
        const val ALPHA = 0xff000000.toInt()
        const val SEEN = 0xfff0a540.toInt()
        const val UNSEEN = 0xff75624f.toInt()

        const val GAP = 10f

        /** What stands above the plate of the weapon. */
        const val TITLE = 58f

        /** The two columns. That of the map is wider in a high page. */
        val Pen.mapLeft get() = pick(40f, 34f)
        val Pen.mapWidth get() = pick(580f, 680f)
        val Pen.gunsLeft get() = pick(660f, 736f)
        val Pen.gunsWidth get() = pick(580f, 510f)
        val Pen.start get() = top + 22f
        val Pen.end get() = bottom - 22f

        /** Below the nanotech gauge, and below the bolts. */
        val Pen.row get() = start + mapWidth * 54f / 190f + 10f
        val Pen.mapTop get() = row + pick(2f, 2.3f) * 51.6f + 12f

        /** What the game calls its weapons, by their numbers: up to the fourth version, and from the fifth on. */
        val NAMES = mapOf(
            39 to ("SHOCK BLASTER" to "SHOCK CANNON"), 119 to ("NITRO LAUNCHER" to "NITRO ERUPTOR"),
            47 to ("N60 STORM" to "N90 HURRICANE"), 127 to ("PLASMA WHIP" to "QUANTUM WHIP"),
            55 to ("INFECTOR" to "INFECTO-BOMB"), 135 to ("SUCK CANNON" to "VORTEX CANNON"),
            71 to ("SPITTING HYDRA" to "TEMPEST"), 87 to ("AGENTS OF DOOM" to "AGENTS OF DREAD"),
            111 to ("FLUX RIFLE" to "SPLITTER RIFLE"), 63 to ("ANNIHILATOR" to "DECIMATOR"),
            103 to ("HOLO SHIELD GLOVE" to "ULTRASHIELD LAUNCHER"), 79 to ("DISC BLADE GUN" to "MULTI-DISC GUN"),
            95 to ("RIFT INDUCER" to "RIFT RIPPER"), 143 to ("QWACK-O-RAY" to "QWACK-O-BLITZER"),
            151 to ("RY3NO" to "RYNOCIRATOR"), 21 to ("MINITURRET GLOVE" to "MEGATURRET GLOVE"),
            17 to ("LAVA GUN" to "LIQUID NITROGEN GUN"), 22 to ("SHIELD CHARGER" to "TESLA BARRIER"),
            19 to ("BOUNCER" to "HEAVY BOUNCER"), 16 to ("PLASMA COIL" to "PLASMA STORM"),
        )

        /** What stands before the name of the sixth, the seventh and the eighth version. */
        val LATER = arrayOf("MEGA", "GIGA", "OMEGA")
    }
}
