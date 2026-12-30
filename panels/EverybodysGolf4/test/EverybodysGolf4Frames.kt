// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of EverybodysGolf4, HotShotsGolfFore for the tests that go over all pages. */
internal object EverybodysGolf4Frames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.EverybodysGolf4 to listOf(EverybodysGolf4GaugesTest.tee(), EverybodysGolf4GaugesTest.flight(), EverybodysGolf4GaugesTest.putt()),
        PanelGame.HotShotsGolfFore to listOf(EverybodysGolf4GaugesTest.tee(), EverybodysGolf4GaugesTest.flight(), EverybodysGolf4GaugesTest.putt(EverybodysGolf4Offsets.LEFT_UNIT to 6)),
    )
}
