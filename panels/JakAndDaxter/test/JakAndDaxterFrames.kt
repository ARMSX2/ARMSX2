// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

internal object JakAndDaxterFrames : PanelFrames {
    override fun usual() = listOf(
        PanelGame.JakAndDaxter to frame(Field.Money to 270, Field.Orbs to 4, Field.OrbsCap to 200)
            .put(0, 0, 8, 0, 21, 45).put(5, "LOST PRECURSOR CITY").put(49, 480, 39),
        PanelGame.JakAndDaxter to frame(Field.Money to 108, Field.Orbs to 116, Field.OrbsCap to 150, Field.Goals to 2)
            .put(0, 5, 8, 6, 18, 20).put(5, "SENTINEL BEACH").put(13, "BEAT THE PELICAN").put(25, "REACH THE CANNON TOWER"),
        PanelGame.JakAndDaxter to frame(Field.Money to 2000, Field.Orbs to 200, Field.OrbsCap to 200, Field.Goals to 3)
            .put(0, 5, 8, 7, 101, 72).put(5, "GOL AND MAIA'S CITADEL")
            .put(13, "LOOK FOR THE NEXT PATH THROUGH THE MOUNTAINS").put(25, "FIND THE DOOR").put(37, "OPEN THE DOOR"),
    )
}
