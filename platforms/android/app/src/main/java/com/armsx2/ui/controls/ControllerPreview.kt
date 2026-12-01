package com.armsx2.ui.controls

import android.view.KeyEvent
import android.view.MotionEvent
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.drawText
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.armsx2.i18n.str
import com.armsx2.input.ControllerPreviewState
import com.armsx2.input.PadRouter
import com.armsx2.ui.common.GlassPanel
import com.armsx2.ui.common.SettingSwitchRow

@Composable
fun ControllerPreviewPanel(modifier: Modifier = Modifier) {
    DisposableEffect(Unit) {
        ControllerPreviewState.active.value = true
        ControllerPreviewState.captureInput.value = true
        ControllerPreviewState.reset()
        PadRouter.connectedPads().firstOrNull()?.let { ControllerPreviewState.selectDevice(it.deviceId) }
        onDispose {
            ControllerPreviewState.active.value = false
            ControllerPreviewState.reset()
        }
    }

    GlassPanel(modifier, contentPadding = 14.dp) {
        Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
            val name = ControllerPreviewState.deviceName.value
            if (name == null) {
                Text(str("pad.preview.noController"), style = MaterialTheme.typography.titleMedium)
                Text(str("pad.preview.connectHint"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            } else {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f)) {
                        Text(name, style = MaterialTheme.typography.titleMedium, maxLines = 1)
                        Text("VID 0x%04X  PID 0x%04X".format(ControllerPreviewState.vendorId.intValue, ControllerPreviewState.productId.intValue), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                    Text(str("pad.preview.live"), style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.primary)
                }
                NumberedButtons()
                DPad()
                AxisBars()
                Text(str("pad.preview.hint"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                SettingSwitchRow(str("pad.preview.capture.label"), str("pad.preview.capture.description"), ControllerPreviewState.captureInput.value, { ControllerPreviewState.captureInput.value = it })
            }
        }
    }
}

// Standard gamepad button keycodes mapped to button numbers 1..16.
private val buttonKeycodes = listOf(
    KeyEvent.KEYCODE_BUTTON_A,
    KeyEvent.KEYCODE_BUTTON_B,
    KeyEvent.KEYCODE_BUTTON_X,
    KeyEvent.KEYCODE_BUTTON_Y,
    KeyEvent.KEYCODE_BUTTON_L1,
    KeyEvent.KEYCODE_BUTTON_R1,
    KeyEvent.KEYCODE_BUTTON_L2,
    KeyEvent.KEYCODE_BUTTON_R2,
    KeyEvent.KEYCODE_BUTTON_THUMBL,
    KeyEvent.KEYCODE_BUTTON_THUMBR,
    KeyEvent.KEYCODE_BUTTON_START,
    KeyEvent.KEYCODE_BUTTON_SELECT,
    KeyEvent.KEYCODE_BUTTON_MODE,
    KeyEvent.KEYCODE_BUTTON_1,
    KeyEvent.KEYCODE_BUTTON_2,
    KeyEvent.KEYCODE_BUTTON_3,
)

@Composable
private fun NumberedButtons() {
    val buttons = ControllerPreviewState.buttons
    val activeColor = MaterialTheme.colorScheme.primary
    val idleColor = MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.4f)
    val textColor = MaterialTheme.colorScheme.onSurfaceVariant
    val measurer = rememberTextMeasurer()
    val style = remember(textColor) { TextStyle(fontSize = 11.sp, fontWeight = FontWeight.Bold, color = textColor) }
    val labels = remember(measurer, style) {
        (1..buttonKeycodes.size).associate { i -> i to measurer.measure(AnnotatedString(i.toString()), style) }
    }
    Canvas(Modifier.fillMaxWidth().height(48.dp)) {
        val n = buttonKeycodes.size
        val gap = 6.dp.toPx()
        val btnSize = ((size.width - gap * (n - 1)) / n).coerceAtMost(size.height * 0.75f)
        val totalW = btnSize * n + gap * (n - 1)
        var x = (size.width - totalW) / 2f
        val cy = size.height / 2f
        buttonKeycodes.forEachIndexed { idx, kc ->
            val pressed = buttons[kc] == true
            val color = if (pressed) activeColor else idleColor
            drawCircle(color, btnSize / 2f, Offset(x + btnSize / 2f, cy))
            drawCircle(Color.Transparent, btnSize / 2f, Offset(x + btnSize / 2f, cy), style = Stroke(1.5f))
            val layout = labels[idx + 1]!!
            drawText(layout, topLeft = Offset(x + btnSize / 2f - layout.size.width / 2f, cy - layout.size.height / 2f))
            x += btnSize + gap
        }
    }
}

@Composable
private fun DPad() {
    val buttons = ControllerPreviewState.buttons
    val hatX = ControllerPreviewState.hatX.intValue
    val hatY = ControllerPreviewState.hatY.intValue
    val up = hatY < 0 || buttons[KeyEvent.KEYCODE_DPAD_UP] == true
    val down = hatY > 0 || buttons[KeyEvent.KEYCODE_DPAD_DOWN] == true
    val left = hatX < 0 || buttons[KeyEvent.KEYCODE_DPAD_LEFT] == true
    val right = hatX > 0 || buttons[KeyEvent.KEYCODE_DPAD_RIGHT] == true
    val active = MaterialTheme.colorScheme.primary
    val idle = MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.4f)
    Canvas(Modifier.fillMaxWidth().height(60.dp)) {
        val cx = size.width / 2f
        val cy = size.height / 2f
        val arm = 22.dp.toPx()
        val t = 14.dp.toPx()
        val corner = CornerRadius(4.dp.toPx(), 4.dp.toPx())
        // Up
        drawRoundRect(if (up) active else idle, Offset(cx - t / 2f, cy - arm), Size(t, arm), corner)
        // Down
        drawRoundRect(if (down) active else idle, Offset(cx - t / 2f, cy), Size(t, arm), corner)
        // Left
        drawRoundRect(if (left) active else idle, Offset(cx - arm, cy - t / 2f), Size(arm, t), corner)
        // Right
        drawRoundRect(if (right) active else idle, Offset(cx, cy - t / 2f), Size(arm, t), corner)
        // Center
        drawRect(if (up || down || left || right) active else idle, Offset(cx - t / 2f, cy - t / 2f), Size(t, t))
    }
}

@Composable
private fun AxisBars() {
    val axes = ControllerPreviewState.presentAxes.value
    if (axes.isEmpty()) return
    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Text(str("pad.preview.rawAxes"), style = MaterialTheme.typography.labelLarge)
        axes.forEach { axis ->
            val value = ControllerPreviewState.rawAxes[axis] ?: 0f
            val name = axisName(axis)
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(name, style = MaterialTheme.typography.bodySmall, modifier = Modifier.width(48.dp))
                AxisBar(value, Modifier.weight(1f))
                Text("%.2f".format(value), style = MaterialTheme.typography.bodySmall, modifier = Modifier.width(40.dp))
            }
        }
    }
}

@Composable
private fun AxisBar(value: Float, modifier: Modifier = Modifier) {
    val active = MaterialTheme.colorScheme.primary
    val track = MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.2f)
    Canvas(modifier.height(12.dp)) {
        val cy = size.height / 2f
        // Track
        drawRoundRect(track, Offset(0f, 2.dp.toPx()), Size(size.width, size.height - 4.dp.toPx()), CornerRadius(2.dp.toPx(), 2.dp.toPx()))
        // Center line
        drawLine(track.copy(alpha = 0.6f), Offset(size.width / 2f, 0f), Offset(size.width / 2f, size.height), strokeWidth = 1f)
        // Bar from center
        val v = value.coerceIn(-1f, 1f)
        val barW = (size.width / 2f) * kotlin.math.abs(v)
        val x = if (v >= 0f) size.width / 2f else size.width / 2f - barW
        if (barW > 0f) {
            drawRoundRect(active.copy(alpha = 0.7f), Offset(x, 2.dp.toPx()), Size(barW, size.height - 4.dp.toPx()), CornerRadius(2.dp.toPx(), 2.dp.toPx()))
        }
        // Knob
        val knobX = size.width / 2f + (size.width / 2f) * v
        drawCircle(active, 4.dp.toPx(), Offset(knobX, cy))
    }
}

private fun axisName(axis: Int): String =
    runCatching { MotionEvent.axisToString(axis).removePrefix("AXIS_") }.getOrDefault("AXIS_$axis")
