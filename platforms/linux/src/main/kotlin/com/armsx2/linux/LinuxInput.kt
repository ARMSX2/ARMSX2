// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import androidx.compose.ui.focus.FocusDirection
import androidx.compose.ui.focus.FocusManager
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.pointer.PointerEventType
import androidx.compose.ui.input.pointer.PointerId
import androidx.compose.ui.input.pointer.PointerType
import androidx.compose.ui.platform.PlatformTextInputMethodRequest
import androidx.compose.ui.scene.ComposeScenePointer
import androidx.compose.ui.text.TextRange
import androidx.compose.ui.text.input.CommitTextCommand
import androidx.compose.ui.text.input.DeleteSurroundingTextCommand
import androidx.compose.ui.text.input.SetSelectionCommand
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.common.PadInput

/** Turns what the host sends into the events the app's own controller code and Compose expect. UI thread. */
object LinuxInput {
    private class Pad {
        var hatX = 0f
        var hatY = 0f
        var axes = FloatArray(8)
        val held = HashSet<Int>()
        var setupDirection: FocusDirection? = null
    }
    private val pads = HashMap<Int, Pad>()
    private val down = HashMap<Pair<Int, Int>, Long>()
    private val modalEscapes = mutableSetOf<Int>()

    private val nintendoPads = mutableSetOf<Int>()
    private val facePresses = mutableMapOf<Pair<Int, Int>, Int>()

    fun device(id: Int, name: String, vendor: Int, product: Int, nintendo: Boolean, connected: Boolean) {
        if (connected && nintendo) nintendoPads.add(id) else nintendoPads.remove(id)
        if (connected) InputDevice.connect(id, name, vendor, product)
        else {
            InputDevice.disconnect(id)
            BindingCapture.disconnect(id)
            modalEscapes.remove(id)
            facePresses.keys.removeAll { it.first == id }
            // Whatever it held is let go, or a list would scroll for ever.
            pads.remove(id)?.let { MainActivityRuntime.instance?.dispatchGenericMotionEvent(motion(id, Pad())) }
        }
        com.armsx2.ui.touch.TouchControls.refreshGamepadConnected()
    }

    private var swapConfirm = false
    private var autoConfirm = true
    private var swapNorthWest = false

    fun readSettings() {
        val flat = HostBridge.getBaseSettings() ?: return
        fun setting(key: String) = (0 until flat.size / 3).lastOrNull {
            flat[it * 3] == "UI" && flat[it * 3 + 1] == key
        }?.let { flat[it * 3 + 2] }
        val confirm = setting("SwapOKFullscreenUI") ?: "auto"
        autoConfirm = confirm == "auto"
        swapConfirm = confirm == "true" || (autoConfirm && HostBridge.regionalCircleConfirm())
        swapNorthWest = setting("SDL2NintendoLayout") in listOf("true", "auto")
    }

    // Keep repeats and release paired with the press even if it changed the setting.
    internal fun menuButton(id: Int, button: Int, pressed: Boolean): Int {
        if (button != KeyEvent.KEYCODE_BUTTON_A && button != KeyEvent.KEYCODE_BUTTON_B &&
            button != KeyEvent.KEYCODE_BUTTON_X && button != KeyEvent.KEYCODE_BUTTON_Y) return button
        val key = id to button
        if (!pressed) return facePresses.remove(key) ?: button
        return facePresses.getOrPut(key) {
            val nintendo = id in nintendoPads
            val swap = swapConfirm || (autoConfirm && nintendo)
            when (button) {
                KeyEvent.KEYCODE_BUTTON_A -> if (swap) KeyEvent.KEYCODE_BUTTON_B else button
                KeyEvent.KEYCODE_BUTTON_B -> if (swap) KeyEvent.KEYCODE_BUTTON_A else button
                KeyEvent.KEYCODE_BUTTON_X -> if (swapNorthWest && nintendo) KeyEvent.KEYCODE_BUTTON_Y else button
                else -> if (swapNorthWest && nintendo) KeyEvent.KEYCODE_BUTTON_X else button
            }
        }
    }

    private fun motion(id: Int, p: Pad): MotionEvent = MotionEvent.joystick(
        id, android.os.SystemClock.uptimeMillis(),
        MotionEvent.AXIS_X.toFloat(), p.axes[0], MotionEvent.AXIS_Y.toFloat(), p.axes[1], MotionEvent.AXIS_Z.toFloat(), p.axes[2], MotionEvent.AXIS_RZ.toFloat(), p.axes[3],
        MotionEvent.AXIS_LTRIGGER.toFloat(), p.axes[4], MotionEvent.AXIS_RTRIGGER.toFloat(), p.axes[5],
        MotionEvent.AXIS_HAT_X.toFloat(), if (p.hatX != 0f) p.hatX else p.axes[6], MotionEvent.AXIS_HAT_Y.toFloat(), if (p.hatY != 0f) p.hatY else p.axes[7],
    )

    // ---- The setup pages ----

    /** Setup is the one place of the app without rows for a controller. There Compose's own focus is moved instead. */
    lateinit var focus: FocusManager
    private val inSetup get() = MainActivityRuntime.instance?.setupTakesPad() == true

    /** The control in setup that a press would work, to draw a ring around, or null. */
    fun setupFocus(): Rect? = if (inSetup && PadInput.active.value) LinuxUi.scene.focusManager.getFocusRect(afterLayout = false) else null

    private fun moveFocus(d: FocusDirection) {
        // The first press on a page only shows where the selection starts.
        focus.moveFocus(if (LinuxUi.scene.focusManager.hasFocus) d else FocusDirection.Next)
    }

    /** True if setup took the button. */
    private fun setupKey(e: KeyEvent): Boolean {
        PadInput.onKey(e)
        val down = e.action == KeyEvent.ACTION_DOWN
        when (e.keyCode) {
            KeyEvent.KEYCODE_DPAD_UP -> if (down) moveFocus(FocusDirection.Up)
            KeyEvent.KEYCODE_DPAD_DOWN -> if (down) moveFocus(FocusDirection.Down)
            KeyEvent.KEYCODE_DPAD_LEFT -> if (down) moveFocus(FocusDirection.Left)
            KeyEvent.KEYCODE_DPAD_RIGHT -> if (down) moveFocus(FocusDirection.Right)
            KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_ENTER -> when {
                LinuxUi.scene.focusManager.hasFocus -> toPage(KeyEvent(e.action, KeyEvent.KEYCODE_ENTER))
                down -> moveFocus(FocusDirection.Next)
            }
            // The rest would work the library behind setup.
            else -> return e.source and InputDevice.SOURCE_GAMEPAD == InputDevice.SOURCE_GAMEPAD
        }
        return true
    }

    private fun setupStick(pad: Pad, x: Float, y: Float) {
        val d = when {
            y < -0.6f -> FocusDirection.Up
            y > 0.6f -> FocusDirection.Down
            x < -0.6f -> FocusDirection.Left
            x > 0.6f -> FocusDirection.Right
            else -> null
        }
        if (d != null && d != pad.setupDirection) {
            PadInput.active.value = true
            moveFocus(d)
        }
        pad.setupDirection = d
    }

    fun axes(id: Int, vararg v: Float) {
        if (BindingCapture.axes(id, v)) return LinuxUi.inputArrived()
        val p = pads.getOrPut(id, ::Pad)
        if (inSetup) {
            setupStick(p, if (v[6] != 0f) v[6] else v[0], if (v[7] != 0f) v[7] else v[1])
            return LinuxUi.inputArrived()
        }
        p.setupDirection = null
        p.axes = v
        MainActivityRuntime.instance?.dispatchGenericMotionEvent(motion(id, p))
        LinuxUi.inputArrived()
    }

    fun key(id: Int, source: Int, button: Int, scan: Int, isDown: Boolean, repeat: Int) {
        val activity = MainActivityRuntime.instance ?: return
        if (source and InputDevice.SOURCE_GAMEPAD == InputDevice.SOURCE_GAMEPAD &&
            BindingCapture.button(id, scan, isDown, repeat)) return LinuxUi.inputArrived()
        if (source == InputDevice.SOURCE_KEYBOARD && (BindingCapture.keyboard(scan, isDown, repeat) || button == 0))
            return LinuxUi.inputArrived()
        // Android's modal handler consumes Escape without dismissing. Send Back on press
        // and keep the release away from the page uncovered by the dismissal.
        if (source == InputDevice.SOURCE_KEYBOARD && button == KeyEvent.KEYCODE_ESCAPE) {
            if (id in modalEscapes) {
                if (!isDown) modalEscapes.remove(id)
                return LinuxUi.inputArrived()
            }
            if (isDown && repeat == 0 && com.armsx2.ui.common.PadModals.visible &&
                !com.armsx2.ui.home.LibraryKeyboard.visible.value) {
                modalEscapes += id
                activity.dispatchKeyEvent(KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_BACK))
                return LinuxUi.inputArrived()
            }
        }
        val code = if (source and InputDevice.SOURCE_GAMEPAD == InputDevice.SOURCE_GAMEPAD) menuButton(id, button, isDown) else button
        // The app's on-screen keyboard expects a controller: there Enter types the selected key, and Backspace does nothing.
        if (com.armsx2.ui.home.LibraryKeyboard.visible.value && source and InputDevice.SOURCE_GAMEPAD != InputDevice.SOURCE_GAMEPAD &&
            (code == KeyEvent.KEYCODE_DEL || code == KeyEvent.KEYCODE_ENTER || code == KeyEvent.KEYCODE_NUMPAD_ENTER)) {
            if (isDown) com.armsx2.ui.home.LibraryKeyboard.pressKey(if (code == KeyEvent.KEYCODE_DEL) com.armsx2.ui.home.LibraryKeyboard.BACKSPACE else com.armsx2.ui.home.LibraryKeyboard.DONE)
            return LinuxUi.inputArrived()
        }
        if (inSetup && setupKey(KeyEvent(0, 0, if (isDown) KeyEvent.ACTION_DOWN else KeyEvent.ACTION_UP, code, repeat, 0, id, scan, 0, source))) return LinuxUi.inputArrived()
        // The app repeats a held direction only when it comes as an axis, as handhelds send it on Android.
        if (source and InputDevice.SOURCE_GAMEPAD == InputDevice.SOURCE_GAMEPAD && code in KeyEvent.KEYCODE_DPAD_UP..KeyEvent.KEYCODE_DPAD_RIGHT) {
            if (repeat > 0) return
            val p = pads.getOrPut(id, ::Pad)
            if (isDown) p.held += code else p.held -= code
            fun axis(minus: Int, plus: Int) = (if (plus in p.held) 1f else 0f) - (if (minus in p.held) 1f else 0f)
            p.hatX = axis(KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT)
            p.hatY = axis(KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN)
            activity.dispatchGenericMotionEvent(motion(id, p))
        } else {
            val now = android.os.SystemClock.uptimeMillis()
            val since = if (isDown) down.getOrPut(id to code) { now } else down.remove(id to code) ?: now
            val event = KeyEvent(since, now, if (isDown) KeyEvent.ACTION_DOWN else KeyEvent.ACTION_UP, code, repeat, 0, id, scan, 0, source)
            // Android turns a Back nobody used into a back press.
            if (!activity.dispatchKeyEvent(event) && !isDown && (code == KeyEvent.KEYCODE_BACK || code == KeyEvent.KEYCODE_ESCAPE)) activity.onBackPressedDispatcher.onBackPressed()
        }
        LinuxUi.inputArrived()
    }

    /** A key the app's own code left alone goes to the element with the focus. */
    fun toPage(e: KeyEvent): Boolean {
        val key = KEYS[e.keyCode] ?: return false
        if (e.keyCode == KeyEvent.KEYCODE_DEL && e.action == KeyEvent.ACTION_DOWN) field?.let { delete(it); return true }
        return LinuxUi.scene.sendKeyEvent(androidx.compose.ui.input.key.KeyEvent(key, if (e.action == KeyEvent.ACTION_DOWN) KeyEventType.KeyDown else KeyEventType.KeyUp, nativeEvent = e))
    }

    private val KEYS = mapOf(
        KeyEvent.KEYCODE_DPAD_UP to Key.DirectionUp, KeyEvent.KEYCODE_DPAD_DOWN to Key.DirectionDown,
        KeyEvent.KEYCODE_DPAD_LEFT to Key.DirectionLeft, KeyEvent.KEYCODE_DPAD_RIGHT to Key.DirectionRight,
        KeyEvent.KEYCODE_DPAD_CENTER to Key.Enter, KeyEvent.KEYCODE_ENTER to Key.Enter, KeyEvent.KEYCODE_NUMPAD_ENTER to Key.NumPadEnter,
        KeyEvent.KEYCODE_TAB to Key.Tab, KeyEvent.KEYCODE_ESCAPE to Key.Escape, KeyEvent.KEYCODE_DEL to Key.Backspace, KeyEvent.KEYCODE_FORWARD_DEL to Key.Delete,
        KeyEvent.KEYCODE_MOVE_HOME to Key.MoveHome, KeyEvent.KEYCODE_MOVE_END to Key.MoveEnd, KeyEvent.KEYCODE_PAGE_UP to Key.PageUp, KeyEvent.KEYCODE_PAGE_DOWN to Key.PageDown,
    )

    // ---- Touch and mouse ----

    private val touches = LinkedHashMap<Int, Offset>()

    fun pointer(action: Int, id: Int, x: Float, y: Float, touch: Boolean, buttons: Int, scrollY: Float) {
        if (!touch && BindingCapture.pointer(action, id, x, y, scrollY)) return LinuxUi.inputArrived()
        val at = Offset(x, y)
        val type = if (touch) PointerType.Touch else PointerType.Mouse
        val pressed = action == 0 || action == 1 && (touch || buttons != 0)
        if (action == 4) { touches.clear(); LinuxUi.scene.cancelPointerInput(); return }
        if (touch) touches[id] = at
        val all = if (touch) touches.map { (i, p) -> ComposeScenePointer(PointerId(i.toLong()), p, i != id || pressed, type) }
            else listOf(ComposeScenePointer(PointerId(0), at, pressed, type))
        val kind = when (action) { 0 -> PointerEventType.Press; 2 -> PointerEventType.Release; 3 -> PointerEventType.Scroll; else -> PointerEventType.Move }
        if (action == 0) com.armsx2.ui.common.PadInput.onTouch(MotionEvent.obtain(0, android.os.SystemClock.uptimeMillis(), MotionEvent.ACTION_DOWN, x, y, 0))
        LinuxUi.scene.sendPointerEvent(kind, all, androidx.compose.ui.input.pointer.PointerButtons(isPrimaryPressed = pressed && !touch), scrollDelta = if (!touch && id == 1) Offset(-scrollY, 0f) else Offset(0f, -scrollY))
        if (action == 2) touches.remove(id)
        LinuxUi.inputArrived()
    }

    // ---- Text ----

    /** The text field being edited, while there is one. */
    private var field: PlatformTextInputMethodRequest? = null

    /** A field took the focus: the app's on-screen keyboard, which a controller can work, types into it. */
    suspend fun edit(request: PlatformTextInputMethodRequest): Nothing {
        field = request
        val start = request.value()
        com.armsx2.ui.home.LibraryKeyboard.open(
            initial = start.text,
            onChange = { replace(request, it) },
            placeholder = "",
            punctuation = true,
            password = request.imeOptions.keyboardType.let { it == androidx.compose.ui.text.input.KeyboardType.Password || it == androidx.compose.ui.text.input.KeyboardType.NumberPassword },
            onDone = { request.onImeAction?.invoke(request.imeOptions.imeAction) },
        )
        try {
            kotlinx.coroutines.awaitCancellation()
        } finally {
            if (field === request) {
                field = null
                com.armsx2.ui.home.LibraryKeyboard.close()
            }
        }
    }

    private fun replace(r: PlatformTextInputMethodRequest, text: String) = r.onEditCommand(listOf(SetSelectionCommand(0, r.value().text.length), CommitTextCommand(text, 1)))

    private fun delete(r: PlatformTextInputMethodRequest) {
        if (r.value().selection.collapsed) r.onEditCommand(listOf(DeleteSurroundingTextCommand(1, 0))) else r.onEditCommand(listOf(CommitTextCommand("", 1)))
        com.armsx2.ui.home.LibraryKeyboard.text.value = r.value().text
    }

    /** Typed on a real keyboard. */
    fun text(s: String) {
        if (BindingCapture.active) return
        val r = field
        if (r != null) {
            r.onEditCommand(listOf(CommitTextCommand(s, 1)))
            com.armsx2.ui.home.LibraryKeyboard.text.value = r.value().text
        } else if (com.armsx2.ui.home.LibraryKeyboard.visible.value) {
            s.forEach { com.armsx2.ui.home.LibraryKeyboard.pressKey(if (it == ' ') com.armsx2.ui.home.LibraryKeyboard.SPACE else it.toString()) }
        }
        LinuxUi.inputArrived()
    }
}
