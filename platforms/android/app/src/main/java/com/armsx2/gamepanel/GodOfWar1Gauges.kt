// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/**
 * The first God of War: health, magic, rage and red orbs as in the second, what the orbs buy, and the finds that add to
 * health and magic. What the player does not have yet is a question mark without a name, as in the game's own menu.
 */
internal class GodOfWar1Gauges : GodOfWarStyle() {
    /** One of the things red orbs improve. Its [letter] stands in for the [icon] until that is there. */
    private class Look(val name: String, val icon: String, val letter: String)

    // In the order of the reader's relics.
    private val looks = listOf(
        Look("BLADES OF CHAOS", "chaos", "C"),
        Look("POSEIDON'S RAGE", "poseidon", "P"),
        Look("MEDUSA'S GAZE", "medusa", "M"),
        Look("ZEUS' FURY", "zeus", "Z"),
        Look("BLADE OF ARTEMIS", "artemis", "A"),
        Look("ARMY OF HADES", "hades", "H"),
    )

    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Health, Item.Magic, Item.Rage, Item.Money)

    override fun Pen.draw(v: GamePanelFrame) {
        borders()
        if (vitals(v)) looks.getOrNull(v[Field.Spell])?.let { emblem(it, 142f, 235f, 104f, Pen.GOLD) }
        meter("RAGE", v[Field.Rage], 100, 382f, 0xffff880f.toInt())
        line(798f, 85f, 798f, 442f, 0x99cba161.toInt(), 3f)
        redOrbs(v[Field.Money])

        val relics = minOf(v[Field.Weapons], looks.size)
        line(45f, 464f, 1235f, 464f, Pen.GOLD, 3f)
        for (i in 0 until relics) relic(looks[i], Relic(v, i), 142f + i * 199)
        if (relics > 0) line(45f, 633f, 1235f, 633f, Pen.GOLD, 3f)

        val y = if (relics > 0) 0f else -85f
        val finds = v[Field.Keys] > 0 || v[Field.Trident] != 0
        collection("GORGON EYES", "eye", "HEALTH", v[Field.Eyes], if (finds) 235f else 340f, y, 0xff9be44e.toInt())
        collection("PHOENIX FEATHERS", "feather", "MAGIC", v[Field.Feathers], if (finds) 661f else 940f, y, 0xff6acbff.toInt())
        if (finds) finds(v[Field.Keys], v[Field.Trident] != 0, y)
    }

    private fun Pen.emblem(look: Look, x: Float, y: Float, size: Float, color: Int) {
        if (picture(look.icon, x - size / 2, y - size / 2, size, size, color)) return
        inscription(look.letter, x, y + size * 0.26f, size * 0.75f, color, Pen.CENTER)
    }

    private fun Pen.relic(look: Look, relic: Relic, x: Float) {
        val owned = relic.level > 0
        val cx = if (owned) x - 38 else x
        disc(cx, 524f, 49f, Pen.BLACK)
        disc(cx, 524f, 46f, if (relic.inHand) Pen.GOLD else BRONZE)
        disc(cx, 524f, 39f, if (relic.inHand) 0xff8e1408.toInt() else 0xff2a160c.toInt())
        if (!owned) {
            inscription("?", cx, 543f, 54f, BRONZE, Pen.CENTER)
            return
        }
        emblem(look, cx, 524f, 58f, if (relic.inHand) IVORY else Pen.GOLD)
        inscription("LV", x + 22, 517f, 24f, Pen.GOLD)
        inscription("${relic.level}", x + 22, 555f, 42f, IVORY)
        inscription(look.name, x, 596f, 22f, if (relic.inHand) IVORY else Pen.GOLD, Pen.CENTER, 178f)
        val next = if (relic.cost == 0) "MAX" else "${number(relic.missing)} TO LV ${relic.level + 1}"
        inscription(next, x, 621f, 21f, if (relic.cost == 0) Pen.GOLD else 0xffff7a62.toInt(), Pen.CENTER, 178f)
    }

    /** Six make a set, and each of the three sets there are makes a meter longer. */
    private fun Pen.collection(name: String, icon: String, meter: String, count: Int, x: Float, y: Float, color: Int) {
        val all = count >= 18
        // The feather's picture is twice as wide as it is high.
        val wide = if (icon == "feather") 62f else 40f
        val high = if (icon == "feather") 31f else 40f
        inscription(name, x, y + 667, 26f, IVORY, Pen.CENTER)
        for (i in 0..5) {
            val cx = x + (i - 2.5f) * 64
            disc(cx, y + 696, 23f, Pen.BLACK)
            disc(cx, y + 696, 21f, Pen.GOLD)
            disc(cx, y + 696, 18f, 0xff341d10.toInt())
            if (!all && i >= count % 6) continue
            if (picture(icon, cx - wide / 2, y + 696 - high / 2, wide, high)) continue
            disc(cx, y + 696, 15f, color)
            disc(cx - 4, y + 691, 5f, IVORY)
        }
        inscription(if (all) "ALL FOUND" else "${6 - count % 6} MORE FOR $meter", x, y + 743, 22f, color, Pen.CENTER)
    }

    /** What the game lists among the player's items besides the eyes and the feathers. */
    private fun Pen.finds(keys: Int, trident: Boolean, y: Float) {
        line(882f, y + 650, 882f, y + 738, 0x99cba161.toInt(), 3f)
        val both = keys > 0 && trident
        // The game counts a third muse key when both have been used.
        if (keys > 0) find("MUSE KEYS", "muse", if (keys > 2) "USED" else "$keys / 2", if (both) 974f else 1060f, y)
        if (trident) find("TRIDENT", "trident", "", if (both) 1150f else 1060f, y)
    }

    private fun Pen.find(name: String, icon: String, count: String, x: Float, y: Float) {
        inscription(name, x, y + 667, 26f, IVORY, Pen.CENTER, 170f)
        if (!picture(icon, x - 24, y + 672, 48f, 48f, Pen.GOLD)) {
            disc(x, y + 696, 15f, Pen.GOLD)
            disc(x, y + 696, 11f, BRONZE)
        }
        inscription(count, x, y + 743, 22f, Pen.GOLD, Pen.CENTER)
    }
}
