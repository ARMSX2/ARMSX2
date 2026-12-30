// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of HotPursuit for the tests that go over all pages. */
internal object HotPursuitFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.HotPursuit to frame(
            Field.Rank to 8, Field.Cars to 8, Field.Lap to 9, Field.Laps to 12, Field.LapTime to 5999999,
            Field.BestLap to 81823, Field.Shown to 15,
        ),
    )
}
