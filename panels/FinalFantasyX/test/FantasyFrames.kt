// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of FinalFantasyX, FinalFantasyXInternational, FinalFantasyXEarlier for the tests that go over all pages. */
internal object FantasyFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.FinalFantasyX to listOf(0 to 7, 1 to 7, 1 to 3, 1 to 1).map { (fight, count) ->
            frame(Field.InFight to fight, Field.Members to count, Field.Money to 999999999).also { v ->
                for (i in 0 until count) {
                    val here = if (i < 3) 1 shl 31 else 0
                    v.put(6 * i, "KIMAHRI").put(6 * i + 2, 99999 or (100 shl 17) or (99 shl 24) or here, 99999, 9999 shl 16 or 9999, 3 or (i shl 19))
                }
                if (fight == 0) return@also
                for (i in 0 until 6) v.put(42 + i, (0x8100 or (i shl 4) or i % 4 shl 16) or 1)
                for (i in 0 until 4) v.put(48 + 4 * i, "Garuda Mark Two")
            }
        },
    )
}
