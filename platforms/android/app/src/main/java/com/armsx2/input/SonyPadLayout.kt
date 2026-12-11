package com.armsx2.input

import android.hardware.Sensor
import android.os.Build
import android.util.Log
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import kotlin.math.abs

/**
 * Puts a DualSense or DualShock 4 back into the standard gamepad layout when Android hands it to
 * the app in another order.
 *
 * On a phone whose kernel lacks the PlayStation driver, a DualSense is run by the generic HID
 * driver and its buttons arrive in the order its own HID descriptor lists them: Square, Cross,
 * Circle, Triangle, L1, R1, L2, R2, Create, Options, L3, R3, PS, touchpad. Current Android ships a
 * fallback layout file that names those correctly, and then nothing here applies. A phone whose
 * Android build lacks that fallback names them with its generic file instead: A, B, C, X, Y, Z,
 * L1, R1, L2, R2, Select, Start, Mode, ThumbL. Every face button and shoulder lands one place off,
 * Circle and R1 come in as Button C and Button Z (which nothing binds), and the analog triggers
 * come in on RX/RY, which no pad path reads as triggers.
 *
 * Three mismatches of driver and layout file are corrected, each only on evidence a correctly
 * mapped pad can never show:
 *  - [Layout.HID_ORDER]: generic driver, generic layout file. Recognised on connection by its
 *    Button C / Button Z keys. Buttons in HID order, the analog triggers on RX/RY, the right stick
 *    already on Z/RZ.
 *  - [Layout.HID_ORDER_SONY_FILE]: generic driver, Sony's own (non-fallback) file. Same axes as a
 *    correct pad. Recognised on connection by its keys: over Bluetooth the generic driver's pad has
 *    no button where Sony's file puts R3, and Sony's file names no touchpad key, where the fallback
 *    file and the PlayStation driver have both. Otherwise (over USB) by released triggers that read
 *    as a right stick held hard into its corner, which a round stick gate cannot reach, or by Circle
 *    or R1 arriving with no key name at all. Buttons in HID order, the right stick on the trigger
 *    axes, the triggers on Z/RZ.
 *  - [Layout.SONY_DRIVER_GENERIC_FILE]: PlayStation driver, generic layout file (an Android build
 *    with no DualSense file). Recognised on connection by RX/RY with no trigger axes and no
 *    Button C / Z. Triangle and Square swapped, the triggers on Z/RZ, the right stick on RX/RY.
 *
 * Buttons are put back by SCAN code, the raw Linux code no layout file rewrites, and the axes by
 * moving their values to where a standard pad has them. MainActivityRuntime does both once, at
 * the top of its key and motion dispatch, so binding, menus, hotkeys and gameplay all see one
 * layout; a dialog or menu that is a window of its own gets the same from [SonyPadWindows]. Main
 * thread only, like the dispatch it serves.
 */
object SonyPadLayout {
    private const val TAG = "SonyPadLayout"

    enum class Layout { HID_ORDER, HID_ORDER_SONY_FILE, SONY_DRIVER_GENERIC_FILE }

    private const val SONY = 0x054C
    private val DUALSENSE = setOf(0x0CE6, 0x0DF2) // DualSense, DualSense Edge
    private val DUALSHOCK4 = setOf(0x05C4, 0x09CC, 0x0BA0) // v1, v2, USB wireless adapter

    // Linux button codes. HID button n of a game pad becomes BTN_GAMEPAD + n - 1 under the generic
    // driver; the PlayStation driver uses the named gamepad codes, and never BTN_C or BTN_Z.
    private const val BTN_GAMEPAD = 0x130
    private const val BTN_C = 0x132
    private const val BTN_NORTH = 0x133
    private const val BTN_WEST = 0x134
    private const val BTN_Z = 0x135

    /** The standard key for each button in HID order (scan code BTN_GAMEPAD + index). */
    private val HID_ORDER_KEYS = intArrayOf(
        KeyEvent.KEYCODE_BUTTON_X, // Square
        KeyEvent.KEYCODE_BUTTON_A, // Cross
        KeyEvent.KEYCODE_BUTTON_B, // Circle
        KeyEvent.KEYCODE_BUTTON_Y, // Triangle
        KeyEvent.KEYCODE_BUTTON_L1,
        KeyEvent.KEYCODE_BUTTON_R1,
        KeyEvent.KEYCODE_BUTTON_L2,
        KeyEvent.KEYCODE_BUTTON_R2,
        KeyEvent.KEYCODE_BUTTON_SELECT, // Share / Create
        KeyEvent.KEYCODE_BUTTON_START, // Options
        KeyEvent.KEYCODE_BUTTON_THUMBL, // L3
        KeyEvent.KEYCODE_BUTTON_THUMBR, // R3
        KeyEvent.KEYCODE_BUTTON_MODE, // PS
        // Touchpad click and the DualSense's mute button. With the PlayStation driver neither is a
        // pad key at all, so they get keys no default binding uses: left as ThumbL and ThumbR they
        // would press L3 and R3.
        KeyEvent.KEYCODE_BUTTON_1,
        KeyEvent.KEYCODE_BUTTON_2,
    )

    /** What is known about one input device. [layout] null = nothing to correct. */
    private class Entry(
        val layout: Layout?,
        /** A DualSense or DualShock 4, so a scan code only the generic driver sends can still
         *  reclassify it ([fixKey]). */
        val family: Boolean,
        /** A DualSense with Sony's axis set on the generic driver: correctly mapped by the fallback
         *  file, or HID order under Sony's file. Its motion tells which ([sonyFileAtRest]). */
        val sonyFileSuspect: Boolean,
        /** min and max of the axes the correction reads, by axis. */
        val ranges: Map<Int, FloatArray>,
    ) {
        /** [axis]'s value in [c] as 0..1 of its range. */
        fun unit(axis: Int, c: MotionEvent.PointerCoords): Float {
            val r = ranges[axis] ?: return c.getAxisValue(axis).coerceIn(0f, 1f)
            val span = r[1] - r[0]
            if (span <= 0f) return 0f
            return ((c.getAxisValue(axis) - r[0]) / span).coerceIn(0f, 1f)
        }

        /** [axis]'s value in [c] as -1..1 of its range. */
        fun stick(axis: Int, c: MotionEvent.PointerCoords): Float = unit(axis, c) * 2f - 1f

        /**
         * A trigger's travel, 0..1, read from [axis]. Android starts every axis at exactly 0 and
         * moves it only when the pad reports a change, and a released trigger never changes until
         * it is first pressed. On a -1..1 axis that 0 is no position the pad can report (its values
         * fall either side of it), so it reads as released, not as half pressed.
         */
        fun trigger(axis: Int, c: MotionEvent.PointerCoords): Float {
            val r = ranges[axis]
            if (r != null && r[0] < 0f && c.getAxisValue(axis) == 0f) return 0f
            return unit(axis, c)
        }
    }

    private val NONE = Entry(null, false, false, emptyMap())
    private val entries = HashMap<Int, Entry>()

    /** Layouts learned from a pad's own events ([reclassify], [fixMotion]), kept until the pad is
     *  removed: a device-changed notice re-reads the device but must not undo what it showed. */
    private val learned = HashMap<Int, Layout>()

    /** The key each held button of these pads went out as, by device and scan code ([fixKey]). */
    private val pressed = HashMap<Long, Int>()

    private fun pressKey(deviceId: Int, scanCode: Int): Long =
        (deviceId.toLong() shl 32) or (scanCode.toLong() and 0xffffffffL)

    private fun entryFor(deviceId: Int): Entry {
        if (deviceId <= 0) return NONE // synthetic and virtual devices (the USB takeover's are negative)
        entries[deviceId]?.let { return it }
        val dev = runCatching { InputDevice.getDevice(deviceId) }.getOrNull() ?: return NONE
        var entry = runCatching { classify(dev) }.getOrDefault(NONE)
        if (entry.family && entry.layout == null) learned[deviceId]?.let { entry = Entry(it, true, false, entry.ranges) }
        entries[deviceId] = entry
        if (entry.layout != null) Log.i(TAG, "${describe(dev)} arrives as ${entry.layout}; corrected")
        return entry
    }

    private fun classify(dev: InputDevice): Entry {
        val family = dev.vendorId == SONY &&
            (dev.productId in DUALSENSE || dev.productId in DUALSHOCK4) &&
            (dev.supportsSource(InputDevice.SOURCE_GAMEPAD) || dev.supportsSource(InputDevice.SOURCE_JOYSTICK))
        if (!family) return NONE
        val layout = layoutOf(dev)
        val suspect = layout == null && dev.productId in DUALSENSE &&
            dev.getMotionRange(MotionEvent.AXIS_LTRIGGER) != null && dev.getMotionRange(MotionEvent.AXIS_RTRIGGER) != null &&
            dev.getMotionRange(MotionEvent.AXIS_RX) == null && genericDriver(dev)
        return Entry(layout, true, suspect, rangesOf(dev))
    }

    private fun layoutOf(dev: InputDevice): Layout? {
        fun has(axis: Int) = dev.getMotionRange(axis) != null
        val sticks = has(MotionEvent.AXIS_X) && has(MotionEvent.AXIS_Y) &&
            has(MotionEvent.AXIS_Z) && has(MotionEvent.AXIS_RZ)
        if (!sticks) return null
        val rxRy = has(MotionEvent.AXIS_RX) && has(MotionEvent.AXIS_RY)
        val triggers = has(MotionEvent.AXIS_LTRIGGER) && has(MotionEvent.AXIS_RTRIGGER)
        // Button C and Button Z exist only in HID order under the generic layout file.
        val cz = dev.hasKeys(KeyEvent.KEYCODE_BUTTON_C, KeyEvent.KEYCODE_BUTTON_Z).any { it }
        val dualSense = dev.productId in DUALSENSE
        return when {
            cz && rxRy -> Layout.HID_ORDER
            // Sony's file on the generic driver. Its Bluetooth buttons end at the touchpad, one
            // short of the code Sony's file calls R3, and Sony's file has no touchpad key. The
            // PlayStation driver always has R3; the fallback file names R3 and the touchpad.
            dualSense && triggers && !rxRy && !cz && genericDriver(dev) &&
                dev.hasKeys(KeyEvent.KEYCODE_BUTTON_THUMBR, KeyEvent.KEYCODE_BUTTON_1).none { it } ->
                Layout.HID_ORDER_SONY_FILE
            // The generic file on the PlayStation driver: stick and trigger axes and no Button C/Z,
            // which the generic driver always has under that file. A pad with a correct file never
            // has RX/RY without trigger axes.
            dualSense && rxRy && !triggers && !cz && !genericDriver(dev) ->
                Layout.SONY_DRIVER_GENERIC_FILE
            else -> null
        }
    }

    /** True when [dev] looks run by the kernel's generic HID driver rather than its PlayStation one. */
    private fun genericDriver(dev: InputDevice): Boolean {
        // The generic driver gives a game pad's axes a flat of 1/16 of their range; the PlayStation
        // driver gives none, and registers the pad's motion sensors, battery and lights.
        if ((dev.getMotionRange(MotionEvent.AXIS_X)?.flat ?: 0f) <= 0f) return false
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            val driverExtras = runCatching {
                dev.sensorManager.getSensorList(Sensor.TYPE_ALL).isNotEmpty() ||
                    dev.batteryState.isPresent ||
                    dev.lightsManager.lights.isNotEmpty()
            }.getOrDefault(true)
            if (driverExtras) return false
        }
        return true
    }

    private fun rangesOf(dev: InputDevice): Map<Int, FloatArray> {
        val out = HashMap<Int, FloatArray>()
        for (axis in intArrayOf(
            MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ, MotionEvent.AXIS_RX, MotionEvent.AXIS_RY,
            MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_RTRIGGER,
        )) {
            val r = dev.getMotionRange(axis) ?: continue
            out[axis] = floatArrayOf(r.min, r.max)
        }
        return out
    }

    /** Re-reads [deviceId] next time it is seen. Call when a device is added, changed or removed. */
    fun forget(deviceId: Int, removed: Boolean = false) {
        entries.remove(deviceId)
        if (removed) {
            learned.remove(deviceId)
            pressed.keys.removeAll { (it ushr 32).toInt() == deviceId }
            fallbacks.keys.removeAll { (it ushr 32).toInt() == deviceId }
        }
    }

    /** The correction applied to [deviceId]'s events, or null for none. */
    fun layoutOf(deviceId: Int): Layout? = entryFor(deviceId).layout

    /**
     * The axes a corrected pad has, as the rest of the app must see them after [fixMotion]: both
     * sticks, both analog triggers (and their BRAKE / GAS copies) and the hat, and nothing on
     * RX/RY. Null for any other device.
     */
    fun hasAxis(deviceId: Int, axis: Int): Boolean? {
        if (entryFor(deviceId).layout == null) return null
        return when (axis) {
            MotionEvent.AXIS_X, MotionEvent.AXIS_Y, MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ,
            MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_BRAKE, MotionEvent.AXIS_GAS,
            MotionEvent.AXIS_HAT_X, MotionEvent.AXIS_HAT_Y,
            -> true
            else -> false
        }
    }

    /** [event] as a standard pad would send it, or [event] itself when nothing needs changing. */
    fun fixKey(event: KeyEvent): KeyEvent {
        val scan = event.scanCode
        // A fallback key (Back for an unhandled B, say) carries the scan code of the press it
        // stands in for; it is a different key and stays as it is.
        if (scan == 0 || event.flags and KeyEvent.FLAG_FALLBACK != 0) return event
        val entry = entryFor(event.deviceId)
        if (!entry.family) return event
        // Every press of these pads is remembered with the key it went out as, corrected or not,
        // and its release goes out as the same key: a pad reclassified while a button is held
        // (its first Circle press, say) can never strand that button down.
        val id = pressKey(event.deviceId, scan)
        val code = when (event.action) {
            KeyEvent.ACTION_DOWN ->
                (if (event.repeatCount > 0) pressed[id] else null)
                    ?: (correctedCode(event, entry, scan) ?: event.keyCode).also { pressed[id] = it }
            KeyEvent.ACTION_UP -> pressed.remove(id) ?: correctedCode(event, entry, scan) ?: event.keyCode
            else -> correctedCode(event, entry, scan) ?: event.keyCode
        }
        if (code == event.keyCode) return event
        return KeyEvent(
            event.downTime, event.eventTime, event.action, code, event.repeatCount,
            event.metaState, event.deviceId, scan, event.flags, event.source,
        )
    }

    /** The fallback key each corrected press started, by device and scan code ([dispatchFixed]). */
    private val fallbacks = HashMap<Long, Int>()

    /**
     * Dispatches [fixed], a corrected key from [fixKey], through [dispatch], and returns true: the
     * event is always reported handled. When nothing handles a key, Android sends its fallback key
     * (Select for A, Back for B) worked out from the key it delivered, which for these pads is the
     * uncorrected one: Cross would go Back and Circle would select. So the fallback is worked out
     * here from the corrected key ([fallbackFor]) and sent the way Android would, with each repeat
     * and with the release, and Android's own is never sent.
     */
    fun dispatchFixed(fixed: KeyEvent, dispatch: (KeyEvent) -> Boolean): Boolean {
        val id = pressKey(fixed.deviceId, fixed.scanCode)
        if (fixed.action == KeyEvent.ACTION_DOWN && fixed.repeatCount == 0) fallbacks.remove(id)
        val handled = dispatch(fixed)
        val running = fallbacks[id]
        if (running != null) {
            if (fixed.action == KeyEvent.ACTION_UP) fallbacks.remove(id)
            dispatch(fallbackOf(fixed, running))
        } else if (!handled && fixed.action == KeyEvent.ACTION_DOWN && fixed.repeatCount == 0 && fixed.metaState == 0) {
            val code = fallbackFor(fixed.keyCode)
            if (code != KeyEvent.KEYCODE_UNKNOWN) {
                fallbacks[id] = code
                dispatch(fallbackOf(fixed, code))
            }
        }
        return true
    }

    /** Android's fallback for an unhandled pad key, as its generic key character map (which these
     *  pads use) defines it with no modifier held. The PS button's (Home) is the system's alone, and
     *  its key is never one the correction changes. */
    private fun fallbackFor(code: Int): Int = when (code) {
        KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_THUMBL, KeyEvent.KEYCODE_BUTTON_THUMBR,
        KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_BUTTON_1, KeyEvent.KEYCODE_BUTTON_2,
        -> KeyEvent.KEYCODE_DPAD_CENTER
        KeyEvent.KEYCODE_BUTTON_B -> KeyEvent.KEYCODE_BACK
        KeyEvent.KEYCODE_BUTTON_X -> KeyEvent.KEYCODE_DEL
        KeyEvent.KEYCODE_BUTTON_Y -> KeyEvent.KEYCODE_SPACE
        KeyEvent.KEYCODE_BUTTON_SELECT -> KeyEvent.KEYCODE_MENU
        else -> KeyEvent.KEYCODE_UNKNOWN
    }

    private fun fallbackOf(e: KeyEvent, code: Int) = KeyEvent(
        e.downTime, e.eventTime, e.action, code, e.repeatCount, e.metaState, e.deviceId, e.scanCode,
        e.flags or KeyEvent.FLAG_FALLBACK, e.source,
    )

    /** The key [scan] stands for under [entry]'s correction, or null when it needs none. */
    private fun correctedCode(event: KeyEvent, entry: Entry, scan: Int): Int? {
        var layout = entry.layout
        if (layout == null) {
            // Circle or R1 in HID order that Android left unnamed or called Button C / Z: the pad
            // is in HID order whatever it looked like when it connected. A DualShock 4 on an old
            // kernel sends these codes too, but Android's own file names them Circle and R1, and
            // that pad is left alone.
            if (!entry.family || (scan != BTN_C && scan != BTN_Z)) return null
            layout = reclassify(event.deviceId, event.keyCode) ?: return null
        }
        return when (layout) {
            Layout.HID_ORDER, Layout.HID_ORDER_SONY_FILE -> HID_ORDER_KEYS.getOrNull(scan - BTN_GAMEPAD)
            Layout.SONY_DRIVER_GENERIC_FILE -> when (scan) {
                BTN_NORTH -> KeyEvent.KEYCODE_BUTTON_Y // Triangle
                BTN_WEST -> KeyEvent.KEYCODE_BUTTON_X // Square
                else -> null
            }
        }
    }

    /**
     * Marks [deviceId] as HID order after Circle or R1 arrived as [keyCode]: unnamed means Sony's
     * file sits on the generic driver, Button C / Z means the generic file does. Anything else, or
     * axes that don't fit that file, and the pad is left as it is.
     */
    private fun reclassify(deviceId: Int, keyCode: Int): Layout? {
        val dev = runCatching { InputDevice.getDevice(deviceId) }.getOrNull() ?: return null
        fun has(axis: Int) = dev.getMotionRange(axis) != null
        val layout = when (keyCode) {
            KeyEvent.KEYCODE_UNKNOWN ->
                if (has(MotionEvent.AXIS_LTRIGGER) && has(MotionEvent.AXIS_RTRIGGER) &&
                    has(MotionEvent.AXIS_Z) && has(MotionEvent.AXIS_RZ) && !has(MotionEvent.AXIS_RX)
                ) Layout.HID_ORDER_SONY_FILE else null
            KeyEvent.KEYCODE_BUTTON_C, KeyEvent.KEYCODE_BUTTON_Z ->
                if (has(MotionEvent.AXIS_RX) && has(MotionEvent.AXIS_RY)) Layout.HID_ORDER else null
            else -> null
        } ?: return null
        entries[deviceId] = Entry(layout, true, false, rangesOf(dev))
        learned[deviceId] = layout
        Log.i(TAG, "${describe(dev)} sent a generic-driver button; corrected as $layout")
        return layout
    }

    /**
     * True when [ev] reads as Sony's file on the generic driver at rest: both "right stick" axes
     * (the triggers, released) pinned at -1, and both "trigger" axes (the right stick, centred)
     * near half. On a correctly mapped pad that is a right stick held hard into its up-left corner,
     * past what a round gate allows, with both triggers held at exactly half.
     */
    private fun sonyFileAtRest(ev: MotionEvent): Boolean =
        ev.getAxisValue(MotionEvent.AXIS_Z) <= -0.98f && ev.getAxisValue(MotionEvent.AXIS_RZ) <= -0.98f &&
            abs(ev.getAxisValue(MotionEvent.AXIS_LTRIGGER) - 0.5f) <= 0.15f &&
            abs(ev.getAxisValue(MotionEvent.AXIS_RTRIGGER) - 0.5f) <= 0.15f

    private fun describe(dev: InputDevice): String =
        dev.name + " (" + "%04x:%04x".format(dev.vendorId, dev.productId) + ")"

    /**
     * [ev] with the sticks and triggers where a standard pad has them, or [ev] itself when nothing
     * needs moving. A new event belongs to the caller, who recycles it after dispatching it.
     */
    fun fixMotion(ev: MotionEvent): MotionEvent {
        var entry = entryFor(ev.deviceId)
        if (entry.layout == null && !entry.sonyFileSuspect) return ev
        if (ev.pointerCount != 1) return ev
        if (!ev.isFromSource(InputDevice.SOURCE_JOYSTICK) && !ev.isFromSource(InputDevice.SOURCE_GAMEPAD)) return ev
        if (entry.layout == null) {
            if (!sonyFileAtRest(ev)) return ev
            val dev = runCatching { InputDevice.getDevice(ev.deviceId) }.getOrNull() ?: return ev
            entry = Entry(Layout.HID_ORDER_SONY_FILE, true, false, rangesOf(dev))
            entries[ev.deviceId] = entry
            learned[ev.deviceId] = Layout.HID_ORDER_SONY_FILE
            Log.i(TAG, "${describe(dev)} rests like ${Layout.HID_ORDER_SONY_FILE}; corrected")
        }
        val layout = entry.layout ?: return ev
        val props = arrayOf(MotionEvent.PointerProperties())
        ev.getPointerProperties(0, props[0])
        val coords = arrayOf(MotionEvent.PointerCoords())
        var out: MotionEvent? = null
        // Every batched sample, oldest first, then the current one.
        for (h in 0..ev.historySize) {
            val time: Long
            if (h < ev.historySize) {
                ev.getHistoricalPointerCoords(0, h, coords[0])
                time = ev.getHistoricalEventTime(h)
            } else {
                ev.getPointerCoords(0, coords[0])
                time = ev.eventTime
            }
            move(layout, entry, coords[0])
            val o = out
            if (o == null) {
                out = MotionEvent.obtain(
                    ev.downTime, time, ev.action, 1, props, coords, ev.metaState, ev.buttonState,
                    ev.xPrecision, ev.yPrecision, ev.deviceId, ev.edgeFlags, ev.source, ev.flags,
                )
            } else {
                o.addBatch(time, coords, ev.metaState)
            }
        }
        return out ?: ev
    }

    private fun move(layout: Layout, e: Entry, c: MotionEvent.PointerCoords) {
        when (layout) {
            Layout.HID_ORDER -> {
                c.setAxisValue(MotionEvent.AXIS_LTRIGGER, e.trigger(MotionEvent.AXIS_RX, c))
                c.setAxisValue(MotionEvent.AXIS_RTRIGGER, e.trigger(MotionEvent.AXIS_RY, c))
                c.setAxisValue(MotionEvent.AXIS_RX, 0f)
                c.setAxisValue(MotionEvent.AXIS_RY, 0f)
            }
            Layout.HID_ORDER_SONY_FILE -> {
                val rightX = e.stick(MotionEvent.AXIS_LTRIGGER, c)
                val rightY = e.stick(MotionEvent.AXIS_RTRIGGER, c)
                c.setAxisValue(MotionEvent.AXIS_LTRIGGER, e.trigger(MotionEvent.AXIS_Z, c))
                c.setAxisValue(MotionEvent.AXIS_RTRIGGER, e.trigger(MotionEvent.AXIS_RZ, c))
                c.setAxisValue(MotionEvent.AXIS_Z, rightX)
                c.setAxisValue(MotionEvent.AXIS_RZ, rightY)
            }
            Layout.SONY_DRIVER_GENERIC_FILE -> {
                val rightX = e.stick(MotionEvent.AXIS_RX, c)
                val rightY = e.stick(MotionEvent.AXIS_RY, c)
                c.setAxisValue(MotionEvent.AXIS_LTRIGGER, e.trigger(MotionEvent.AXIS_Z, c))
                c.setAxisValue(MotionEvent.AXIS_RTRIGGER, e.trigger(MotionEvent.AXIS_RZ, c))
                c.setAxisValue(MotionEvent.AXIS_Z, rightX)
                c.setAxisValue(MotionEvent.AXIS_RZ, rightY)
                c.setAxisValue(MotionEvent.AXIS_RX, 0f)
                c.setAxisValue(MotionEvent.AXIS_RY, 0f)
            }
        }
        // Android copies each analog trigger onto BRAKE / GAS, and pad code reads whichever is
        // larger; uncorrected, those copies would carry the right stick (Sony's file) or nothing.
        c.setAxisValue(MotionEvent.AXIS_BRAKE, c.getAxisValue(MotionEvent.AXIS_LTRIGGER))
        c.setAxisValue(MotionEvent.AXIS_GAS, c.getAxisValue(MotionEvent.AXIS_RTRIGGER))
    }
}
