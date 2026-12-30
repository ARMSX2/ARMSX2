// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of KungFuPanda for the tests that go over all pages. */
internal object KungFuPandaFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.KungFuPanda to frame(
            Field.Health to 100, Field.Energy to 100, Field.Money to 9999999, Field.Scene to 0xc2065931.toInt(),
        ),
    )
}
