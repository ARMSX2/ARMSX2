// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The states of alarm in Metal Gear Solid 2: GamePanels::AlertPhase, in its order. */
internal enum class AlertPhase { None, Alert, Evasion, Caution, Jammed }

/** The weapon (0) or the item (1) in use in Metal Gear Solid 2, which its reader keeps in place of the positions. */
internal class InUse(v: GamePanelFrame, index: Int) {

    /** Empty without one. */
    val name = SonsOfLibertyFrame(v).gearName(index)
    val left = SonsOfLibertyFrame(v).left(index)

    /** 0 where the game shows no count. */
    val most = SonsOfLibertyFrame(v).most(index)
}

/** One of the [Field.Others], the gauges of Metal Gear Solid 2 beside his life, such as his grip or the life of a foe. */
internal class OtherGauge(v: GamePanelFrame, index: Int) {
    val name = SonsOfLibertyFrame(v).gaugeName(index)

    /** How full it is, in thousandths. */
    val level = SonsOfLibertyFrame(v).level(index)

    /** The game's colours of its empty and of its full end. */
    val from = SonsOfLibertyFrame(v).emptyColour(index) or OPAQUE
    val to = SonsOfLibertyFrame(v).fullColour(index) or OPAQUE

    private companion object {
        const val OPAQUE = 0xff shl 24
    }
}

/** What the radar of Metal Gear Solid 2 has on it. Places are in the game's unit, to the right of the player and down. */
internal class SolitonReading(v: GamePanelFrame) {
    private val panel = SonsOfLibertyFrame(v)

    /** One of the [Field.Nearby] marks. */
    inner class Blip(index: Int) {
        val x = panel.right(index) * STEP
        val y = panel.down(index) * STEP

        /** 0 for the player, 1 for one who has noticed nothing, 2 for one who fights, 3 for one who looks for him. */
        val kind = panel.kind(index)
        val found = panel.found(index)
        val always = panel.always(index)
        val elsewhere = panel.elsewhere(index)
        val heard = panel.heard(index)
        val sees = panel.sees(index)

        /** It is further away, in the direction of its place, which is on the ellipse that just fits into the radar. */
        val away = panel.away(index)

        /** Where he looks, 4096 for a full turn. 0 is down, and a quarter is to the right. */
        val direction = panel.direction(index)

        /** The angle of his field of view, 16 for a full turn, and how far it goes. */
        val angle = panel.angle(index)
        val reach = panel.reach(index) * STEP
    }

    /** One of the [Field.Doors], from one end to the other. */
    inner class Door(index: Int) {
        private val at = panel.nearby + index
        val x = panel.right(at) * STEP
        val y = panel.down(at) * STEP
        val x2 = panel.endRight(at) * STEP
        val y2 = panel.endDown(at) * STEP
        val locked = panel.locked(at)
        val elsewhere = panel.doorElsewhere(at)
    }

    val blips = List(panel.nearby) { Blip(it) }
    val doors = List(panel.doors) { Door(it) }

    private companion object {
        const val STEP = 10f
    }
}
