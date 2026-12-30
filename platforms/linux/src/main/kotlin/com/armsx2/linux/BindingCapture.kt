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

    private var fullAxis = false
    private var origin: Pair<Float, Float>? = null
    val active get() = finish != null

    fun start(fullAxis: Boolean = false, done: (String) -> Unit) {
        cancel()
        this.fullAxis = fullAxis
        finish = done
    }

    fun cancel() {
        finish = null
        resetInputs()
    }

    fun disconnect(id: Int) {
        if (!active || id < 100) return
        discardChord("SDL-${id - 100}/")
    }

    private fun discardChord(prefix: String) {
        // A disconnected stick may never send its release. Discard the incomplete shortcut
        // without saving a subset of it or closing the dialog.
        if (chord.any { it.startsWith(prefix) } || held.any { it.startsWith(prefix) }) resetInputs()
    }

    private fun resetInputs() {
        origin = null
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

    fun keyboard(scan: Int, down: Boolean, repeat: Int): Boolean {
        if (!active) return false
        if (repeat == 0) {
            val name = HostBridge.keyboardName(scan)
            if (name.isNotEmpty()) update("Keyboard/$name", down)
            checkReleased()
        }
        return true
    }

    fun pointer(action: Int, id: Int, x: Float, y: Float, scroll: Float): Boolean {
        if (!active) return false
        if (action == 4) {
            // A cancelled drag has no button-up. Discard the whole unfinished chord
            // and let the scene cancel its pointer input too.
            origin = null
            discardChord("Pointer-")
            return false
        }
        fun pulse(axis: String, delta: Float) {
            val key = "Pointer-0/$axis" + if (delta < 0) "-" else "+"
            update(key, true)
            update(key, false)
        }
        when (action) {
            0, 2 -> {
                val name = when (id) {
                    0 -> "LeftButton"
                    1 -> "RightButton"
                    2 -> "MiddleButton"
                    else -> "Button$id"
                }
                update("Pointer-0/$name", action == 0)
            }
            1 -> if (held.none { it.startsWith("Pointer-") }) {
                val start = origin ?: (x to y).also { origin = it }
                val dx = x - start.first
                val dy = y - start.second
                if (maxOf(kotlin.math.abs(dx), kotlin.math.abs(dy)) >= 24f) {
                    if (kotlin.math.abs(dx) > kotlin.math.abs(dy)) pulse("X", dx) else pulse("Y", dy)
                    origin = x to y
                }
            }
            3 -> if (scroll != 0f) pulse(if (id == 1) "WheelX" else "WheelY", scroll)
        }
        checkReleased()
        return true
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
            if (fullAxis) {
                val value = kotlin.math.abs(values[i])
                if (value <= 0.25f || value >= 0.6f) update("SDL-${id - 100}/Full$axis", value >= 0.6f)
                continue
            }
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
