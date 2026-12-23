// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import kotlin.math.floor

/** Armored Core 3: armour points, temperature, the generator's charge and the weapons the machine carries. */
internal class ArmoredCoreGauges : GameGauges() {
    private val energy = History()

    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> {
        val cockpit = textures["cockpit"] ?: return emptyMap()
        return mapOf(
            "ap" to Bitmap.createBitmap(cockpit, 68, 167, 188, 34),
            "bay" to Bitmap.createBitmap(cockpit, 69, 202, 187, 54),
        )
    }

    override fun sample(v: GamePanelFrame, now: Long): Boolean = energy.add(v[Field.Energy], now)

    override fun reset() = energy.clear()

    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Health, Item.Heat, Item.Energy, Item.Weapon, Item.Ammunition)

    override val bar = BarColours(SCREEN, CREAM, ACCENT)

    override fun Pen.ground() {
        canvas.drawColor(SCREEN)
        var y = floor(top / 50) * 50
        while (y < bottom) {
            line(left, y, right, y, 0x18ffb040)
            y += 50
        }
        var x = floor(left / 50) * 50
        while (x < right) {
            line(x, top, x, bottom, 0x18ffb040)
            x += 50
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val charge = v[Field.Energy]
        val charging = v[Field.Charging] != 0
        val light = if (charging) RED else ACCENT
        label("CORE STATUS", 45f, 66f, 34f, ACCENT, bold = true)
        line(312f, 54f, 880f, 54f, EDGE, 3f)
        label("WEAPON SYSTEMS", 1230f, 66f, 34f, GREEN, RIGHT, bold = true)
        if (!picture("ap", 39f, 100f, 622f, 137f)) {
            box(39f, 100f, 622f, 137f, 0xff36271b.toInt())
            label("AP", 75f, 197f, 58f, ACCENT, bold = true)
        }
        label(v[Field.Health].toString(), 629f, 211f, 107f, CREAM, RIGHT, bold = true)
        line(44f, 272f, 661f, 272f, EDGE)
        label("TEMPERATURE", 46f, 341f, 33f, ACCENT, bold = true)
        label("${v[Field.Heat]} °C", 652f, 348f, 64f, CREAM, RIGHT, bold = true)
        line(44f, 380f, 661f, 380f, EDGE)
        label(if (charging) "RECHARGING" else "GENERATOR", 46f, 458f, 34f, light, bold = true)
        label("$charge%", 652f, 466f, 66f, CREAM, RIGHT, bold = true)
        for (i in 0 until 25) box(47f + i * 24.4f, 501f, 20f, 40f, if (i * 4 < charge) light else OFF, 2f)
        graph(energy, 49f, 590f, 603f, 106f, 100, light)
        label("ENERGY   /   LAST 30 S", 48f, 751f, 26f, ACCENT, bold = true)
        line(693f, 98f, 693f, 752f, EDGE)
        weapons(List(v[Field.Weapons]) { Weapon(v, it) })
    }

    /** The weapons share the height of the page. One that needs no rounds takes only a line, below the others. */
    private fun Pen.weapons(all: List<Weapon>) {
        if (all.isEmpty()) {
            frame(TOP, 153f)
            label("NO WEAPONS", TEXT, TOP + 90f, 37f, IDLE, bold = true)
            return
        }
        val (counted, endless) = all.partition { it.most > 0 }
        val lines = if (counted.isEmpty()) emptyList() else endless
        val tall = counted.ifEmpty { endless }
        val pitch = (BOTTOM + GAP - TOP - lines.size * (LINE + GAP)) / tall.size
        var y = TOP
        for (weapon in tall) {
            if (pitch > 240) bay(weapon, y, pitch - GAP) else row(weapon, y, pitch - GAP)
            y += pitch
        }
        for (weapon in lines) {
            frame(y, LINE)
            label(weapon.kind, TEXT, y + 51f, 34f, CREAM, bold = true, width = 240f)
            label("NO LIMIT", 1204f, y + 51f, 34f, CREAM, RIGHT, bold = true)
            y += LINE + GAP
        }
    }

    /** One weapon with room for its count in large figures and as many rows of blocks below as fit. */
    private fun Pen.bay(weapon: Weapon, y: Float, height: Float) {
        val k = (height / 299).coerceAtMost(1.25f)
        val color = colour(weapon)
        frame(y, 153 * k)
        label(weapon.kind, TEXT, y + 62 * k, 37 * k, color, bold = true, width = 425f)
        label(state(weapon), TEXT, y + 112 * k, 28 * k, color, bold = true, width = 375f)
        disc(1180f, y + 105 * k, 13 * k, color)
        if (weapon.most == 0) {
            label("NO LIMIT", 740f, y + 250 * k, 80 * k, color, bold = true, width = 490f)
            return
        }
        label(weapon.left.toString(), 740f, y + 254 * k, 96 * k, color, bold = true, width = 290f)
        label("/  ${weapon.most}", 1226f, y + 250 * k, 50 * k, align = RIGHT, bold = true, width = 180f)
        val top = y + 274 * k
        val blocks = 25 * ((y + height - top + 12) / 37).toInt().coerceAtLeast(1)
        for (i in 0 until blocks) {
            val full = i * weapon.most < weapon.left * blocks
            box(744f + i % 25 * 19.4f, top + i / 25 * 37, 15f, 25f, if (full) color else OFF, 2f)
        }
    }

    /** One of many weapons, all of it inside its frame. */
    private fun Pen.row(weapon: Weapon, y: Float, height: Float) {
        val color = colour(weapon)
        frame(y, height)
        label(weapon.kind, TEXT, y + height * .34f, (height * .29f).coerceAtMost(40f), color, bold = true, width = 390f)
        label(weapon.mount.label, TEXT, y + height * .74f, (height * .2f).coerceAtMost(28f), color, bold = true, width = 175f)
        if (weapon.inHand) disc(1194f, y + height * .24f, 11f, color)
        val large = (height * .48f).coerceAtMost(76f)
        label(weapon.left.toString(), 1090f, y + height * .79f, large, color, RIGHT, bold = true, width = 130f)
        val small = (height * .26f).coerceAtMost(40f)
        label("/ ${weapon.most}", 1204f, y + height * .77f, small, align = RIGHT, bold = true, width = 104f)
        box(TEXT, y + height * .87f, 424f, 8f, OFF, 4f)
        box(TEXT, y + height * .87f, 424f * weapon.left / weapon.most, 8f, color, 4f)
    }

    private fun Pen.frame(y: Float, height: Float) {
        if (!picture("bay", 724f, y, 516f, height)) box(724f, y, 516f, height, 0xff2b2620.toInt())
    }

    private fun colour(weapon: Weapon) = when {
        weapon.most > 0 && weapon.left == 0 -> RED
        weapon.inHand -> GREEN
        else -> IDLE
    }

    private fun state(weapon: Weapon) =
        weapon.mount.label + if (weapon.most > 0 && weapon.left == 0) "  ·  EMPTY" else if (weapon.inHand) "  ·  EQUIPPED" else ""

    private companion object {
        const val SCREEN = 0xff130f0a.toInt()
        const val ACCENT = 0xffff9f44.toInt()
        const val GREEN = 0xff76ff98.toInt()
        const val CREAM = 0xffffe7ba.toInt()
        const val EDGE = 0xff8d5426.toInt()
        const val IDLE = 0xffb0bdaf.toInt()
        const val RED = 0xffff5a41.toInt()
        const val OFF = 0xff483423.toInt()

        /** The column of weapons, the space between two of them, and the height of one without a count. */
        const val TOP = 98f
        const val BOTTOM = 752f
        const val GAP = 28f
        const val LINE = 78f

        /** Where text starts in a frame, clear of its cut corner. */
        const val TEXT = 780f
    }
}
