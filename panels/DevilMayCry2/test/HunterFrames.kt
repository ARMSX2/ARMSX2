// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of DevilMayCry2 for the tests that go over all pages. */
internal object HunterFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.DevilMayCry2 to listOf(0, 1000).flatMap { foe -> listOf(true, false).map { foe to it } }.map { (foe, much) ->
            frame(
                Field.Health to 1000, Field.Capacity to 2000, Field.Magic to 1100, Field.MagicCap to 1200, Field.Money to 999999999, Field.Held to 1,
                Field.Equipped to 3, Field.Weapons to if (much) 0xff else 0x28, Field.FoeHealth to foe, Field.FoeCapacity to foe, Field.Foe to 45,
                Field.Style to 5, Field.TimeLeft to if (much) 599999 else -1, Field.Scene to if (much) 17 else 19, Field.Room to if (much) 0 else -1,
            ).put(0, *IntArray(48) { if (much && it in 1..44) 99 else 0 }).put(48, 2, 3, 3, 0, 1, 2, 2, 3, 3, 3, 3, 6)
        },
    )
}
