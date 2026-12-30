// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of TrueCrime for the tests that go over all pages. */
internal object TrueCrimeFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.TrueCrime to listOf(0, 1, 2).flatMap { car -> (0..5).map { car to it } }.map { (car, held) ->
            frame(
                Field.Health to 1000, Field.Capacity to 1000, Field.Stamina to 1000, Field.StaminaCap to 1000, Field.Money to -99999999, Field.Rank to 7, Field.Progress to 1000,
                Field.Wanted to 1000, Field.Vehicle to car, Field.TrueCrimeSides to 0x01010101 * 250, Field.Held to if (held and 1 != 0) 40 else 0, Field.Clip to 999,
                Field.Magazine to 999, Field.TrueCrimeLeft to if (held and 2 != 0) 40 else 0, Field.TrueCrimeLeftClip to 999, Field.TrueCrimeLeftRoom to 999,
                Field.TrueCrimeStance to held, Field.East to 6900, Field.North to 23000, Field.Nearby to 20, Field.TrueCrimeSouth to 0xfffff, Field.TrueCrimeNorth to 0xfffff,
                Field.TrueCrimeGood to 999999, Field.TrueCrimeBad to 999999,
            ).put(0, *IntArray(40) { if (it % 2 == 0) (800 + it * 100 shl 16) or 1600 + it * 400 else 27 })
                .put(40, "FOLLOW THE SUSPECT TO THE HIDEOUT AND QUESTION HIM ABOUT BOMBS").put(56, "Semi-Auto Shotgun X")
        },
    )
}
