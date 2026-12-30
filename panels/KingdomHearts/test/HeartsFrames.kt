// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of KingdomHearts for the tests that go over all pages. */
internal object HeartsFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.KingdomHearts to listOf(7 to 180, 7 to 63, 5 to 72, 1 to 180, 1 to 18).map { (party, most) ->
            frame(
                Field.Members to party, Field.Money to 9999999, Field.Secrets to 99, Field.SecretsCap to 99, Field.FoeHealth to if (most == 63) 0 else 99999,
                Field.FoeCapacity to if (most == 63) 0 else 99999,
            ).put(0, "Queen's Castle Hall East").put(6, 0x10000 + 20, 0, 9).also { v ->
                for (i in 0 until 3) {
                    val some = if (most < 72) 0 else 0x04030201
                    v.put(
                        9 + 11 * i, most shl 16 or most, most / 12 shl 16 or most / 12, (if (i == 0) 0x1000 else 8) or (100 shl 16), 360, 999999, 999 shl 16 or 999,
                        0x64, some, some * 2, some, some + 0x04040404,
                    )
                }
                for (i in 0 until 5) v.put(42 + i, 17 shl 16 or 17)
            }
        },
    )
}
