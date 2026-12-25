// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class RumbleBlendTest {
    private fun level(low: Float, high: Float, scale: Float) = RumbleBlend.level(low, high, scale)

    @Test fun upToTheDefaultStrengthTheMixIsAsBefore() {
        for (scale in listOf(0f, 0.25f, 0.5f, 1f)) for (low in listOf(0f, 0.3f, 1f)) for (high in listOf(0f, 1f))
            assertEquals((low * 0.6f + high * 0.4f) * scale, level(low, high, scale), 0.0001f)
    }

    @Test fun theTopStrengthGivesEveryFullPulseTheMotorsMaximum() {
        assertEquals(1f, level(1f, 0f, 2f), 0.0001f)
        assertEquals(1f, level(0f, 1f, 2f), 0.0001f)
        assertEquals(1f, level(1f, 1f, 2f), 0f)
    }

    @Test fun aSmallPulseStaysLighterThanALargeOneBelowTheTop() {
        for (scale in listOf(0.5f, 1f, 1.5f, 1.9f)) assertTrue(level(0f, 1f, scale) < level(1f, 0f, scale))
    }

    @Test fun moreStrengthIsNeverWeakerAndNeverBelowThePlainMultiplier() {
        var last = 0f
        for (step in 0..200) {
            val now = level(0.3f, 0f, step / 100f)
            assertTrue(now >= last && now >= 0.18f * step / 100f - 0.0001f)
            last = now
        }
    }

    @Test fun noRumbleStaysOffAtAnyStrength() = assertEquals(0f, level(0f, 0f, 2f), 0f)
}
