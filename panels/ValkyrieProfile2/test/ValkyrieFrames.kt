// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of ValkyrieProfile2, ValkyrieProfile2Japan for the tests that go over all pages. */
internal object ValkyrieFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.ValkyrieProfile2 to listOf(
            frame(Field.ValkyriePlace to 1, Field.Members to 1),
            frame(Field.ValkyriePlace to 1, Field.Members to 4),
            frame(Field.ValkyriePlace to 2, Field.Members to 4, Field.Mapped to 5, Field.Treasures to 100, Field.Explored to 100).put(16, *IntArray(6) { 0x01010101 }),
            *Array(9) { count ->
                frame(
                    Field.ValkyriePlace to 3, Field.Members to 4, Field.ActionPoints to 100, Field.HeatLeft to 100, Field.Leading to count % 5 - 1, Field.Nearby to count,
                    Field.Selected to count - 1,
                ).put(30, *IntArray(count * 4) { 1000 shl 16 })
            },
        ).onEach { v ->
            for ((field, value) in listOf(Field.Money to 99999999, Field.Crystals to 99999)) v.values[field.ordinal] = value
            for (i in 0 until 4) v.put(4 * i, 99999, 99999, 9999999, 1 or (99 shl 8) or (i shl 16) or (0xff shl 24))
        },
    )

    override val repainting get() = setOf(PanelGame.ValkyrieProfile2, PanelGame.ValkyrieProfile2Japan)
}
