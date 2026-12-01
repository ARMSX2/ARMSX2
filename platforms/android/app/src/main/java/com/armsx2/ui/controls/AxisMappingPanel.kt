package com.armsx2.ui.controls

import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.armsx2.i18n.str
import com.armsx2.input.AxisMapping
import com.armsx2.input.AxisResolver
import com.armsx2.ui.settings.controllerFocusable

/**
 * Axis mapping: pick which physical MotionEvent axis feeds each stick and trigger.
 * "Auto" keeps the auto-detected default. Held in one Compose state so a tap repaints
 * immediately (the prefs behind it aren't observable) and so picking an axis can hand any
 * other control holding it back to Auto.
 */
@Composable
fun AxisMappingPanel(modifier: Modifier = Modifier) {
    var o by remember { mutableStateOf(AxisMapping.overrides()) }

    fun pick(slot: AxisResolver.Slot, axis: Int) {
        o = AxisResolver.applyPick(o, slot, axis)
        AxisMapping.set(o)
    }

    Column(modifier, verticalArrangement = Arrangement.spacedBy(12.dp)) {
        // The two triggers must sit on different axes or they read the same value. If an old pick
        // left both on one axis (e.g. both on RZ), let Auto separate them — it resolves to the pad's
        // own left/right trigger axes.
        LaunchedEffect(Unit) {
            if (o.leftTrigger != 0 && o.leftTrigger == o.rightTrigger) {
                o = o.with(AxisResolver.Slot.LeftTrigger, 0)
                AxisMapping.set(o)
            }
        }

        Text(
            str("pad.axes.description"),
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        AxisSelector(str("pad.axes.leftStickX"), o.leftX) { pick(AxisResolver.Slot.LeftX, it) }
        AxisSelector(str("pad.axes.leftStickY"), o.leftY) { pick(AxisResolver.Slot.LeftY, it) }
        AxisSelector(str("pad.axes.rightStickX"), o.rightX) { pick(AxisResolver.Slot.RightX, it) }
        AxisSelector(str("pad.axes.rightStickY"), o.rightY) { pick(AxisResolver.Slot.RightY, it) }
        AxisSelector(str("pad.axes.leftTrigger"), o.leftTrigger) { pick(AxisResolver.Slot.LeftTrigger, it) }
        AxisSelector(str("pad.axes.rightTrigger"), o.rightTrigger) { pick(AxisResolver.Slot.RightTrigger, it) }

        // One obvious way back to Auto for every control, local to this section.
        Row(modifier = Modifier.fillMaxWidth()) {
            ChoiceRow(
                str("pad.axes.resetAll"),
                false,
                {
                    o = AxisResolver.Overrides()
                    AxisMapping.resetAll()
                },
                Modifier.controllerFocusable("axes.resetAll", RoundedCornerShape(12.dp), onConfirm = {
                    o = AxisResolver.Overrides()
                    AxisMapping.resetAll()
                }),
            )
        }
    }
}

@Composable
private fun AxisSelector(label: String, current: Int, setter: (Int) -> Unit) {
    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Text(label, style = MaterialTheme.typography.labelLarge)
        Row(
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            modifier = Modifier.horizontalScroll(rememberScrollState()),
        ) {
            ChoiceRow(
                str("pad.axes.auto"),
                current == 0,
                { setter(0) },
                Modifier.controllerFocusable("axes.$label.auto", RoundedCornerShape(12.dp), onConfirm = { setter(0) }),
            )
            AxisMapping.AVAILABLE_AXES.forEach { (axis, name) ->
                ChoiceRow(
                    name,
                    current == axis,
                    { setter(axis) },
                    Modifier.controllerFocusable("axes.$label.$name", RoundedCornerShape(12.dp), onConfirm = { setter(axis) }),
                )
            }
        }
    }
}
