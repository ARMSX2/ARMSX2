// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

internal object NocturneFont {
    private const val EDGE = 0xff292440.toInt()

    val letters = GameFont(
        "type", GameFont.Grid((' '..'~').joinToString(""), 16, 26, 26),
        capital = 16f, base = 20f, space = 7, steady = true, narrowest = .68f,
        under = GameFont.Under("type edge", EDGE),
    )

    val digits = GameFont(
        "digits", GameFont.Grid("/0123456789", 16, 26, 26),
        capital = 12f, base = 14f, space = 4, steady = true, narrowest = .68f,
        under = GameFont.Under("digits edge", EDGE),
    )
}
