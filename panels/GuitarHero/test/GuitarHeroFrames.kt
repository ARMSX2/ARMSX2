// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of GuitarHero for the tests that go over all pages. */
internal object GuitarHeroFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.GuitarHero to frame(
            Field.Score to 2147483647, Field.Factor to 8, Field.Progress to 10, Field.Shown to 1,
        ),
    )
}
