// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Black, BlackEurope for the tests that go over all pages. */
internal object BlackFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.Black to listOf(
            frame(
                Field.Health to 100, Field.Capacity to 100, Field.FirstAid to 3, Field.Weapons to 2, Field.Selected to 0, Field.Grenades to 9,
                Field.PrimaryDone to 10, Field.SecondaryAll to 25, Field.SecondaryDone to 25, Field.SecondaryWanted to 25,
            ).put(0, 200 shl 16 or 200, 999 shl 16 or 6).put(2, "MAC-10").put(7, 60 shl 16 or 60, 999 shl 16).put(9, "M16A2").put(14, "FULLY AUTOMATIC")
                .put(21, "HIGH VELOCITY").put(27, "DESTROY THE ENEMY COMMUNICATIONS CENTRE IN THE FOUNDRY").put(43, "TRENESKA BORDER CROSSING")
                .put(51, "BLACK OPS").put(57, *IntArray(5) { 10 shl 16 or 10 }).put(62, 12 shl 16 or 12),
            frame(Field.Health to 5, Field.Capacity to 100, Field.Weapons to 1).put(0, 12, 0).put(2, "GLOCK").put(62, 0xffff),
        ),
    )
}
