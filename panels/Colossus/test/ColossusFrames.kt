// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Colossus for the tests that go over all pages. */
internal object ColossusFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.Colossus to listOf(0, 16).map { foe ->
            frame(
                Field.Health to 300, Field.Capacity to 300, Field.Stamina to 300, Field.StaminaCap to 300, Field.Foe to foe, Field.FoeHealth to 10000,
                Field.FoeCapacity to 10000, Field.Nearby to 1, Field.HorseAway to 9999,
            )
        },
    )
}
