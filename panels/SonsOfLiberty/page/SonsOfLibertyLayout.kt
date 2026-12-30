// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The states of alarm in Metal Gear Solid 2: GamePanels::AlertPhase, in its order. */
internal enum class AlertPhase { None, Alert, Evasion, Caution, Jammed }

/** The weapon (0) or the item (1) in use in Metal Gear Solid 2, which its reader keeps in place of the positions. */
internal class InUse(v: GamePanelFrame, index: Int) {
    private val count = v.values[Field.Points.ordinal + index * SIZE + 3]

    /** Empty without one. */
    val name = v.text(index * SIZE, 3)
    val left = count ushr 16

    /** 0 where the game shows no count. */
    val most = count and 0xffff

    companion object {
        const val SIZE = 4
    }
}

/** One of the [Field.Others], the gauges of Metal Gear Solid 2 beside his life, such as his grip or the life of a foe. */
internal class OtherGauge(v: GamePanelFrame, index: Int) {
    private val at = AT + index * SIZE
    val name = v.text(at, 3)

    /** How full it is, in thousandths. */
    val level = v.values[Field.Points.ordinal + at + 3]

    /** The game's colours of its empty and of its full end. */
    val from = v.values[Field.Points.ordinal + at + 4] or OPAQUE
    val to = v.values[Field.Points.ordinal + at + 5] or OPAQUE

    private companion object {
        const val AT = 2 * InUse.SIZE
        const val SIZE = InUse.SIZE + 2
        const val OPAQUE = 0xff shl 24
    }
}

/** What the radar of Metal Gear Solid 2 has on it. Places are in the game's unit, to the right of the player and down. */
internal class SolitonReading(private val v: GamePanelFrame) {
    /** One of the [Field.Nearby] marks. */
    inner class Blip(index: Int) {
        private val place = v.values[AT + index * SIZE]
        private val view = v.values[AT + index * SIZE + 1]
        val x = across(place)
        val y = down(place)

        /** 0 for the player, 1 for one who has noticed nothing, 2 for one who fights, 3 for one who looks for him. */
        val kind = place and 3
        val found = place and 4 != 0
        val always = place and 8 != 0
        val elsewhere = place and 16 != 0
        val heard = place and 32 != 0
        val sees = place and 64 != 0

        /** It is further away, in the direction of its place, which is on the ellipse that just fits into the radar. */
        val away = place and 128 != 0

        /** Where he looks, 4096 for a full turn. 0 is down, and a quarter is to the right. */
        val direction = view and 0xfff

        /** The angle of his field of view, 16 for a full turn, and how far it goes. */
        val angle = view ushr 12 and 63
        val reach = (view ushr 18) * STEP
    }

    /** One of the [Field.Doors], from one end to the other. */
    inner class Door(index: Int) {
        private val at = AT + (v[Field.Nearby] + index) * SIZE
        val x = across(v.values[at])
        val y = down(v.values[at])
        val x2 = across(v.values[at + 1])
        val y2 = down(v.values[at + 1])
        val locked = v.values[at] and 1 != 0
        val elsewhere = v.values[at] and 2 != 0
    }

    val blips = List(v[Field.Nearby]) { Blip(it) }
    val doors = List(v[Field.Doors]) { Door(it) }

    private fun across(bits: Int) = (bits shr 21) * STEP
    private fun down(bits: Int) = (bits shl 11 shr 21) * STEP

    private companion object {
        val AT = Field.Points.ordinal + 26
        const val SIZE = 2
        const val STEP = 10f
    }
}
