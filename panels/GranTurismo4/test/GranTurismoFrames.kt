// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of GranTurismo4, GranTurismo4Europe for the tests that go over all pages. */
internal object GranTurismoFrames : PanelFrames {
    private val licence = arrayOf(
        Field.Speed to 5, Field.Gear to 1, Field.DialEnd to 12000, Field.LapTime to 1000, Field.BestLap to -1, Field.Shown to 20,
        Field.GoldTime to 134400, Field.SilverTime to 138000, Field.BronzeTime to 148800,
    )

    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.GranTurismo4 to frame(*race),
        PanelGame.GranTurismo4 to frame(*licence),
    )
}
