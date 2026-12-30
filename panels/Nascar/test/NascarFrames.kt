// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Nascar for the tests that go over all pages. */
internal object NascarFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.Nascar to frame(
            Field.Speed to 229, Field.Revs to 10500, Field.Rank to 43, Field.Gear to 4, Field.Lap to 999, Field.Laps to 999,
            Field.LastLap to 5999999, Field.BestLap to 90123, Field.LapTime to 124567,
        ),
    )
}
