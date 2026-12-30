// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

internal object DarkCloud2Frames : PanelFrames {
    fun bag(cursor: Int = -1): GamePanelFrame = frame(
        Field.BagRows to 24, Field.Health to 999, Field.Capacity to 999, Field.Selected to cursor,
    ).put(0, 0x00e80102).put(36, 0x300).put(35, 0xd1000000.toInt()).put(53, 0x70000000)
        .put(54, 12).put(GamePanelFrame.POINT_COUNT, "Key\nCase\nA long name for a tool\nAnother item")

    fun dungeon() = bag().put(56, 2, 2, 128, 128, -45, 1, 2)
        .put(GamePanelFrame.POINT_COUNT + 184, 4, 0, 0, 193, 1 shl 16, 2, 1, 0,
            22 + (36 shl 16), 44 + (36 shl 16), 313 + (923 shl 16), 180, 2, 0, 0)
        .put(GamePanelFrame.POINT_COUNT + 202, "Underground Channel")
        .put(GamePanelFrame.POINT_COUNT + 208, 0x07001500)
        .put(GamePanelFrame.POINT_COUNT + 308, 10)
        .put(GamePanelFrame.POINT_COUNT + 321, 128)
        .put(GamePanelFrame.POINT_COUNT + 373, "Test floor")

    override fun usual() = listOf(
        PanelGame.DarkCloud2 to dungeon(),
        PanelGame.DarkCloud2 to bag(2),
        PanelGame.DarkCloud2 to bag(143),
        PanelGame.DarkCloud2 to frame(
            Field.BagRows to 24, Field.Health to 0, Field.Capacity to 32, Field.Selected to 4,
        ).put(0, *IntArray(36) { 0xe8e8e8e8.toInt() }).put(36, *IntArray(18) { 0x33333333 })
            .put(54, 360).put(GamePanelFrame.POINT_COUNT, "Long name\n".repeat(144)),
    )
}
