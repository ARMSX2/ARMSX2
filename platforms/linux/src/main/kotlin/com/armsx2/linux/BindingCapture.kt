// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

/** Runs on the UI thread before menu navigation or swapping the confirm button. */
internal object BindingCapture {
    // KotlinInput.cpp assigns device 100 to SDL player zero. Scan codes are SDL_GamepadButton.
    private val buttons = listOf(
        "FaceSouth", "FaceEast", "FaceWest", "FaceNorth", "Back", "Guide", "Start",
        "LeftStick", "RightStick", "LeftShoulder", "RightShoulder", "DPadUp", "DPadDown",
        "DPadLeft", "DPadRight", "Misc1", "Paddle1", "Paddle2", "Paddle3", "Paddle4",
        "Touchpad", "Misc2", "Misc3", "Misc4", "Misc5", "Misc6",
    )
    private val axes = listOf("LeftX", "LeftY", "RightX", "RightY", "LeftTrigger", "RightTrigger")
    private val chord = linkedSetOf<String>()
    private val held = mutableSetOf<String>()
    private var finish: ((String) -> Unit)? = null

    fun start(done: (String) -> Unit) {
        cancel()
        finish = done
    }

    fun cancel() {
        finish = null
        chord.clear()
        held.clear()
    }

    private fun update(key: String, down: Boolean) {
        if (down) {
            held += key
            if (chord.size < 4) chord += key
        } else held -= key
    }

    // Wait for the whole chord to be released so its last button cannot activate a menu item.
    private fun checkReleased() {
        if (held.isNotEmpty() || chord.isEmpty()) return
        val done = finish
        val value = chord.joinToString(" & ")
        cancel()
        done?.invoke(value)
    }

    fun button(id: Int, scan: Int, down: Boolean, repeat: Int): Boolean {
        if (finish == null) return false
        if (id >= 100 && repeat == 0 && scan in buttons.indices) {
            update("SDL-${id - 100}/${buttons[scan]}", down)
            checkReleased()
        }
        return true
    }

    fun axes(id: Int, values: FloatArray): Boolean {
        if (finish == null) return false
        if (id < 100) return true
        for ((i, axis) in axes.withIndex()) {
            for (sign in listOf(-1, 1)) {
                val value = sign * values[i]
                if (value > 0.25f && value < 0.6f) continue
                update("SDL-${id - 100}/${if (sign < 0) "-" else "+"}$axis", value >= 0.6f)
            }
        }
        checkReleased()
        return true
    }
}
