// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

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
 * Ratchet & Clank: Up Your Arsenal: nanotech, bolts, the area's map, and the weapons. The one in hand is drawn large. Below
 * it every weapon the player owns has a place, which stays the same while he switches and shoots, and is red when it runs low.
 */
internal class RatchetGauges : GameGauges() {
    /** The number of the weapon last held. It stays on the page while the wrench or a gadget is in his hand, for he draws it next. */
    private var last = 0

    /** Whether the map shows only what is near the player. */
    private var near = false

    /** The map, which is the first of the game's pictures in memory. */
    override val changing get() = GamePanelNative.DISC_PART shl 1

    override fun painted(v: GamePanelFrame): Int = v[Field.Unexplored] + 1

    /**
     * The map comes with the ground he has seen in white and the rest of it in grey, which the game darkens too. The icons
     * are grey, for the game to draw twice as bright.
     */
    override fun recolour(name: String, pixels: IntArray) {
        for (i in pixels.indices) {
            val c = pixels[i]
            pixels[i] = when {
                name != "area" -> (c and ALPHA) or ((c and 0xff) * 2).coerceAtMost(255) * 0x010101
                c == 0 -> 0
                else -> if (c == WHITE) SEEN else UNSEEN
            }
        }
    }

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        if (v[Field.Selected] >= 0) last = Gun(v, v[Field.Selected]).number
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
        health(v)
        map(v)
        val guns = List(v[Field.Weapons]) { Gun(v, it) }
        hand(card(v, guns), v[Field.Held])
        all(guns)
    }

    /** What the large card shows: a weapon, the number of something else that he has or holds, or both. */
    internal class Card(val gun: Gun?, val item: Int?)

    /** Without a weapon it is the wrench at least, which he always has. */
    internal fun card(v: GamePanelFrame, guns: List<Gun>): Card {
        val gun = guns.find { it.inHand } ?: guns.find { it.number == last }
        return Card(gun, v[Field.Held].takeIf { it in OTHERS } ?: WRENCH.takeIf { gun == null })
    }

    private fun Pen.health(v: GamePanelFrame) {
        val most = v[Field.Capacity].coerceAtLeast(1)
        val color = if (v[Field.Health] * 4 <= most) RED else CYAN
        val x = mapLeft
        val right = x + mapWidth
        label("NANOTECH", x, pick(58f, -70f), pick(28f, 34f), DIM, bold = true)
        label("${v[Field.Health]}", x + pick(180f, 216f), pick(148f, 38f), pick(104f, 128f), color, RIGHT, bold = true, width = pick(180f, 216f))
        label("/ $most", x + pick(192f, 230f), pick(148f, 38f), pick(46f, 58f), DIM, bold = true, width = pick(95f, 120f))
        label("BOLTS", right, pick(58f, -70f), pick(28f, 34f), DIM, RIGHT, bold = true)
        label("%,d".format(Locale.US, v[Field.Money]), right, pick(140f, 28f), pick(66f, 86f), GOLD, RIGHT, bold = true, width = pick(275f, 310f))
        meter(x, pick(168f, 60f), mapWidth, pick(24f, 30f), v[Field.Health], most, color)
        val need = v[Field.ExperienceCap]
        val next = pick(234f, 138f)
        label("NEXT LEVEL", x, next, pick(26f, 34f), DIM, bold = true)
        label(if (need > 0) "${v[Field.Experience]} / $need" else "MAX", right, next, pick(26f, 34f), INK, RIGHT, bold = true, width = pick(170f, 222f))
        meter(x + pick(175f, 216f), next - pick(16f, 21f), pick(225f, 240f), pick(12f, 18f), if (need > 0) v[Field.Experience] else 1, need.coerceAtLeast(1), GOLD)
    }

    private fun Pen.meter(x: Float, y: Float, w: Float, h: Float, value: Int, most: Int, color: Int) {
        box(x, y, w, h, OFF, h / 2)
        if (value > 0) box(x, y, (w * value / most).coerceIn(h, w), h, color, h / 2)
    }

    private fun Pen.map(v: GamePanelFrame) {
        val left = mapLeft
        val top = mapTop
        val right = left + mapWidth
        val bottom = end
        box(left, top, right - left, bottom - top, FRAME, 18f)
        val centre = (left + right) / 2
        val middle = (top + bottom) / 2
        if (v[Field.Unexplored] < 0) {
            label("NO MAP OF THIS AREA", centre, middle + 12f, pick(34f, 40f), DIM, CENTER, bold = true)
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
        val east = v[Field.East] * k / 100
        val south = -v[Field.North] * k / 100
        val x = if (near) centre - east else centre
        val y = if (near) middle - south else middle
        pictures.around(canvas, "area", x, y, k)
        label(I18n.get("secondScreen.gauges.tapZoom"), left + 18f, bottom - 18f, pick(22f, 28f), DIM, bold = true, width = pick(250f, 330f))
        enlarged(pick(1f, 1.2f), x + east, y + south) { arrow(x + east, y + south, v[Field.Facing].toFloat()) }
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
     * The weapon in his hand, or the one he will draw next. While he holds something else, that has a line of its own, so that
     * nothing moves when he swings the wrench between two shots.
     */
    private fun Pen.hand(card: Card, held: Int) {
        val top = pick(30f, -98f)
        box(gunsLeft, top, gunsWidth, pick(262f, 366f), FRAME, 18f)
        val x = gunsLeft + 22f
        val w = gunsWidth - 44f
        val right = x + w
        val gun = card.gun
        val other = OTHERS[card.item]
        val side = pick(150f, 190f)
        if (gun == null) {
            label(other ?: "", x, top + pick(48f, 54f), pick(40f, 46f), if (card.item == held) ORANGE else DIM, bold = true, width = w)
            if (card.item == WRENCH) wrench(x, top + pick(62f, 80f), pick(150f, 240f), INK)
            return
        }
        label(name(gun), x, top + pick(48f, 54f), pick(40f, 46f), if (gun.inHand) ORANGE else DIM, bold = true, width = w)
        icon(gun, x, top + pick(62f, 72f), side)
        if (other != null) {
            label(other, right, top + pick(76f, 96f), pick(26f, 30f), ORANGE, RIGHT, bold = true)
            if (card.item == WRENCH) wrench(right - pick(232f, 266f), top + pick(50f, 66f), pick(30f, 34f), ORANGE)
        }
        val color = if (gun.inHand || runsLow(gun)) colour(gun) else DIM
        if (gun.most <= 0) {
            label("NO AMMO NEEDED", right, top + pick(150f, 180f), 36f, DIM, RIGHT, bold = true, width = pick(330f, 262f))
        } else if (high) {
            // The column is narrower, because the map is larger.
            label("${gun.left}", right, top + 206f, 136f, color, RIGHT, bold = true, width = 258f)
            label("/ ${gun.most}", right, top + 268f, 60f, DIM, RIGHT, bold = true, width = 200f)
            meter(x, top + 288f, w, 26f, gun.left, gun.most, color)
        } else {
            label("/ ${gun.most}", right - 120f, 206f, 50f, DIM, bold = true, width = 120f)
            label("${gun.left}", right - 132f, 206f, 122f, color, RIGHT, bold = true, width = 235f)
            meter(x + 168f, 224f, w - 168f, 20f, gun.left, gun.most, color)
        }
        // How far it is to its next version.
        meter(x, top + pick(234f, 330f), w, pick(10f, 14f), gun.progress, 100, GOLD)
    }

    /** All his weapons in the order of the game's own menu, on tiles as large as there is room for. */
    private fun Pen.all(guns: List<Gun>) {
        if (guns.isEmpty()) return
        val columns = if (guns.size > 10) 5 else if (guns.size > pick(3f, 4f)) ceil(guns.size / 2f).toInt() else pick(3f, 2f).toInt()
        val rows = (guns.size + columns - 1) / columns
        val width = (gunsWidth - (columns - 1) * GAP) / columns
        val top = pick(312f, 288f)
        val height = ((end - top + GAP) / rows - GAP).coerceAtMost(pick(200f, 300f))
        guns.forEachIndexed { i, gun ->
            val x = gunsLeft + i % columns * (width + GAP)
            val y = top + i / columns * (height + GAP)
            if (gun.inHand) box(x - 4f, y - 4f, width + 8f, height + 8f, ORANGE, 18f)
            box(x, y, width, height, if (runsLow(gun)) ALARM else FRAME, 14f)
            val side = min(width - 12f, height - 50f)
            icon(gun, x + (width - side) / 2, y + (height - 38f - side) / 2, side)
            if (gun.most > 0) label("${gun.left}", x + width / 2, y + height - 12f, 38f, INK, CENTER, bold = true, width = width - 12f)
        }
    }

    /** The game's picture of a weapon, or its name on a plain tile until there is one. */
    private fun Pen.icon(gun: Gun, x: Float, y: Float, side: Float) {
        if (picture("${gun.number}", x, y, side, side)) return
        val words = (NAMES[gun.number]?.first ?: "WEAPON").split(' ')
        if (side < 120) {
            // There is no room for more of it.
            label(words[0].take(4), x + side / 2, y + side / 2 + 11f, 32f, INK, CENTER, bold = true, width = side)
            return
        }
        val size = side / 4
        words.forEachIndexed { i, word ->
            label(word, x + side / 2, y + side / 2 + (i - (words.size - 1) / 2f) * size + size * .35f, size, INK, CENTER, bold = true, width = side)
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

    private fun colour(gun: Gun) = if (runsLow(gun)) RED else INK

    private companion object {
        const val WRENCH = 9

        /** What the game calls the things he holds that are no weapons, by their numbers. */
        val OTHERS = mapOf(
            WRENCH to "OMNIWRENCH", 11 to "HYPERSHOT", 18 to "REFRACTOR", 20 to "THE HACKER", 26 to "THE HACKER",
            30 to "TYHRRA-GUISE", 31 to "WARP PAD", 35 to "PDA",
        )

        const val GROUND = 0xff1d1108.toInt()
        const val FRAME = 0xff38220f.toInt()
        const val OFF = 0xff553619.toInt()
        const val ALARM = 0xff93261b.toInt()
        const val DIM = 0xffc4ae96.toInt()
        const val ORANGE = 0xffffa63d.toInt()
        const val GOLD = 0xffffd35c.toInt()
        const val CYAN = 0xff63dcff.toInt()
        const val RED = 0xffff6550.toInt()
        const val WHITE = 0xffffffff.toInt()
        const val ALPHA = 0xff000000.toInt()
        const val SEEN = 0xfff0a540.toInt()
        const val UNSEEN = 0xff75624f.toInt()

        const val GAP = 10f

        /** The two columns. That of the map is wider in a high page. */
        val Pen.mapLeft get() = pick(40f, 34f)
        val Pen.mapWidth get() = pick(580f, 680f)
        val Pen.mapTop get() = pick(258f, 166f)
        val Pen.gunsLeft get() = pick(660f, 736f)
        val Pen.gunsWidth get() = pick(580f, 510f)
        val Pen.end get() = pick(776f, 898f)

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
