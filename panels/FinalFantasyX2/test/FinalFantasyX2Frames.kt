// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

internal object FinalFantasyX2Frames : PanelFrames {
    fun pair() = frame(Field.Members to 3, Field.Selected to 0)
        .put(0, 0x10206, 1, 750, 940, 64, 64)
        .put(6, "Unerring Path")
        .put(13, 0x10100, 99999, 99999, 0x270f270f, 500, 500)
        .put(25, 0xb01, 156, 830, 0x00640048, 300, 500)
        .put(37, 0x60902, 815, 815, 0x00640062, 380, 500)
        .put(43, "Fira")
        .put(64, 0x01000100, 0x201, 0x01000200, 0x10a)

    fun opening() = frame(Field.Members to 2, Field.Selected to 1)
        .put(0, 0x3000400, 8)
        .put(6, "Test Grid")
        .put(13, 0xb01, 85, 114, 0x00230023, 9500, 12068)
        .put(25, 0x10402, 96, 149, 0x0012000e, 0, 0)
        .put(64, 0x08000200, 0x040b, 0x02000400, 0x0800, 0x08000600, 0x09000900, 0x08000a00, 0x0604)

    override fun usual() = listOf(
        PanelGame.FinalFantasyX2 to pair(),
        PanelGame.FinalFantasyX2 to opening(),
        PanelGame.FinalFantasyX2 to pair().also { it.values[Field.Selected.ordinal] = -1 },
    )
}
