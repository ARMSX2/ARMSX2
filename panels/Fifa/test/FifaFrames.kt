// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Fifa14 for the tests that go over all pages. */
internal object FifaFrames : PanelFrames {
    override fun usual() = listOf<Pair<PanelGame, GamePanelFrame>>(
        PanelGame.Fifa14 to frame(Field.LapTime to 7259000, Field.Score to 12, Field.Goals to 10, Field.Selected to 1).also { v ->
            for (side in 0..1) {
                val team = GamePanelFrame.POINT_COUNT + side * 192
                v.put(team, "TEST").put(team + 4, "Wanderers United")
                for (i in 1..11) v.put(team + 16 * i, "Long Name of a Player").put(team + 16 * i + 15, "99")
            }
        },
    )
}
