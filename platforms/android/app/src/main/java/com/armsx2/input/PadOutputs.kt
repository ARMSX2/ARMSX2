// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

// Serialize the JNI write with the state change. A late release must never overwrite a newer press.
// A null range follows the live pressure modifier. Zero is the native full-press sentinel.
internal class PadOutputs(
    private val pressure: (Int) -> Int,
    private val modifierChanged: (Boolean) -> Unit = {},
    private val emit: (Int, Int, Int, Boolean) -> Unit,
) {
    private val modifiers = HashSet<String>()

    @Synchronized
    fun modifier(owner: String, down: Boolean) {
        val active = modifiers.isNotEmpty()
        if (down) modifiers.add(owner) else modifiers.remove(owner)
        if (active == modifiers.isNotEmpty()) return
        modifierChanged(!active)
        refresh()
    }

    @Synchronized
    fun toggleModifier(): Boolean {
        val down = "toggle" !in modifiers
        modifier("toggle", down)
        return down
    }

    @Synchronized
    fun clearModifiers() {
        modifiers.clear()
        modifierChanged(false)
        refresh()
    }

    inline fun routeTrigger(turbo: Boolean, latch: Boolean, ownEdge: Boolean, edge: () -> Unit, travel: () -> Unit) {
        if (turbo || latch) {
            if (ownEdge) edge()
        } else {
            travel()
        }
    }

    private inner class Output(val port: Int, val code: Int) {
        val held = HashMap<String, Int?>()
        private var last = 0

        fun update(force: Boolean = false) {
            val value = held.values.maxOfOrNull { range ->
                (range ?: pressure(code)).takeIf { it > 0 } ?: 32767
            } ?: 0
            if (!force && value == last) return
            last = value
            emit(port, code, value, value != 0)
        }
    }

    private val outputs = linkedMapOf<Pair<Int, Int>, Output>()

    @Synchronized
    fun set(owner: String, port: Int, code: Int, down: Boolean, range: Int? = null, force: Boolean = false) {
        val key = port to code
        val output = if (down) outputs.getOrPut(key) { Output(port, code) } else outputs[key] ?: return
        if (down) output.held[owner] = range else output.held.remove(owner)
        output.update(force)
        if (output.held.isEmpty()) outputs.remove(key)
    }

    @Synchronized
    fun refresh() = outputs.values.forEach { it.update() }

    @Synchronized
    fun release(prefix: String) {
        val reset = modifiers.removeAll { it.startsWith(prefix) } && modifiers.isEmpty()
        if (reset) modifierChanged(false)
        outputs.values.removeAll { output ->
            if (output.held.keys.removeAll { it.startsWith(prefix) } || reset) output.update()
            output.held.isEmpty()
        }
    }

    @Synchronized
    fun clear() {
        outputs.clear()
        clearModifiers()
    }
}
