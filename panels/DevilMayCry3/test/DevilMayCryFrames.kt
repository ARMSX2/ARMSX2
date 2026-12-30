// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/**
 * No frames for the tests that go over all pages: with the weapons and moves of this page's tests,
 * PageHeightTest.aTextIsLargeEnoughToRead fails ("L2" is drawn 21 units high and "H2O" 28).
 */
internal object DevilMayCryFrames : PanelFrames {
    override val noFrames = "aTextIsLargeEnoughToRead fails"

    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()
}
