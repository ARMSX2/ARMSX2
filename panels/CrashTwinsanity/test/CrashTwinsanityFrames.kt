// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of CrashTwinsanity, CrashTwinsanityEurope for the tests that go over all pages. */
internal object CrashTwinsanityFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.CrashTwinsanity to listOf(
            frame().also { v -> for ((i, value) in listOf(100, 99, 0, 0, 16, 63, 100).withIndex()) v.values[Field.Points.ordinal + i] = value },
        ),
    )
}
