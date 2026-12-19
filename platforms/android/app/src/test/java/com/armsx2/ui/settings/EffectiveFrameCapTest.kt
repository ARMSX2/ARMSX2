// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.settings

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Test

class EffectiveFrameCapTest {
    @Test
    fun standardVideoRatesOnlyOfferEffectiveCaps() {
        assertEquals((0..49).toList(), effectiveFrameCapChoices(50f))
        assertEquals((0..59).toList(), effectiveFrameCapChoices(59.94f))
        assertFalse(60 in effectiveFrameCapChoices(60f))
    }

    @Test
    fun unknownVideoRateOffersOff() {
        assertEquals(listOf(0), effectiveFrameCapChoices(0f))
        assertEquals(listOf(0), effectiveFrameCapChoices(Float.NaN))
    }

    @Test
    fun customVideoRateRecomputesChoices() {
        assertEquals((0..74).toList(), effectiveFrameCapChoices(75f))
    }
}
