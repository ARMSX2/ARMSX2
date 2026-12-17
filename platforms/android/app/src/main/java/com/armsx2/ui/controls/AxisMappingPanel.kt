// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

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
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.armsx2.i18n.str
import com.armsx2.input.AxisMapping
import com.armsx2.input.AxisResolver
import com.armsx2.input.PadRouter
import com.armsx2.ui.settings.controllerFocusable

/**
 * Axis mapping: pick which physical MotionEvent axis feeds each stick and trigger of one of [pads].
 * "Auto" keeps the auto-detected default. Held in one Compose state so a tap repaints
 * immediately (the prefs behind it aren't observable) and so picking an axis can hand any
 * other control holding it back to Auto.
 */
@Composable
fun AxisMappingPanel(pads: List<PadRouter.Pad>, modifier: Modifier = Modifier) {
    var chosen by remember { mutableStateOf<String?>(null) }
    val pad = pads.firstOrNull { it.descriptor == chosen } ?: pads.firstOrNull()
    if (pad == null) {
        Text(
            str("pad.axes.noPad"),
            modifier,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        return
    }
    var o by remember(pad.descriptor) { mutableStateOf(AxisMapping.overrides(pad.descriptor)) }

    fun save(picks: AxisResolver.Overrides) {
        o = picks
        AxisMapping.set(pad.descriptor, picks)
    }
    fun pick(slot: AxisResolver.Slot, axis: Int) = save(AxisResolver.applyPick(o, slot, axis))

    Column(modifier, verticalArrangement = Arrangement.spacedBy(12.dp)) {
        // Whose axes these are, and the way to another pad's. Player 1 / 2 has no part in it.
        Row(
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            modifier = Modifier.horizontalScroll(rememberScrollState()),
        ) {
            pads.forEach { p ->
                val choose = { chosen = p.descriptor }
                ChoiceRow(
                    p.name,
                    p.descriptor == pad.descriptor,
                    choose,
                    Modifier.controllerFocusable("axes.pad.${p.descriptor}", RoundedCornerShape(12.dp), onConfirm = choose),
                )
            }
        }
        AxisSelector(str("pad.axes.leftStickX"), o.leftX) { pick(AxisResolver.Slot.LeftX, it) }
        AxisSelector(str("pad.axes.leftStickY"), o.leftY) { pick(AxisResolver.Slot.LeftY, it) }
        AxisSelector(str("pad.axes.rightStickX"), o.rightX) { pick(AxisResolver.Slot.RightX, it) }
        AxisSelector(str("pad.axes.rightStickY"), o.rightY) { pick(AxisResolver.Slot.RightY, it) }
        AxisSelector(str("pad.axes.leftTrigger"), o.leftTrigger) { pick(AxisResolver.Slot.LeftTrigger, it) }
        AxisSelector(str("pad.axes.rightTrigger"), o.rightTrigger) { pick(AxisResolver.Slot.RightTrigger, it) }

        // One obvious way back to Auto for every control, local to this section.
        Row(modifier = Modifier.fillMaxWidth()) {
            val reset = { save(AxisResolver.Overrides()) }
            ChoiceRow(
                str("pad.axes.resetAll"),
                false,
                reset,
                Modifier.controllerFocusable("axes.resetAll", RoundedCornerShape(12.dp), onConfirm = reset),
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
                current == AxisResolver.AUTO,
                { setter(AxisResolver.AUTO) },
                Modifier.controllerFocusable("axes.$label.auto", RoundedCornerShape(12.dp), onConfirm = { setter(AxisResolver.AUTO) }),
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
