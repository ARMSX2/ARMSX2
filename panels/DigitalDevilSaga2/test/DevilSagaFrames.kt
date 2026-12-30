// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of DigitalDevilSaga2 for the tests that go over all pages. */
internal object DevilSagaFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        // With fewer than three the page has empty places for the others, which this test does not see.
        PanelGame.DigitalDevilSaga2 to listOf(3, 5).flatMap { party ->
            listOf(
                frame(Field.SagaPlace to 1, Field.Members to party), frame(Field.SagaPlace to 2, Field.Members to party, Field.Mapped to 5, Field.Scene to 26),
                frame(Field.SagaPlace to 3, Field.Members to party, Field.Selected to party - 1), frame(Field.SagaPlace to 3, Field.Members to party, Field.Selected to -1),
            )
        }.onEach { v ->
            v.values[Field.Money.ordinal] = 9999999
            v.values[Field.SolarNoise.ordinal] = 5
            for (i in 0 until v[Field.Members])
                v.put(6 * i, 999 shl 16 or 999, 999 shl 16 or 999, i + 1 or (i + 1 shl 16) or (99 shl 20) or (if (i < 3) 1 shl 28 else 0), 999999, 1, 200000)
            v.put(30, "Administrative District").put(36, "4th Layer 7F")
        },
    )

    override val repainting get() = setOf(PanelGame.DigitalDevilSaga2)
}
