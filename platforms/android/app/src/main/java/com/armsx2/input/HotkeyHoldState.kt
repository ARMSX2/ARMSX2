package com.armsx2.input

/** A chord belongs to the devices its buttons are held on ([HotkeyDevices]). */
internal class HotkeyHoldState {
    private data class Binding(val devices: Set<Int>, val key: Int, val modifier: Int?)
    private val held = mutableSetOf<Binding>()

    val active: Boolean get() = held.isNotEmpty()

    /** [deviceId] completed the chord; [partners] are the other devices that hold a button of it. */
    fun start(mainKey: Int, modifierKey: Int?, deviceId: Int = 0, partners: Set<Int> = emptySet()) {
        held.add(Binding(partners + deviceId, mainKey, modifierKey))
    }

    /** Restore the underlying speed only when the last binding releases. */
    fun release(key: Int, deviceId: Int = 0): Boolean =
        active && held.removeAll { deviceId in it.devices && (it.key == key || it.modifier == key) } && !active

    fun clear(deviceId: Int? = null): Boolean =
        active && held.removeAll { deviceId == null || deviceId in it.devices } && !active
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

/**
 * The hotkey buttons held on each input device, and which of them can make a combo together.
 *
 * Buttons of two controllers never do, so two players cannot set off a hotkey between them. A device
 * that is not a controller (volume keys, a keyboard, an app that turns one button into another) belongs
 * to no player, so its keys make combos with the buttons of every device.
 *
 * [controllerOf] tells which controller a device is part of, or null when it is not one.
 */
internal class HotkeyDevices(private val controllerOf: (Int) -> Int?) {
    private class Device(val controller: Int?) {
        val buttons = HotkeyButtons()
        fun combinesWith(other: Device) =
            controller == null || other.controller == null || controller == other.controller
    }

    private val devices = HashMap<Int, Device>()

    private fun device(deviceId: Int) = devices.getOrPut(deviceId) { Device(controllerOf(deviceId)) }

    operator fun get(deviceId: Int): HotkeyButtons = device(deviceId).buttons

    /** Every held key that can make a combo with a key of [deviceId], those of [deviceId] included. */
    fun heldWith(deviceId: Int): Set<Int> {
        val own = device(deviceId)
        var all: HashSet<Int>? = null
        for (other in devices.values) {
            if (other === own || other.buttons.keys.isEmpty() || !own.combinesWith(other)) continue
            all = (all ?: HashSet(own.buttons.keys)).apply { addAll(other.buttons.keys) }
        }
        return all ?: own.buttons.keys
    }

    /** The other devices that hold one of [keys], the buttons of a combo that [deviceId] completed. */
    fun partners(deviceId: Int, keys: Set<Int>): Set<Int> {
        val own = device(deviceId)
        return devices.filterValues { other ->
            other !== own && own.combinesWith(other) && other.buttons.keys.any { it in keys }
        }.keys
    }

    fun cancel() = devices.values.forEach { it.buttons.cancel() }

    fun remove(deviceId: Int) { devices.remove(deviceId) }

    fun clear() = devices.clear()
}

/**
 * What a key event of the button [h] is bound to does. [press] runs the hotkey, once per press: Android
 * repeats the press for as long as the button is held, and [repeatCount] counts the repeats. The gyro
 * hold follows the button down and up instead, through [aim].
 */
internal fun hotkeyKeyEvent(
    h: ControllerMappings.SysHotkey, down: Boolean, repeatCount: Int, aim: (Boolean) -> Unit, press: () -> Unit,
) {
    if (repeatCount != 0) return
    if (h == ControllerMappings.SysHotkey.GYRO_HOLD) aim(down) else if (down) press()
}
