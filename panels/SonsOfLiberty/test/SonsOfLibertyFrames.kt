// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of SonsOfLiberty, Substance, SonsOfLibertyEurope for the tests that go over all pages. */
internal object SonsOfLibertyFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.SonsOfLiberty to listOf(0, 1).flatMap { radar ->
            listOf(0, 1, 4).map { phase ->
                frame(
                    Field.Health to 200, Field.Capacity to 200, Field.Radar to radar, Field.Phase to phase, Field.Alarm to 1000, Field.Clip to 30,
                    Field.Magazine to 30, Field.Others to 2 * radar, Field.Breath to 1000, Field.BreathCap to if (phase == 0) 1000 else 0,
                ).put(0, "AKS-74U").put(3, 9999 shl 16 or 9999).put(4, "BODY ARMOR").put(8, "GRIP LV3").put(14, "METAL GEAR")
            }
        },
    )
}
