// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/**
 * The first God of War: health, magic, rage and red orbs as in the second, what the orbs buy, and the finds that add to
 * health and magic. What the player does not have yet is a question mark without a name, as in the game's own menu.
 */
internal class GodOfWar1Gauges : GodOfWarStyle() {
    /** One of the things red orbs improve, with its name on two lines. Its [letter] stands in for the [icon] until that is there. */
    private class Look(val name: String, val icon: String, val letter: String)

    // In the order of the reader's relics.
    private val looks = listOf(
        Look("BLADES\nOF CHAOS", "chaos", "C"),
        Look("POSEIDON'S\nRAGE", "poseidon", "P"),
        Look("MEDUSA'S\nGAZE", "medusa", "M"),
        Look("ZEUS'\nFURY", "zeus", "Z"),
        Look("BLADE OF\nARTEMIS", "artemis", "A"),
        Look("ARMY OF\nHADES", "hades", "H"),
    )

    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Health, Item.Magic, Item.Rage, Item.Money)

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = GodOfWarFrame(v)
        borders()
        val relics = minOf(panel.weapons, looks.size)
        val finds = panel.keys > 0 || panel.trident != 0
        // From below: the finds, what the orbs buy, and the gauges in the rest.
        val large = if (relics == 0 && !finds) 1.35f else 1f
        val findsAt = at(800f) - BAND - grow(106f, 190f) * large
        val relicsAt = if (relics > 0) findsAt - grow(210f, 276f) else findsAt
        gauges(v, relicsAt) { looks.getOrNull(panel.spell)?.let { emblem(it, 142f, 235f, 104f, Pen.GOLD) } }
        for (i in 0 until relics) relic(looks[i], Relic(v, i), 142f + i * 199, relicsAt)
        if (relics > 0) line(45f, findsAt, 1235f, findsAt, Pen.GOLD, 3f)
        val eyes = if (finds) 235f else 340f
        val feathers = if (finds) 661f else 940f
        enlarged(large, eyes, findsAt) { collection("GORGON EYES", "eye", "HEALTH", panel.eyes, eyes, findsAt, 0xff9be44e.toInt()) }
        enlarged(large, feathers, findsAt) { collection("PHOENIX FEATHERS", "feather", "MAGIC", panel.feathers, feathers, findsAt, 0xff6acbff.toInt()) }
        if (finds) finds(panel.keys, panel.trident != 0, findsAt)
    }

    private fun Pen.emblem(look: Look, x: Float, y: Float, size: Float, color: Int) {
        if (picture(look.icon, x - size / 2, y - size / 2, size, size, color)) return
        inscription(look.letter, x, y + size * 0.26f, size * 0.75f, color, Pen.CENTER)
    }

    /** One of the things that orbs improve, below the line at [top]: its level, its name on two lines, and the orbs that the next level takes. */
    private fun Pen.relic(look: Look, relic: Relic, x: Float, top: Float) {
        val owned = relic.level > 0
        val cx = if (owned) x - 36 else x
        val radius = grow(47f, 58f)
        val y = top + 10 * tall + radius
        disc(cx, y, radius + 2, Pen.BLACK)
        disc(cx, y, radius - 1, if (relic.inHand) Pen.GOLD else BRONZE)
        disc(cx, y, radius - 8, if (relic.inHand) 0xff8e1408.toInt() else 0xff2a160c.toInt())
        if (!owned) {
            inscription("?", cx, y + 19, 56f, BRONZE, Pen.CENTER)
            return
        }
        emblem(look, cx, y, radius * 1.22f, if (relic.inHand) IVORY else Pen.GOLD)
        inscription("LV", x + 28, y - 8 * tall, 28f, Pen.GOLD)
        inscription("${relic.level}", x + 28, y + 34 * tall, 46f * tall, IVORY)
        val name = y + radius
        look.name.split('\n').forEachIndexed { i, line ->
            inscription(line, x, name + (30 + i * 29) * tall, grow(28f, 33f), if (relic.inHand) IVORY else Pen.GOLD, Pen.CENTER, 190f)
        }
        if (relic.cost == 0) {
            inscription("MAX", x, name + 97 * tall, 34f * tall, Pen.GOLD, Pen.CENTER)
            return
        }
        val missing = number(relic.missing)
        inscription(missing, x + 16, name + 97 * tall, 34f * tall, IVORY, Pen.CENTER)
        val orb = x - paint.measureText(missing) / 2 - 8 * tall
        disc(orb, name + 86 * tall, 13f * tall, Pen.GOLD)
        disc(orb, name + 86 * tall, 11f * tall, 0xffd32012.toInt())
    }

    /** Six make a set, and each of the three sets there are makes a meter longer, which has the same [color]. */
    private fun Pen.collection(name: String, icon: String, meter: String, count: Int, x: Float, top: Float, color: Int) {
        val all = count >= 18
        // The feather's picture is twice as wide as it is high.
        val wide = if (icon == "feather") 62f else 40f
        val high = if (icon == "feather") 31f else 40f
        val y = top + grow(61f, 92f)
        inscription(name, x, top + grow(30f, 44f), grow(28f, 34f), IVORY, Pen.CENTER, 410f)
        for (i in 0..5) {
            val cx = x + (i - 2.5f) * 66
            disc(cx, y, 25f, Pen.BLACK)
            disc(cx, y, 23f, Pen.GOLD)
            disc(cx, y, 20f, 0xff341d10.toInt())
            if (!all && i >= count % 6) continue
            if (picture(icon, cx - wide / 2, y - high / 2, wide, high)) continue
            disc(cx, y, 16f, color)
            disc(cx - 4, y - 5, 5f, IVORY)
        }
        // In 800 units there is no room for this, and the places that are empty say the same.
        if (tall > 1.08f) inscription(if (all) "ALL FOUND" else "${6 - count % 6} MORE FOR $meter", x, top + grow(105f, 167f), grow(32f, 36f), color, Pen.CENTER, 410f)
    }

    /** What the game lists among the player's items besides the eyes and the feathers. */
    private fun Pen.finds(keys: Int, trident: Boolean, top: Float) {
        line(882f, top + 16, 882f, top + 90 * tall, 0x99cba161.toInt(), 3f)
        val both = keys > 0 && trident
        // The game counts a third muse key when both have been used.
        if (keys > 0) find("MUSE KEYS", "muse", if (keys > 2) "USED" else "$keys / 2", if (both) 974f else 1060f, top)
        if (trident) find("TRIDENT", "trident", "", if (both) 1150f else 1060f, top)
    }

    private fun Pen.find(name: String, icon: String, count: String, x: Float, top: Float) {
        val y = top + grow(63f, 92f)
        val cx = if (count.isEmpty()) x else x - 42
        inscription(name, x, top + grow(30f, 44f), grow(28f, 34f), IVORY, Pen.CENTER, 158f)
        if (!picture(icon, cx - 26, y - 26, 52f, 52f, Pen.GOLD)) {
            disc(cx, y, 16f, Pen.GOLD)
            disc(cx, y, 12f, BRONZE)
        }
        inscription(count, x + 34, y + 12, 34f, Pen.GOLD, Pen.CENTER, 100f)
    }
}
