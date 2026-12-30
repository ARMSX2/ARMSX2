// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of CallOfDuty3, CallOfDuty3Europe for the tests that go over all pages. */
internal object DutyFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.CallOfDuty3 to listOf(0, 1).flatMap { tank -> listOf(999, 0, -1).map { tank to it } }.flatMap { listOf(it to 1, it to 0, it to 2) }.map { (of, dial) ->
            val (tank, rounds) = of
            frame(
                Field.Radar to dial, Field.Facing to 3599, Field.Nearby to 32, Field.Vehicle to tank, Field.Condition to 1000, Field.Pose to if (tank == 1) 0 else 2,
                Field.Clip to if (tank == 1) -1 else rounds, Field.Reserve to if (tank == 1) -1 else rounds, Field.Magazine to 30,
                Field.Grenades to if (tank == 1) -1 else rounds, Field.Special to if (tank == 1) -1 else rounds, Field.PrimaryDone to 0x55aaaa,
            ).put(0, *IntArray(64) { if (it % 2 == 0) (700 shl 16) else 0x8c0ff0 or it / 2 % 7 })
        },
    )

    override val repainting get() = setOf(PanelGame.CallOfDuty3, PanelGame.CallOfDuty3Europe)
}
