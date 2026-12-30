// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of DevilMayCry for the tests that go over all pages. */
internal object DanteFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.DevilMayCry to listOf(0, 1000).flatMap { foe -> listOf(10, 0).map { foe to it } }.map { (foe, keys) ->
            frame(
                Field.Health to 1000, Field.Capacity to 2000, Field.Magic to 1100, Field.MagicCap to 1200, Field.Money to 999999999, Field.Held to 1,
                Field.Equipped to 3, Field.Weapons to if (keys > 0) 0x3ff else 0x88, Field.FoeHealth to foe, Field.FoeCapacity to foe, Field.Foe to 11,
                Field.Style to 5, Field.TimeLeft to if (keys > 0) 599999 else -1, Field.Tally to if (keys > 0) 999 else -1, Field.Scene to 0xa0219,
                Field.Room to if (keys > 0) 0x204 else -1,
            ).put(0, 99, 99, 99, 999, 999, 3, 0, 0, -100).put(11, *IntArray(keys) { 4 shl 8 or it })
        },
    )
}
