// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of HalfLife, HalfLifeEurope for the tests that go over all pages. */
internal object HalfLifeFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.HalfLife to listOf(
            frame(Field.Health to 100, Field.Armour to 100, Field.Weapons to 0xfffe, Field.Selected to 4)
                .also { v -> for (i in 0..15) v.values[Field.Points.ordinal + i] = 50 shl 16 or 250 },
        ),
    )
}
