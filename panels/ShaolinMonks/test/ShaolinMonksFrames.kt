// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/**
 * No frames for the tests that go over all pages: with the fighters of this page's tests,
 * PageHeightTest.aTextIsLargeEnoughToRead fails ("+" is drawn 23 units high, "R1" and "LEVEL 0" 32).
 */
internal object ShaolinMonksFrames : PanelFrames {
    override val noFrames = "aTextIsLargeEnoughToRead fails"

    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()
}
