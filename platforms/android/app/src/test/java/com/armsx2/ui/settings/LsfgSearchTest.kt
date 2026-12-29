// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.settings

import com.armsx2.config.Settings
import com.armsx2.ui.settingshub.LSFG_SEARCH_INDEX
import com.armsx2.ui.settingshub.available
import org.junit.Assert.assertEquals
import org.junit.Test

class LsfgSearchTest {
    /** The rows the search finds with frame generation on or off, and with a model (0 is LSFG 3.1, 1 is LSFG 4). */
    private fun found(enabled: Boolean, model: Int): List<String> {
        val settings = Settings().let { it.copy(graphics = it.graphics.copy(lsfgEnabled = enabled, lsfgModel = model)) }
        return LSFG_SEARCH_INDEX.filter { it.available(settings, stopped = true) }.map { it.text }
    }

    /** Performance Mode is a row of LSFG 4 alone. */
    @Test
    fun performanceModeIsFoundOnlyWithLsfg4() {
        val performance = "perf.lsfg.performance.label"
        assertEquals(listOf(performance), found(true, 1) - found(true, 0).toSet())
        assertEquals(emptyList<String>(), found(false, 1).filter { it == performance })
    }
}
