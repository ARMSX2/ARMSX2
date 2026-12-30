// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of LibertyCity, ViceCity, SanAndreas, SanAndreas3, LibertyStories, SanAndreasEurope, SanAndreasEurope2, ViceCityEarlier, ViceCityEurope for the tests that go over all pages. */
internal object CityFrames : PanelFrames {
    private val walking = arrayOf(Field.Health to 9, Field.Money to 7, Field.Clip to 500, Field.Reserve to 10876)

    override fun usual() = listOf(PanelGame.LibertyCity, PanelGame.ViceCity, PanelGame.SanAndreas, PanelGame.SanAndreas3, PanelGame.LibertyStories).flatMap { listOf(it to frame(*driving), it to frame(*walking), it to frame(Field.Clip to -1)) }
}
