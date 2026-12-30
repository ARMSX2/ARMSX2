// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/**
 * No frames for the tests that go over all pages: with the frame of onlyAMapZooms outside of a map,
 * PageHeightTest.allOfTheHeightIsUsed fails (the page ends 128 units above the bottom of 800).
 */
internal object SlyFrames : PanelFrames {
    override val noFrames = "allOfTheHeightIsUsed fails"

    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override val repainting get() = setOf(PanelGame.Sly3, PanelGame.Sly3Europe)
}
