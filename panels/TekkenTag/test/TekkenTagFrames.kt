// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of TekkenTag, TekkenTagEurope, TekkenTagJapan for the tests that go over all pages. */
internal object TekkenTagFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.TekkenTag to frame(Field.TimeLeft to 99)
            .put(0, 38, 1000, 1000, 5, 1, 900, 4, 0, 0, 12, 999, 1000, 5, 4, 2)
            .put(15, "LONGFIGHTR").put(18, "LONGFIGHTR"),
        PanelGame.TekkenTagJapan to frame(Field.TimeLeft to -1)
            .put(0, 38, 1000, 1000, -1, 0, 0, 38, 500, 600, -1, 0, 0, 1, 0, 0),
    )
}
