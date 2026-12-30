// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Okami for the tests that go over all pages. */
internal object OkamiFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.Okami to listOf(
            arrayOf(Field.Scene to 3, Field.Powers to 0x7fff, Field.Goals to 5, Field.Nearby to 9, Field.Chapter to 31),
            arrayOf(Field.Scene to 21, Field.Powers to 0x1ff, Field.Goals to 2, Field.RoomsShown to 1, Field.Room to 3),
            arrayOf(Field.Powers to 0x70, Field.Goals to 1),
            arrayOf(Field.Indoors to 1),
        ).map { place ->
            frame(
                Field.Health to 6000, Field.Capacity to 6000, Field.Magic to 0x3c00 * 20, Field.MagicCap to 0x3c00 * 20, Field.Stamina to 2000,
                Field.StaminaCap to 2000, Field.Money to 99999999, Field.Experience to 9999, Field.Special to 9999, Field.Orbs to 100, Field.OrbsCap to 100,
                Field.Held to 15, Field.Equipped to 12, Field.Weapons to 0xcd9d0b, *place,
            ).put(18, 0, 7, 90, 45, 2)
        },
    )
}
