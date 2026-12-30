// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Tenkaichi3, Tenkaichi3Europe, SparkingMeteor for the tests that go over all pages. */
internal object TenkaichiFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.Tenkaichi3 to frame(Field.Health to 100000, Field.FoeHealth to 9999).put(0, 100000, 37000, 100000, 1, 700000, 199999),
    )
}
