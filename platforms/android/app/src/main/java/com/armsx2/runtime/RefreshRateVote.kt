// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

import com.armsx2.config.Settings
import kr.co.iefriends.pcsx2.NativeApp

/** One advisory request per display and guest video mode. Android may ignore the request. */
internal class RefreshRateVote(private val request: (Float) -> Boolean) {
    companion object {
        // Match NativeApp.setFpsCap, which disables the cap at or within half a field per second of nominal.
        fun canPresentEveryField(guestHz: Float, fpsLimit: Int, frameSkip: Int): Boolean =
            frameSkip <= 0 && (fpsLimit <= 0 || fpsLimit >= guestHz.toDouble() - 0.5)

        // The refreshes the panel lock follows a field of the game at (PanelClock::low and high).
        private fun lockRefresh(hz: Float): Boolean = hz.isFinite() && hz > 0f && 1000f / hz in 16.3f..16.9f

        /**
         * Whether the game's settings let the surface ask for a refresh rate at all. Frame generation stops the request
         * only where it can run: not with OpenGL, and [canGenerate] says it for the Lossless.dll at a path.
         */
        fun settingsAllow(
            settings: Settings,
            guestHz: Float,
            canGenerate: (String) -> Boolean = { NativeApp.lsfgAvailability(it) == 0 },
        ): Boolean {
            val limit = settings.frameLimit
            val renderer = settings.output.renderer
            val generates = settings.graphics.lsfgEnabled && renderer != "opengl" &&
                canGenerate(settings.graphics.lsfgDllPath)
            return renderer != "software" && !generates &&
                limit.frameLimitEnable && limit.nominalSpeedPercent == 100 &&
                canPresentEveryField(guestHz, limit.fpsLimit, limit.frameSkip)
        }
    }

    data class Mode(val width: Int, val height: Int, val hz: Float)

    private data class Source(val guestHz: Float, val lock: Boolean, val displayId: Int, val width: Int, val height: Int)

    private var source: Source? = null
    private var requested = 0f

    /** The request stands for the panel lock's own rate (one refresh a field). */
    var followsLock = false
        private set

    /** [lock]: the core says the panel lock would follow at the game's own rate (NativeApp.panelLockWantsMode). */
    fun update(guestHz: Float, lock: Boolean, displayId: Int, current: Mode, seamless: FloatArray, supported: List<Mode>) {
        // Counters.cpp GetVerticalFrequency includes the shorter PAL and NTSC double-strike rates.
        if ((guestHz !in (50f - 0.24f)..50f && guestHz !in (59.94f - 0.11f)..60f) ||
            current.width <= 0 || current.height <= 0 || !current.hz.isFinite() || current.hz <= 0f
        ) {
            clear()
            return
        }

        // Exclude the current Hz. A display callback can be the result of our own vote.
        val next = Source(guestHz, lock, displayId, current.width, current.height)
        if (source == next) return

        val alternatives = supported.filter {
            it.width == current.width && it.height == current.height &&
                it.hz.isFinite() && it.hz > 0f && it.hz != current.hz && seamless.any { hz -> hz == it.hz }
        }
        // Android may publish seamless choices after the first surface callback.
        if (alternatives.isEmpty()) {
            clear()
            return
        }

        // The lock's own rate first, the current mode on ties.
        val atRate = if (lock) {
            (alternatives + current).filter { it.hz >= guestHz && lockRefresh(it.hz) }
                .minWithOrNull(compareBy<Mode> { it.hz - guestHz }.thenBy { it != current })
        } else {
            null
        }
        // A field spanning q refreshes plus a remainder r is displayed for q or q+1 refreshes.
        // Minimize its mean squared duration error, retaining the current mode on ties.
        val chosen = atRate ?: (alternatives + current).filter { it.hz >= guestHz }
            .minWithOrNull(compareBy<Mode> {
                // Take the fraction before converting to seconds so exact multiples tie.
                val hz = it.hz.toDouble()
                val fraction = (hz / guestHz) % 1.0
                fraction * (1.0 - fraction) / (hz * hz)
            }.thenBy { it != current }.thenByDescending { it.hz })

        if (chosen == null) {
            clear()
            return
        }
        source = next
        if (!request(chosen.hz)) {
            withdraw()
        } else {
            requested = chosen.hz
            followsLock = atRate != null
        }
    }

    private fun withdraw() {
        if (requested != 0f) request(0f)
        requested = 0f
        followsLock = false
    }

    fun clear() {
        withdraw()
        source = null
    }

    fun surfaceDestroyed() {
        requested = 0f
        followsLock = false
        source = null
    }
}
