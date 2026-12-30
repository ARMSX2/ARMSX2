// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of Persona4 for the tests that go over all pages. */
internal object PersonaFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.Persona4 to listOf(
            frame(Field.PersonaPlace to 1, Field.Weather to 2, Field.Day to (30 or 512)).put(35, 0x54321, *IntArray(11) { 0x0141_0141 }),
            frame(Field.PersonaPlace to 1, Field.Weather to -1, Field.Day to -1),
            frame(Field.PersonaPlace to 2, Field.Mapped to 5, Field.East to 325, Field.North to -250, Field.Day to 364)
                .put(35, *IntArray(12) { -1 }).put(47, 0x00d1_0001),
            *Array(9) { count ->
                frame(Field.PersonaPlace to 3, Field.Nearby to count, Field.Selected to count % 5 - 1, Field.Day to 30).also { v ->
                    for (i in 0 until count) v.put(35 + 3 * i, 99 shl 9 or 5, 0x1ac688, 0x100021)
                }
            },
        ).onEach { v ->
            for ((field, value) in listOf(Field.Money to 9999999, Field.Members to 4, Field.TimeOfDay to 4, Field.PersonaLevel to 99, Field.Missing to 99999))
                v.values[field.ordinal] = value
            for (i in 0 until 4) v.put(3 * i, 999 shl 16 or 999, 999 shl 16 or 999, (i + 1 shl 21) or (99 shl 25) or if (i == 2) 0x100040 else 0)
            v.put(16, *IntArray(12) { 99 shl 9 or it + 1 }).put(28, "Shopping District, North")
        },
    )

    override val repainting get() = setOf(PanelGame.Persona4)
}
