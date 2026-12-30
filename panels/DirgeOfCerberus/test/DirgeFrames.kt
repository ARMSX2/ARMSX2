// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The frames of DirgeOfCerberus for the tests that go over all pages. */
internal object DirgeFrames : PanelFrames {
    override fun usual() = emptyList<Pair<PanelGame, GamePanelFrame>>()

    override fun arranged() = listOf<Pair<PanelGame, List<GamePanelFrame>>>(
        PanelGame.DirgeOfCerberus to listOf(4 to 128 * 16 + 1, 3 to 1, 1 to 0, 0 to 1).flatMap { listOf(1 to it, 3 to it) }.map { (gun, page) ->
            val (tasks, scene) = page
            frame(
                Field.Health to 9999, Field.Capacity to 9999, Field.Magic to 100, Field.MagicCap to 100, Field.Materia to 1, Field.MateriaLevel to 3,
                Field.Ailments to 0x1e, Field.Level to 99, Field.Experience to 9999999, Field.ExperienceCap to 9999999, Field.Money to 9999999,
                Field.Chain to 99, Field.Selected to gun, Field.Killchains to 9999, Field.Accuracy to 100, Field.Criticals to 9999, Field.Tasks to tasks,
                Field.BagRows to 36, Field.Bagged to 50, Field.BagCap to 50, Field.Scene to scene, Field.East to 8000, Field.North to -8000,
                Field.Nearby to 8,
            ).also { v ->
                for (i in 0 until 4) v.put(i * 4 + 2, 150 shl 16 or 150, 9999 shl 16 or 0x21)
                for (i in 0 until 8) v.put(16 + i, (i % 4 shl 28) or (i * 900 shl 14) or i * 500)
                for (i in 0 until 4) v.put(24 + i, (i + 1 shl 24) or (999 shl 12) or 999)
            }
        } + frame(Field.Health to 1, Field.Capacity to 300, Field.Selected to -1, Field.Scene to 0x98 * 16 + 1),
    )

    override val repainting get() = setOf(PanelGame.DirgeOfCerberus)
}
