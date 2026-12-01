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
import com.armsx2.input.ControllerPreviewState
import com.armsx2.ui.common.GlassPanel
import com.armsx2.ui.common.SettingSwitchRow
import com.armsx2.ui.touch.TouchButtonId
import com.armsx2.ui.touch.drawableFor
import com.armsx2.ui.touch.hasPressedSprite
import com.armsx2.ui.touch.skinKeyFor
import com.armsx2.ui.touch.skinPainter

/**
 * The Controls screen's Preview: the pad drawn with the on-screen controls' own art (the skin in use,
 * else the built-in sprites), each button lit as a game gets it through Player 1's mapping, pressed as
 * the on-screen controls show a press, and the sticks' thumbs where the sticks are.
 *
 * Contributed by JMaio (PR #1099); drawn with ARMSX2's own pad art.
 */
@Composable
fun ControllerPreviewPanel(modifier: Modifier = Modifier) {
    DisposableEffect(Unit) {
        ControllerPreviewState.open()
        onDispose { ControllerPreviewState.close() }
    }
    GlassPanel(modifier, contentPadding = 14.dp) {
        Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
            val name = ControllerPreviewState.deviceName.value
            Text(name ?: str("pad.preview.noController"), style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
            if (name == null) {
                Text(str("pad.preview.connectHint"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            PadPicture(Modifier.fillMaxWidth().aspectRatio(2f))
            val capture = ControllerPreviewState.captureInput.value
            SettingSwitchRow(str("pad.preview.capture.label"), str("pad.preview.capture.description"), capture, { ControllerPreviewState.captureInput.value = it })
            if (capture) {
                Text(str("pad.preview.holdB"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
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
