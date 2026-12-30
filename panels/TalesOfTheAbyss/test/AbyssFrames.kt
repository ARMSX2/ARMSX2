// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of TalesOfTheAbyss for the tests that go over all pages. */
internal object AbyssFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.TalesOfTheAbyss to listOf(4, 6, 7).flatMap { listOf(it to 1, it to 2) }.map { (party, place) ->
            frame(Field.AbyssPlace to place, Field.Members to party, Field.East to 25600, Field.North to 25600, Field.Facing to 90)
                .put(34, "Daath, Headquarters of the Order of Lorelei").put(46, -1, 0x7ffffff).put(48, 0xf5414, 25600 shl 16 or 25600)
        }.plus(listOf(1, 4).flatMap { listOf(it to 0, it to 0x7) }.map { (party, foe) ->
            frame(Field.AbyssPlace to 3, Field.Members to party, Field.Selected to party - 1)
                .put(34, *IntArray(8) { if (it < 4 || foe != 0) 0x7630_0805 else 0 }).put(42, "Legretta the Quick").put(51, foe * 28571, foe * 28571, foe * 0x111)
        }).onEach { v ->
            for ((field, value) in listOf(Field.Money to 99999999, Field.Played to 3599999)) v.values[field.ordinal] = value
            for (i in 0 until v[Field.Members]) v.put(4 * i, 9999 shl 16 or 9999, 999 shl 16 or 999, 72893, (if (v[Field.AbyssPlace] == 3) 0xfff else 0x3f) or (i + 1 shl 12) or (200 shl 16) or (100 shl 24))
            v.put(28, *IntArray(6) { 0x10101010 })
        },
    )

    override val repainting get() = setOf(PanelGame.TalesOfTheAbyss)
}
