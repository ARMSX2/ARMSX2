// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of DragonQuest8 for the tests that go over all pages. */
internal object DragonQuestFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.DragonQuest8 to listOf(1, 2, 3, 4).flatMap { count ->
            listOf(-1 to 0, 4 to 0, -1 to 5).map { (foes, scene) ->
                frame(Field.Members to count, Field.Foes to foes, Field.Scene to scene, Field.Money to 99999999, Field.Bank to 99999000).also { v ->
                    for (i in 0 until count) {
                        v.put(7 * i, "JESSICAANGE").put(7 * i + 3, 999 shl 16 or 999, 999 shl 16 or 999, 9999999, (if (i == 3) 0x36 shl 16 else 0) or (4 shl 8) or 99)
                    }
                    if (foes < 0) v.put(28, "Farebury: Church") else for (i in 0 until foes) v.put(28 + 7 * i, "Hammerhood brownie boss").put(34 + 7 * i, 9)
                }
            }
        },
    )
}
