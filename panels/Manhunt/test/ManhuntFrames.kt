// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

internal object ManhuntFrames : PanelFrames {
    fun objective() = frame(
        Field.Health to 730, Field.Stamina to 1000, Field.Scene to 0x21, Field.Face to 1,
        Field.Shown to 4, Field.Nearby to 1, Field.Points to ((-5000 shl 16) or 2500),
    ).also { it.values[Field.Points.ordinal + 1] = 6 }

    fun revolver(shown: Int = 2, rounds: Int = 5, spare: Int = 29) = frame(
        Field.Health to 800, Field.Stamina to 840, Field.Scene to 0x27, Field.Face to 2,
        Field.Shown to shown, Field.Clip to rounds, Field.Reserve to spare,
    )

    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf(
        PanelGame.ManhuntEurope to listOf(objective(), revolver(6, 9999, 9999)),
        PanelGame.Manhunt to listOf(revolver(), revolver(2, 9999, 9999), frame(Field.Health to 1000, Field.Stamina to 1000)),
    )
}
