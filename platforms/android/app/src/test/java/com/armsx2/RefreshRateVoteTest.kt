// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2

import com.armsx2.runtime.RefreshRateVote
import com.armsx2.runtime.RefreshRateVote.Mode
import org.junit.Assert.assertEquals
import org.junit.Test

class RefreshRateVoteTest {
    private val requests = mutableListOf<Float>()
    private var accept = true
    private val vote = RefreshRateVote { hz ->
        requests.add(hz)
        accept
    }

    private fun update(
        guest: Float,
        current: Float,
        vararg seamless: Float,
        display: Int = 1,
        lock: Boolean = false,
        modes: List<Mode> = seamless.map { Mode(1920, 1080, it) },
    ) = vote.update(guest, lock, display, Mode(1920, 1080, current), seamless, modes)

    @Test
    fun onlyAnEffectivePresentationCapOrManualSkipBlocksTheVote() {
        assertEquals(true, RefreshRateVote.canPresentEveryField(59.94f, 0, 0))
        assertEquals(true, RefreshRateVote.canPresentEveryField(59.94f, 60, 0))
        assertEquals(true, RefreshRateVote.canPresentEveryField(50f, 50, 0))
        assertEquals(true, RefreshRateVote.canPresentEveryField(50f, 55, 0))
        assertEquals(false, RefreshRateVote.canPresentEveryField(59.94f, 55, 0))
        assertEquals(false, RefreshRateVote.canPresentEveryField(50f, 49, 0))
        assertEquals(false, RefreshRateVote.canPresentEveryField(59.94f, 0, 1))
        assertEquals(false, RefreshRateVote.canPresentEveryField(50f, 120, 5))
    }

    @Test
    fun picksLowestTimingErrorForTheNominalFieldRate() {
        update(50f, 60f, 90f)
        update(59.94f, 90f, 60f)
        update(49.76f, 60f, 90f, 100f, 120f)
        update(59.94f - 0.11f, 100f, 60f, 120f)
        assertEquals(listOf(90f, 60f, 100f, 120f), requests)
    }

    @Test
    fun keepsCurrentOnTiesAndEscapesAnUnderspeedDisplay() {
        update(60f, 60f, 120f)
        update(59.94f, 59.54f, 90f)
        assertEquals(listOf(60f, 90f), requests)
    }

    @Test
    fun exactMultiplesTieEvenWhenThePeriodIsARepeatingFraction() {
        update(50f, 150f, 100f)
        update(60f, 180f, 120f)
        assertEquals(listOf(150f, 180f), requests)
    }

    @Test
    fun duoSwitchesOnceEvenIfAndroidDelaysOrIgnoresTheRequest() {
        repeat(10) { update(59.94f, 60.000004f, 120.00001f) }
        update(59.94f, 120.00001f, 60.000004f)
        update(59.94f, 60.000004f, 120.00001f)
        assertEquals(listOf(120.00001f), requests)
    }

    @Test
    fun razrSupportedModesDoNotImplySeamlessAlternatives() {
        val supported = listOf(24f, 30f, 60f, 90f, 120f, 165f).map { Mode(1920, 1080, it) }
        update(59.94f, 90f, modes = supported)
        update(50f, 90f, 100f, modes = listOf(Mode(1280, 720, 100f)))
        update(59.94f, 59.54f, 50f, 30f)
        assertEquals(emptyList<Float>(), requests)
    }

    @Test
    fun noGuessForMissingOrUnsupportedRates() {
        for (guest in listOf(0f, Float.NaN, 25f, 30f, 55f, 120f))
            update(guest, 60f, 120f)
        update(59.94f, Float.NaN, 120f)
        update(59.94f, 60f, Float.NaN, Float.POSITIVE_INFINITY, 0f)
        assertEquals(emptyList<Float>(), requests)
    }

    @Test
    fun withdrawsOnlyOnceAndReappliesOnResumeOrSurfaceReplacement() {
        update(50f, 60f, 90f)
        vote.clear()
        vote.clear()
        update(50f, 60f, 90f)
        vote.surfaceDestroyed()
        update(50f, 60f, 90f)
        update(0f, 60f, 90f)
        assertEquals(listOf(90f, 0f, 90f, 90f, 0f), requests)
    }

    @Test
    fun changingDisplayOrResolutionRechecksTheSeamlessChoices() {
        update(50f, 60f, 100f)
        update(50f, 60f, display = 2)
        vote.update(50f, false, 2, Mode(1280, 720, 60f), floatArrayOf(90f), listOf(Mode(1280, 720, 90f)))
        assertEquals(listOf(100f, 0f, 90f), requests)
    }

    @Test
    fun seamlessChoicesCanArriveAfterSurfaceCreation() {
        update(59.94f, 60f)
        update(59.94f, 60f, 120f)
        update(59.94f, 120f, 60f)
        assertEquals(listOf(120f), requests)
    }

    // Where the core says the panel lock would follow, the vote asks for the panel's mode at the game's own rate, one
    // refresh a field, over a multiple: the RG 476H and RG 477V at 120 Hz.
    @Test
    fun aGameTheLockWouldFollowAsksForItsOwnRateOverAMultiple() {
        update(59.94f, 120.00001f, 60f, 90f, lock = true)
        update(59.94f - 0.11f, 120.00001f, 60f, display = 2, lock = true)
        update(60f, 120.00001f, 60f, display = 3, lock = true)
        assertEquals(listOf(60f, 60f, 60f), requests)
        assertEquals(true, vote.followsLock)
    }

    // Low Latency Mode, OpenGL, a chain without mailbox, a PAL game or one too slow for the lock.
    @Test
    fun withoutTheLockTheVoteIsTheSmallestTimingError() {
        update(59.94f, 120f, 60f, 90f)
        update(50f, 120f, 60f, 100f, display = 2)
        assertEquals(listOf(120f, 100f), requests)
        assertEquals(false, vote.followsLock)
    }

    @Test
    fun panelsWithoutAModeInTheLocksWindowVoteAsBefore() {
        update(59.94f, 90f, 120f, display = 2, lock = true)
        update(59.94f, 120f, 62f, display = 3, lock = true)
        assertEquals(listOf(120f, 120f), requests)
        assertEquals(false, vote.followsLock)
    }

    @Test
    fun theVoteFollowsTheLocksAnswer() {
        repeat(3) { update(59.94f, 120f, 60f) }
        repeat(3) { update(59.94f, 120f, 60f, lock = true) }
        repeat(3) { update(59.94f, 60f, 120f) }
        assertEquals(listOf(120f, 60f, 120f), requests)
        assertEquals(false, vote.followsLock)
    }

    @Test
    fun theLocksModeIsWithdrawnAndForgottenLikeAnyOther() {
        update(59.94f, 120f, 60f, lock = true)
        assertEquals(true, vote.followsLock)
        vote.clear()
        assertEquals(false, vote.followsLock)
        update(59.94f, 120f, 60f, lock = true)
        vote.surfaceDestroyed()
        assertEquals(false, vote.followsLock)
        assertEquals(listOf(60f, 0f, 60f), requests)
    }

    @Test
    fun failedVoteDropsPriorPreferenceAndDoesNotRetryEveryPoll() {
        update(50f, 60f, 90f)
        accept = false
        repeat(5) { update(59.94f, 90f, 60f) }
        accept = true
        update(59.94f, 90f, 60f, display = 2)
        assertEquals(listOf(90f, 60f, 0f, 60f), requests)
    }
}
