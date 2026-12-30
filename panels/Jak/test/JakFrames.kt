// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Jak2 and Jak3 for the tests that go over all pages. */
internal object JakFrames : PanelFrames {
    // As in aTapOnTheMapChangesHowMuchOfItShows.
    override fun usual() = listOf(PanelGame.Jak2 to frame(Field.Scene to 21), PanelGame.Jak3 to frame(Field.Scene to 21))

    override val repainting get() = setOf(PanelGame.Jak2)
}
