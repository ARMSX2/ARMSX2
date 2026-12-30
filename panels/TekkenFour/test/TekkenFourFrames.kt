// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of TekkenFour for the tests that go over all pages. */
internal object TekkenFourFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.TekkenFour to frame(Field.TimeLeft to 99)
            .put(0, 5, 4, 1000, 5, 22, 1000, 5).put(7, "LONGFIGHTR").put(10, "LONGFIGHTR"),
    )
}
