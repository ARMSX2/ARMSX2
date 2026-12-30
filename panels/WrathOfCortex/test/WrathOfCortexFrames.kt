// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of WrathOfCortex, WrathOfCortexRevised for the tests that go over all pages. */
internal object WrathOfCortexFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.WrathOfCortex to frame(
            Field.Score to 100, Field.PrimaryDone to 999, Field.Targets to 999, Field.Lives to 99, Field.Crystals to 25, Field.Progress to 106,
        ).put(0, "THE LONGEST NAME OF A LEVEL"),
        PanelGame.WrathOfCortexRevised to frame(Field.Score to 0, Field.Lives to 9).put(0, "BOSS"),
    )
}
