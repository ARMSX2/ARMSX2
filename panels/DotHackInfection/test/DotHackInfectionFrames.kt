// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+
package com.armsx2.gamepanel

import kotlin.math.cos
import kotlin.math.sin

/** Entirely synthetic. This exercises the page without any disc, save, or game art. */
internal object DotHackInfectionFrames : PanelFrames {
    override fun usual() = listOf(PanelGame.DotHackInfection to example(2))

    fun example(area: Int): GamePanelFrame {
        val v = frame(Field.InFight to if (area == 2) 1 else 0)
        val full = area == 2
        v.put(0, area, if (full) 78 else 34, if (area == 0) 1 else 3)
        v.put(4, 4, 2, 1)
        v.put(8, 1, if (full) 168 else 286, 310, if (full) 17 else 49, 62, 0, 16)
        v.put(15, "Kite")
        if (area != 0) {
            v.put(19, 16, if (full) 64 else 362, 380, 25, 40, if (full) 1 shl 13 else 0, 17)
            v.put(26, "BlackRose")
            v.put(30, 17, 152, 175, 88, 113, 0, 15)
            v.put(37, "Mistral")
        }
        v.put(41, area, 1, 510, 515, if (area == 1) 336 else -1, if (area == 1) 295 else -1, 38)
        v.put(48, 6)
        val costs = listOf(10, 10, 10, 30, 40, 15)
        val ids = listOf(6, 150, 233, 153, 180, 177)
        listOf("Saber Dance", "Repth", "Vak Kruz", "La Repth", "Rip Maen", "Ap Do").forEachIndexed { i, name ->
            v.put(320 + 6 * i, name)
            v.put(325 + 6 * i, costs[i] or (ids[i] shl 10))
        }
        for (y in 0..63) for (x in 0..63) {
            val i = y * 64 + x
            val t = when (area) {
                1 -> {
                    val h = sin(x * 0.18 + y * 0.08) + cos(y * 0.235) + sin((x - y) * 0.28)
                    if (h > 0.9) 3 else if (h > -0.65) 2 else 1
                }
                2 -> room(x, y)
                else -> 0
            }
            v.values[Field.Points.ordinal + 64 + i / 16] += t shl ((i % 16) * 2)
        }
        return v
    }

    private fun room(x: Int, y: Int) = when {
        x in 46..48 && y in 12..14 -> 3
        x in 31..33 && (y == 16 || y == 27 || y == 38) -> 2
        y in 31..33 && (x == 17 || x == 27 || x == 38 || x == 48) -> 2
        x in 27..38 && y in 27..38 -> 1
        x in 7..17 && y in 27..37 -> 1
        x in 48..56 && y in 27..37 -> 1
        x in 28..36 && y in 7..16 -> 1
        x in 43..52 && y in 7..16 -> 1
        x in 32..48 && y in 10..12 -> 1
        x in 24..40 && y in 46..55 -> 1
        x in 31..33 && y in 16..46 -> 1
        x in 17..48 && y in 31..33 -> 1
        else -> 0
    }
}
