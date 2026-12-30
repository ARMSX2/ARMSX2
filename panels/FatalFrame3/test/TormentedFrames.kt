// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of FatalFrame3, ProjectZero3 for the tests that go over all pages. */
internal object TormentedFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.FatalFrame3 to listOf(0, 1, 2).flatMap { who -> listOf(false, true).map { who to it } }.map { (who, much) ->
            frame(
                Field.Pilot to who, Field.Health to if (much) 99999 else 0, Field.Capacity to 99999, Field.Storey to if (much) 2 else -1, Field.Room to if (much) 0 else -1,
                Field.Held to who, Field.Score to if (much) 99999999 else 0, Field.TormentedLenses to if (who == 1) 0 else if (much) 0x3876 else 0x1fff,
                Field.TormentedCandle to if (much) 4 else 0, Field.TormentedFlash to if (who == 0) 99 else -1, Field.TormentedStone to if (who == 1) 500 else -1,
                Field.TormentedOrbs to intArrayOf(5, 0, 7)[who], Field.TormentedSpirit to 250,
            ).put(0, *IntArray(14) { if (much) -1 else 0 }).put(14, *IntArray(18) { if (much) 0x63636363 else 0 })
        },
    )
}
