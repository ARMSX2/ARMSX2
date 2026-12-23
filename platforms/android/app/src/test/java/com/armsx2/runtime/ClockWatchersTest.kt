// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

/** The shells that put a clock limit back once ARMSX2 is gone: how many are started, and what one does. */
class ClockWatchersTest {
    private val watchers = ClockWatchers()

    @Test
    fun aLimitWrittenAgainAndAgainHasOneWatcher() {
        assertTrue(watchers.needed(CPU, 2000, 0))
        for (second in 10L..300L step 10L)
            assertFalse("written again at $second s", watchers.needed(CPU, 2000, second * 1000))
        // Another limit at the same value has its own.
        assertTrue(watchers.needed(GPU, 2000, 300_000))
    }

    @Test
    fun aNewValueNeedsANewWatcher() {
        assertTrue(watchers.needed(CPU, 2000, 0))
        assertTrue(watchers.needed(CPU, 1800, 4_000))
        assertFalse(watchers.needed(CPU, 1800, 8_000))
        // The first one ended long ago.
        assertTrue(watchers.needed(CPU, 2000, 60_000))
    }

    @Test
    fun aValueLeftForAMomentStillHasItsWatcher() {
        assertTrue(watchers.needed(CPU, 2000, 0))
        assertTrue(watchers.needed(CPU, 1800, 4_000))
        assertFalse(watchers.needed(CPU, 2000, 4_010))
        assertFalse(watchers.needed(CPU, null, 8_000))
        assertFalse(watchers.needed(CPU, 2000, 9_000))
    }

    @Test
    fun aLimitGivenUpNeedsAWatcherTheNextTime() {
        assertTrue(watchers.needed(CPU, 2000, 0))
        assertFalse(watchers.needed(CPU, null, 5_000))
        assertTrue(watchers.needed(CPU, 2000, 60_000))
    }

    // ----- the shell itself, on a file in place of the limit and a process in place of ARMSX2 -----

    private val limit = File.createTempFile("limit", null).apply { writeText("2000\n") }
    private val app = ProcessBuilder("sh", "-c", "echo $$; exec sleep 60").start()
    private val pid = app.inputStream.bufferedReader().readLine().toInt()

    @After
    fun tearDown() {
        app.destroyForcibly()
        limit.delete()
    }

    private fun watch() {
        val command = ClockWatchers.command(limit.path, 2000, 3000, pid, seconds = 1)
        assertEquals(0, ProcessBuilder("sh", "-c", command).start().waitFor())
    }

    private fun value() = limit.readText().trim()

    /** Waits up to five seconds for the limit to read [want]. */
    private fun awaitValue(want: String) {
        repeat(50) { if (value() == want) return; Thread.sleep(100) }
        assertEquals(want, value())
    }

    @Test
    fun theLimitGoesBackToItsTopOnceTheAppIsGone() {
        watch()
        Thread.sleep(1500)
        assertEquals("2000", value())
        app.destroyForcibly().waitFor()
        awaitValue("3000")
    }

    @Test
    fun aWatcherOutlastsTheSystemPuttingTheLimitBackForAMoment() {
        watch()
        // Too short for the watcher to look twice. Each time comes at another point of its second, so that it looks
        // during at least one of them.
        repeat(3) {
            limit.writeText("3000\n")
            Thread.sleep(800)
            limit.writeText("2000\n")
            Thread.sleep(1500)
            assertEquals("the app still runs", "2000", value())
        }
        app.destroyForcibly().waitFor()
        awaitValue("3000")
    }

    @Test
    fun aLimitSomeoneElseChangedIsLeftAlone() {
        watch()
        Thread.sleep(500)
        limit.writeText("1500\n")
        Thread.sleep(2000)
        // The watcher has looked twice, and this is no longer its limit.
        limit.writeText("2000\n")
        Thread.sleep(1500)
        assertEquals("2000", value())
        app.destroyForcibly().waitFor()
        Thread.sleep(2000)
        assertEquals("2000", value())
    }

    @Test
    fun theCommandFitsTheService() {
        val longest = ClockWatchers.command(
            "/sys/devices/system/cpu/cpufreq/policy7/scaling_max_freq", 4_608_000, 4_320_000, 4_194_304)
        assertTrue("${longest.length} bytes", longest.length <= 255)
        val gpu = ClockWatchers.command("/sys/class/kgsl/kgsl-3d0/max_gpuclk", 1_100_000_000, 1_200_000_000, 4_194_304)
        assertTrue("${gpu.length} bytes", gpu.length <= 255)
    }

    private companion object {
        const val CPU = "/sys/devices/system/cpu/cpufreq/policy0/scaling_max_freq"
        const val GPU = "/sys/class/kgsl/kgsl-3d0/max_gpuclk"
    }
}
