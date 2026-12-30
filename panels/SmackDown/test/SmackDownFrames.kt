// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of SmackDown, SmackDownEurope for the tests that go over all pages. */
internal object SmackDownFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.SmackDown to frame(Field.Members to 6).also { v ->
            for (i in 0 until 6) v.put(i * 10, "ABCDEFGHIJKLMNOPQRSTUVWX").put(i * 10 + 6, i + 1, 100, 0x55, 0x30432)
        },
        PanelGame.SmackDownEurope to frame(Field.Members to 2).put(0, "Atlas").put(6, 1, 39, 0x52, 0x30432)
            .put(10, "Rival").put(16, 0, 3, 0x50, 0x33),
    )
}
