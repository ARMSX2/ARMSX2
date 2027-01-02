// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.settings

import com.armsx2.config.Settings
import com.armsx2.ui.common.availableLsfgTier
import com.armsx2.ui.settingshub.LSFG_SEARCH_INDEX
import com.armsx2.ui.settingshub.available
import org.junit.Assert.assertEquals
import org.junit.Test

class LsfgSearchTest {
    @Test
    fun unavailableOrCheckingAlwaysShowsGpu() {
        for (status in -3..0) {
            for (tier in 0..4) assertEquals(0, availableLsfgTier(status, tier))
        }
        for (status in 1..3) {
            for (tier in 0..4) assertEquals(tier, availableLsfgTier(status, tier))
            assertEquals(0, availableLsfgTier(status, 5))
        }
    }

    /** The rows the search finds with frame generation on or off, and with a model (0 is LSFG 3.1, 1 is LSFG 4). */
    private fun found(enabled: Boolean, model: Int): List<String> {
        val settings = Settings().let { it.copy(graphics = it.graphics.copy(lsfgEnabled = enabled, lsfgModel = model)) }
        return LSFG_SEARCH_INDEX.filter { it.available(settings, stopped = true) }.map { it.text }
    }

    @Test
    fun npuRequiresAnImportedDllAndLsfg31At2x() {
        val npu = LSFG_SEARCH_INDEX.single { it.text == "perf.lsfg.npu.label" }
        fun visible(enabled: Boolean = true, model: Int = 0, multiplier: Int = 2, path: String = "Lossless.dll"): Boolean {
            val settings = Settings()
            val graphics = settings.graphics.copy(
                lsfgEnabled = enabled, lsfgModel = model, lsfgMultiplier = multiplier, lsfgDllPath = path,
            )
            return npu.available(settings.copy(graphics = graphics), stopped = true)
        }
        assertEquals(true, visible())
        assertEquals(false, visible(enabled = false))
        assertEquals(false, visible(model = 1))
        assertEquals(false, visible(multiplier = 3))
        assertEquals(false, visible(path = ""))
    }

    /** Performance Mode is a row of LSFG 4 alone. */
    @Test
    fun performanceModeIsFoundOnlyWithLsfg4() {
        val performance = "perf.lsfg.performance.label"
        assertEquals(listOf(performance), found(true, 1) - found(true, 0).toSet())
        assertEquals(emptyList<String>(), found(false, 1).filter { it == performance })
    }
}
