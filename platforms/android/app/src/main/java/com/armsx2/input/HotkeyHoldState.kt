package com.armsx2.input

/** A chord belongs to the controller that completed it. */
internal class HotkeyHoldState {
    private data class Binding(val deviceId: Int, val key: Int, val modifier: Int?)
    private val held = mutableSetOf<Binding>()

    val active: Boolean get() = held.isNotEmpty()

    fun start(mainKey: Int, modifierKey: Int?, deviceId: Int = 0) {
        held.add(Binding(deviceId, mainKey, modifierKey))
    }

    /** Restore the underlying speed only when the last binding releases. */
    fun release(key: Int, deviceId: Int = 0): Boolean =
        active && held.removeAll { it.deviceId == deviceId && (it.key == key || it.modifier == key) } && !active

    fun clear(deviceId: Int? = null): Boolean =
        active && held.removeAll { deviceId == null || it.deviceId == deviceId } && !active
}

internal class SpeedHotkeys {
    enum class Toggle { FAST, SLOW }
    val hold = HotkeyHoldState()
    var latched: Toggle? = null
        private set

    fun toggle(choice: Toggle) {
        hold.clear()
        latched = if (latched == choice) null else choice
    }

    fun reset() {
        hold.clear()
        latched = null
    }

    /** Native LimiterModeType. A momentary hold cannot slow unlimited play. */
    fun mode(limited: Boolean, unlimitedTurbo: Boolean, hardcore: Boolean = false): Int {
        if (hardcore && latched == Toggle.SLOW) latched = null
        return when {
            hold.active && !limited && latched == null -> 3
            hold.active || latched == Toggle.FAST -> if (unlimitedTurbo) 3 else 1
            latched == Toggle.SLOW -> 2
            limited -> 0
            else -> 3
        }
    }
}

/** A device can report one trigger as both a key and an axis. Only the first
 *  source to press it updates the chord and dispatches its release. */
internal class HotkeyButtons {
    val keys = HashSet<Int>()
    private val sticks = HashSet<Int>()
    val triggers = HashSet<Int>()
    private val axisOwner = HashMap<Int, Boolean>()

    fun cancel() {
        // A key-up can be lost on focus change. A held axis still owes its
        // release to a turbo, latch or macro when it next reports neutral.
        keys.clear()
        axisOwner.entries.removeAll { !it.value }
    }

    fun stickEdge(key: Int, pressed: Boolean) =
        if (pressed) sticks.add(key) else sticks.remove(key)

    fun triggerEdge(key: Int, axis: Boolean, down: Boolean): Boolean {
        if (down) {
            if (axisOwner.putIfAbsent(key, axis) != null) return false
            keys.add(key)
        } else {
            if (!axisOwner.remove(key, axis)) return false
            keys.remove(key)
        }
        return true
    }
}

/** Hotkeys that act again on every repeat of a held button. */
private val REPEATING = setOf(
    ControllerMappings.SysHotkey.MENU, ControllerMappings.SysHotkey.SCREENSHOT,
    ControllerMappings.SysHotkey.CYCLE_SLOT, ControllerMappings.SysHotkey.PREV_SLOT,
    ControllerMappings.SysHotkey.TEXTURE_DUMP, ControllerMappings.SysHotkey.RES_UP,
    ControllerMappings.SysHotkey.RES_DOWN, ControllerMappings.SysHotkey.ACHIEVEMENTS,
    ControllerMappings.SysHotkey.SAVE_AND_EXIT, ControllerMappings.SysHotkey.RESET_GAME,
)

/**
 * What a key event of the button [h] is bound to does. Android repeats the press for as long as the
 * button is held, and [repeatCount] counts the repeats. [press] runs the hotkey; the gyro hold
 * follows the button down and up instead, through [aim].
 */
internal fun hotkeyKeyEvent(
    h: ControllerMappings.SysHotkey, down: Boolean, repeatCount: Int, aim: (Boolean) -> Unit, press: () -> Unit,
) {
    if (repeatCount != 0 && h !in REPEATING) return
    if (h == ControllerMappings.SysHotkey.GYRO_HOLD) aim(down) else if (down) press()
}
