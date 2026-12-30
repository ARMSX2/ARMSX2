// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Driver3 for the tests that go over all pages. */
internal object DriverFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.Driver3 to listOf(0, 1).flatMap { car -> listOf(0, 1, 2).map { car to it } }.flatMap { (car, meters) ->
            (1..9).map { weapon ->
                frame(
                    Field.Health to 1000, Field.Capacity to 1000, Field.Heat to 1000, Field.Condition to 0, Field.Vehicle to car, Field.Speed to 199, Field.Miles to 1,
                    Field.Held to weapon, Field.Clip to 999, Field.Reserve to 9999, Field.Shown to if (meters == 1) 31 - 8 else 31, Field.TimeLeft to -599999,
                    Field.Chase to 1, Field.Scene to weapon % 4, Field.Nearby to 16, Field.DriverMeters to meters, Field.DriverFirst to 0x103e8, Field.DriverSecond to 0x403e8,
                ).put(0, *IntArray(32) { if (it % 2 == 0) (it * 900 shl 16) or (it * 400) else (it / 2 % 3 shl 16) or it * 11 })
                    .put(52, "The Gator's best friends").put(58, "The Gator's best friends")
            }
        },
    )
}
