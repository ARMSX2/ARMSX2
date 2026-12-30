// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Scarface, ScarfaceEurope for the tests that go over all pages. */
internal object ScarfaceFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.Scarface to listOf(511, 127).flatMap { shown ->
            listOf(1, 0).map { car ->
                frame(
                    Field.Shown to shown, Field.Health to 100, Field.Capacity to 100, Field.Balls to 1000, Field.Raging to car, Field.Money to 99999999,
                    Field.Bank to 99999999, Field.Drugs to 9999, Field.CopHeat to 1000, Field.GangHeat to 1000, Field.Vehicle to car, Field.Speed to 288,
                    Field.Condition to 1000, Field.Held to 7, Field.Clip to 100, Field.Reserve to 9999, Field.Magazine to 12,
                )
            }
        },
    )
}
