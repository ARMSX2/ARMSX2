package com.armsx2.ui.controls

import android.view.KeyEvent
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.BoxWithConstraintsScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.size
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.rotate
import androidx.compose.ui.draw.scale
import androidx.compose.ui.graphics.BlendMode
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.painter.Painter
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.armsx2.R
import com.armsx2.i18n.str
import com.armsx2.input.AxisMapping
import com.armsx2.input.AxisResolver
import com.armsx2.input.ControllerPreviewState
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import com.armsx2.ui.common.ArmsBackdrop
import com.armsx2.ui.common.ArmsTopBar
import com.armsx2.ui.common.GlassPanel
import com.armsx2.ui.common.RoundAction
import com.armsx2.ui.touch.TouchButtonId
import com.armsx2.ui.touch.drawableFor
import com.armsx2.ui.touch.hasPressedSprite
import com.armsx2.ui.touch.skinKeyFor
import com.armsx2.ui.touch.skinPainter

/**
 * Controller Preview, a screen of its own (Settings > Controls): the pad drawn with the on-screen
 * controls' own art (the skin in use, else the built-in sprites), each button lit as a game gets it
 * through Player 1's mapping, pressed as the on-screen controls show a press, the sticks' thumbs where
 * the sticks are, and the readings under it. The screen has the pad the whole time: holding B (Circle)
 * for two seconds leaves it, as the line under its title says, and Back always does.
 *
 * Contributed by JMaio (PR #1099); drawn with ARMSX2's own pad art.
 */
@Composable
fun ControllerPreviewScreen(onBack: () -> Unit) {
    DisposableEffect(Unit) {
        ControllerPreviewState.open()
        ControllerPreviewState.onHeld = onBack
        onDispose { ControllerPreviewState.close() }
    }
    ArmsBackdrop {
        Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(bottom = 16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            ArmsTopBar(
                title = str("pad.preview.title"),
                subtitle = str("pad.preview.holdB"),
                leading = { RoundAction("←", str("action.back"), onBack) },
            )
            ControllerPreviewPanel(Modifier.fillMaxWidth().padding(horizontal = 8.dp))
        }
    }
}

@Composable
private fun ControllerPreviewPanel(modifier: Modifier = Modifier) {
    GlassPanel(modifier, contentPadding = 14.dp) {
        Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
            val name = ControllerPreviewState.deviceName.value
            Text(name ?: str("pad.preview.noController"), style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
            if (name == null) {
                Text(str("pad.preview.connectHint"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            // Side by side where the screen is wide (a landscape handheld): the picture at full width
            // ran past the bottom of the screen and the readings under it with it.
            BoxWithConstraints(Modifier.fillMaxWidth()) {
                if (maxWidth >= 600.dp) {
                    androidx.compose.foundation.layout.Row(
                        horizontalArrangement = Arrangement.spacedBy(20.dp),
                        verticalAlignment = androidx.compose.ui.Alignment.CenterVertically,
                    ) {
                        PadPicture(Modifier.weight(0.62f).aspectRatio(2f))
                        Box(Modifier.weight(0.38f)) { PadReadings() }
                    }
                } else {
                    Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                        PadPicture(Modifier.fillMaxWidth().aspectRatio(2f))
                        PadReadings()
                    }
                }
            }
            AxisMappingReadings()
        }
    }
}

/** The axis each stick and trigger reads on this pad: the user's pick, or Auto and what it resolves to. */
@Composable
private fun AxisMappingReadings() {
    val pad = AxisMapping.device(ControllerPreviewState.deviceId.intValue)
    val picks = AxisMapping.overridesForDevice(ControllerPreviewState.deviceId.intValue)
    val r = AxisResolver.resolve(pad, picks)
    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Text(str("pad.section.axes"), style = MaterialTheme.typography.titleSmall)
        Reading(str("pad.axes.leftStickX"), AxisMapping.display(picks.leftX, r.leftX))
        Reading(str("pad.axes.leftStickY"), AxisMapping.display(picks.leftY, r.leftY))
        Reading(str("pad.axes.rightStickX"), AxisMapping.display(picks.rightX, r.rightX))
        Reading(str("pad.axes.rightStickY"), AxisMapping.display(picks.rightY, r.rightY))
        Reading(str("pad.axes.leftTrigger"), AxisMapping.display(picks.leftTrigger, r.leftTrigger))
        Reading(str("pad.axes.rightTrigger"), AxisMapping.display(picks.rightTrigger, r.rightTrigger))
        val conflicts = AxisResolver.duplicates(r)
        if (conflicts.isNotEmpty()) {
            val labels = mapOf(
                AxisResolver.Slot.LeftX to str("pad.axes.leftStickX"),
                AxisResolver.Slot.LeftY to str("pad.axes.leftStickY"),
                AxisResolver.Slot.RightX to str("pad.axes.rightStickX"),
                AxisResolver.Slot.RightY to str("pad.axes.rightStickY"),
                AxisResolver.Slot.LeftTrigger to str("pad.axes.leftTrigger"),
                AxisResolver.Slot.RightTrigger to str("pad.axes.rightTrigger"),
            )
            val text = conflicts.joinToString("; ") { (axis, slots) ->
                "${AxisMapping.axisName(axis)}: ${slots.joinToString(", ") { labels.getValue(it) }}"
            }
            Text(
                String.format(str("pad.axes.conflict"), text),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.error,
            )
        }
    }
}

/** The readings under the picture: the PS2 buttons pressed (named as Controls names them), both sticks, the analog triggers. */
@Composable
private fun PadReadings() {
    val s = ControllerPreviewState
    val pressed = s.pressedTargets()
    val names = com.armsx2.input.ControllerMappings.actions.filter { it.targetKeyCode in pressed }.joinToString(", ") { it.label }
    fun stick(x: Float, y: Float) = String.format(java.util.Locale.US, "X %+.2f   Y %+.2f", x, y)
    fun trigger(v: Float) = if (v < 0f) "-" else String.format(java.util.Locale.US, "%.2f", v)
    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Reading(str("pad.preview.pressed"), names.ifEmpty { str("pad.gesture.none") })
        Reading(str("pad.leftStick.label"), stick(s.leftX.floatValue, s.leftY.floatValue))
        Reading(str("pad.rightStick.label"), stick(s.rightX.floatValue, s.rightY.floatValue))
        Reading("L2 / R2", "${trigger(s.leftTrigger.floatValue)} / ${trigger(s.rightTrigger.floatValue)}")
    }
}

@Composable
private fun Reading(label: String, value: String) {
    androidx.compose.foundation.layout.Row(Modifier.fillMaxWidth()) {
        Text(label, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.weight(0.4f))
        Text(value, style = MaterialTheme.typography.bodyMedium, modifier = Modifier.weight(0.6f))
    }
}

/** A button at rest, a little faded, so the ones pressed stand out at full strength. */
private const val IDLE_ALPHA = 0.5f

/** How far the d-pad's arms and the face buttons stand from their cluster's middle, in widths of the picture. */
private const val CLUSTER = 0.07f

@Composable
private fun PadPicture(modifier: Modifier) {
    val pressed = ControllerPreviewState.pressedTargets()
    fun on(keyCode: Int) = keyCode in pressed
    BoxWithConstraints(modifier) {
        // Shoulders, over each side's cluster.
        At(0.17f, 0.10f, 0.12f) { ButtonSprite(TouchButtonId.L2, on(KeyEvent.KEYCODE_BUTTON_L2), it) }
        At(0.17f, 0.25f, 0.12f) { ButtonSprite(TouchButtonId.L1, on(KeyEvent.KEYCODE_BUTTON_L1), it) }
        At(0.83f, 0.10f, 0.12f) { ButtonSprite(TouchButtonId.R2, on(KeyEvent.KEYCODE_BUTTON_R2), it) }
        At(0.83f, 0.25f, 0.12f) { ButtonSprite(TouchButtonId.R1, on(KeyEvent.KEYCODE_BUTTON_R1), it) }
        // The d-pad, from the on-screen d-pad's own arms (down is up turned over, as it draws it).
        val dy = CLUSTER * 2f
        DpadArm("up", on(KeyEvent.KEYCODE_DPAD_UP), R.drawable.pad_dpad_up, R.drawable.pad_dpad_up_pressed, 0.17f, 0.58f - dy, flip = false)
        DpadArm("down", on(KeyEvent.KEYCODE_DPAD_DOWN), R.drawable.pad_dpad_up, R.drawable.pad_dpad_up_pressed, 0.17f, 0.58f + dy, flip = true)
        DpadArm("left", on(KeyEvent.KEYCODE_DPAD_LEFT), R.drawable.pad_dpad_left, R.drawable.pad_dpad_left_pressed, 0.17f - CLUSTER, 0.58f, flip = false)
        DpadArm("right", on(KeyEvent.KEYCODE_DPAD_RIGHT), R.drawable.pad_dpad_right, R.drawable.pad_dpad_right_pressed, 0.17f + CLUSTER, 0.58f, flip = false)
        // The face buttons.
        At(0.83f, 0.58f - dy, 0.08f) { ButtonSprite(TouchButtonId.TRIANGLE, on(KeyEvent.KEYCODE_BUTTON_Y), it) }
        At(0.83f, 0.58f + dy, 0.08f) { ButtonSprite(TouchButtonId.CROSS, on(KeyEvent.KEYCODE_BUTTON_A), it) }
        At(0.83f - CLUSTER, 0.58f, 0.08f) { ButtonSprite(TouchButtonId.SQUARE, on(KeyEvent.KEYCODE_BUTTON_X), it) }
        At(0.83f + CLUSTER, 0.58f, 0.08f) { ButtonSprite(TouchButtonId.CIRCLE, on(KeyEvent.KEYCODE_BUTTON_B), it) }
        // Select and Start between them.
        At(0.42f, 0.42f, 0.08f) { ButtonSprite(TouchButtonId.SELECT, on(KeyEvent.KEYCODE_BUTTON_SELECT), it) }
        At(0.58f, 0.42f, 0.08f) { ButtonSprite(TouchButtonId.START, on(KeyEvent.KEYCODE_BUTTON_START), it) }
        // The sticks, their thumbs where the sticks stand; a click (L3, R3) presses the thumb in.
        Stick("left", 0.36f, 0.78f, ControllerPreviewState.leftX.floatValue, ControllerPreviewState.leftY.floatValue, on(KeyEvent.KEYCODE_BUTTON_THUMBL))
        Stick("right", 0.64f, 0.78f, ControllerPreviewState.rightX.floatValue, ControllerPreviewState.rightY.floatValue, on(KeyEvent.KEYCODE_BUTTON_THUMBR))
    }
}

/** [content] in a square [size] widths of the picture across, its middle at ([cx], [cy]) of the picture's width and height. */
@Composable
private fun BoxWithConstraintsScope.At(cx: Float, cy: Float, size: Float, content: @Composable (Modifier) -> Unit) {
    val s: Dp = maxWidth * size
    Box(Modifier.offset(x = maxWidth * cx - s / 2, y = maxHeight * cy - s / 2).size(s)) {
        content(Modifier.size(s))
    }
}

/** A pad image, pressed as the on-screen controls press theirs: smaller, and darker where it has no pressed art. */
@Composable
private fun PadImage(painter: Painter, lit: Boolean, darken: Boolean, shrink: Float, modifier: Modifier) {
    Image(
        painter = painter,
        contentDescription = null,
        contentScale = ContentScale.Fit,
        alpha = if (lit) 1f else IDLE_ALPHA,
        colorFilter = if (lit && darken) ColorFilter.tint(Color(0xFFB0B0B0), BlendMode.Modulate) else null,
        modifier = modifier.scale(if (lit) shrink else 1f),
    )
}

@Composable
private fun ButtonSprite(id: TouchButtonId, pressed: Boolean, modifier: Modifier) {
    val art = hasPressedSprite(id)
    PadImage(
        painter = skinPainter(skinKeyFor(id)) ?: painterResource(drawableFor(id, pressed)),
        lit = pressed,
        darken = !art,
        shrink = if (art) 0.92f else 0.85f,
        modifier = modifier,
    )
}

@Composable
private fun BoxWithConstraintsScope.DpadArm(skinKey: String, pressed: Boolean, rest: Int, down: Int, cx: Float, cy: Float, flip: Boolean) {
    At(cx, cy, 0.08f) { m ->
        val skin = skinPainter(skinKey)
        PadImage(
            painter = skin ?: painterResource(if (pressed) down else rest),
            lit = pressed,
            darken = false,
            shrink = 0.92f,
            modifier = m.rotate(if (flip && skin == null) 180f else 0f),
        )
    }
}

@Composable
private fun BoxWithConstraintsScope.Stick(side: String, cx: Float, cy: Float, x: Float, y: Float, clicked: Boolean) {
    val base = 0.17f
    val thumb = base * 0.62f
    At(cx, cy, base) { m ->
        Image(
            painter = skinPainter("analog_base_$side") ?: skinPainter("analog_base") ?: painterResource(R.drawable.pad_stick_base),
            contentDescription = null,
            contentScale = ContentScale.Fit,
            alpha = IDLE_ALPHA,
            modifier = m,
        )
    }
    // The thumb travels to the base's rim at full tilt.
    val reach = (base - thumb) / 2f
    val moved = x * x + y * y > 0.01f
    At(cx + reach * x.coerceIn(-1f, 1f), cy + reach * 2f * y.coerceIn(-1f, 1f), thumb) { m ->
        PadImage(
            painter = skinPainter("analog_stick_$side") ?: skinPainter("analog_stick") ?: painterResource(R.drawable.pad_thumb),
            lit = clicked || moved,
            darken = clicked,
            shrink = if (clicked) 0.85f else 1f,
            modifier = m,
        )
    }
}
