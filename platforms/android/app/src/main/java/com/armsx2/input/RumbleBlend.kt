// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

/**
 * The PS2 pad's two motors on a device with one, as a phone has.
 *
 * 0.6 of the large and 0.4 of the small, as AetherSX2/NetherSX2 (org.libsdl.app SDLControllerManager) mix them. The
 * small motor is either off or at full strength, so taking the stronger of the two made each small buzz feel like the
 * large motor. The mix keeps a small-only pulse lighter than a large one.
 */
object RumbleBlend {
    private const val LARGE = 0.6f
    private const val SMALL = 0.4f

    /** What takes the lightest full pulse, the small motor alone, to the motor's maximum. */
    private const val FULL = 1f / SMALL

    /** The level 0..1 for the one motor, at Vibration Strength [scale] (0..2). Up to 1 the strength multiplies the mix.
     *  Above it the boost grows faster, so that at 2 every full pulse has all the motor can give (#1229). */
    @JvmStatic
    fun level(low: Float, high: Float, scale: Float): Float {
        val strength = if (scale.isFinite() && scale >= 0f) scale else 1f
        val gain = if (strength <= 1f) strength else 1f + (strength - 1f) * (FULL - 1f)
        return ((low * LARGE + high * SMALL).coerceIn(0f, 1f) * gain).coerceAtMost(1f)
    }
}
