// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of OnimushaDawn for the tests that go over all pages. */
internal object DawnFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.OnimushaDawn to listOf(true, false).flatMap { alone -> listOf(true, false).map { alone to it } }.map { (alone, much) ->
            frame(
                Field.Health to 1000, Field.Capacity to 2000, Field.Money to if (much) 999999999 else 0, Field.Orbs to if (much) 999 else 0,
                Field.Experience to if (much) 999 else 0, Field.Style to if (much) 3 else 0, Field.Held to if (much) 1 else 0,
                Field.Scene to ((if (much) 7 else 63) or ((if (alone && much) 5 else 0) shl 6) or ((if (alone && !much) 5 else 2) shl 15)),
            ).put(0, *IntArray(32) { if (much) -1 else 0 }).put(32, *IntArray(12) { listOf(4000 shl 16 or 3000, 3000 shl 16 or 3000, if (much) 2000 shl 16 else 0, 0x0a64, 0x700640b5, 348250)[it % 6] })
                .put(44, *IntArray(20) { if (much) (0x6301 + 2 * it shl 16) or (0x6300 + 2 * it) else 0 })
        },
    )
}
