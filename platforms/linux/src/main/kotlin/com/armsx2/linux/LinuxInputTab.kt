// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.armsx2.navigation.SettingsCategory
import com.armsx2.ui.common.PadModal
import com.armsx2.ui.settings.*
import kotlinx.coroutines.delay
import com.armsx2.ui.settingshub.SettingsSearchEntry
import kotlin.math.roundToInt

private val inputOptions by lazy {
    HostBridge.getInputOptions().asList().chunked(3).groupBy({ it[0] }, { it[1] to it[2] })
}

internal val inputSearchEntries by lazy {
    buildList {
        for (label in listOf("Controller port", "Controller type", "Stick dead zone", "Stick sensitivity", "Multitap"))
            add(SettingsSearchEntry(label, false, SettingsCategory.Controls))
        for ((id, label) in inputOptions["Hotkeys"].orEmpty())
            add(SettingsSearchEntry(label, false, SettingsCategory.Hotkeys, focusId = "Hotkeys/$id"))
    }
}

private class InputSettings {
    private val values = mutableStateMapOf<String, List<String>>().apply {
        putAll(HostBridge.getBaseSettings().asList().chunked(3).groupBy({ it[0] + "/" + it[1] }, { it[2] }))
    }

    operator fun get(id: String) = values[id].orEmpty()
    fun read(id: String) = get(id).lastOrNull()

    fun set(id: String, type: String, value: String?) {
        HostBridge.setBaseSetting(id.substringBefore('/'), id.substringAfter('/'), type, value)
        HostBridge.commitBaseSettings()
        if (value == null) values.remove(id) else values[id] = value.split('\n')
    }
}

@Composable
internal fun LinuxInputTab(category: SettingsCategory) {
    val settings = remember(category) { InputSettings() }
    var editing by remember(category) { mutableStateOf<Pair<String, String>?>(null) }
    var slot by remember { mutableIntStateOf(1) }
    val hotkeys = category == SettingsCategory.Hotkeys
    val section = if (hotkeys) "Hotkeys" else "Pad$slot"
    val type = settings.read("$section/Type") ?: if (slot == 1) "DualShock2" else "None"
    Column(Modifier.fillMaxWidth()) {
        HelpText("Global settings. A game using an input profile can override these bindings.")
        if (!hotkeys) {
            val slots = buildList {
                add(1 to "1")
                add(2 to "2")
                for (port in 1..2) if (settings.read("Pad/MultitapPort$port").toBoolean())
                    for (i in 0..2) add((port * 3 + i) to "$port${'B' + i}")
            }
            SegmentedGridRow("Controller port", slots.map { it.second }, slots.indexOfFirst { it.first == slot }, columns = 4) {
                slot = slots[it].first
            }
            val types = inputOptions["Controller"].orEmpty()
            SegmentedGridRow("Controller type", types.map { it.second }, types.indexOfFirst { it.first == type }) {
                settings.set("$section/Type", "string", types[it].first)
            }
            if (type == "DualShock2") key(section) { Calibration(settings, section) }
        }
        for ((key, label) in inputOptions[if (hotkeys) section else type].orEmpty()) {
            val id = "$section/$key"
            DescribedActionRow(id, label, settings[id].joinToString("  /  ").ifEmpty { "Unbound" }) {
                editing = id to label
            }
        }
        if (!hotkeys) {
            CollapsibleSection("Multitap") {
                for (port in 1..2) {
                    val id = "Pad/MultitapPort$port"
                    ToggleRow("Enable multitap on port $port", settings.read(id).toBoolean()) {
                        slot = port
                        settings.set(id, "bool", it.toString())
                    }
                }
            }
        }
    }
    editing?.let { (id, label) ->
        BindDialog(label, settings[id], { editing = null }) { bindings ->
            settings.set(id, "list", bindings.takeIf { it.isNotEmpty() }?.joinToString("\n"))
            editing = null
        }
    }
}

@Composable
private fun Calibration(settings: InputSettings, section: String) {
    @Composable
    fun percent(key: String, label: String, default: Int, min: Int, max: Int, help: String? = null) {
        val id = "$section/$key"
        val current = settings.read(id)?.toFloatOrNull()?.takeIf { it.isFinite() }?.let { (it * 100).roundToInt() }
        IntSliderRow(label, (current ?: default).coerceIn(min, max), min, max, help, { "$it%" },
            onReset = { settings.set(id, "float", null) }) { settings.set(id, "float", (it / 100f).toString()) }
    }
    percent("Deadzone", "Stick dead zone", 0, 0, 100)
    percent("AxisScale", "Stick sensitivity", 133, 1, 200,
        "Raise this if the stick stops short. At 125%, moving the stick 80% gives full input.")
    CollapsibleSection("Advanced controller settings") {
        val diagonal = "$section/UseDiagonalScaleCorrection"
        ToggleRow("Diagonal scale correction", settings.read(diagonal).toBoolean()) {
            settings.set(diagonal, "bool", it.toString())
        }
        for ((key, label) in listOf("InvertL" to "Left stick", "InvertR" to "Right stick")) {
            val id = "$section/$key"
            SegmentedRow("Invert $label", listOf("Off", "X", "Y", "Both"), settings.read(id)?.toIntOrNull() ?: 0) {
                settings.set(id, "int", it.toString())
            }
        }
        percent("ButtonDeadzone", "Button and trigger dead zone", 0, 0, 100)
        percent("PressureModifier", "Pressure modifier", 100, 0, 100)
        percent("LargeMotorScale", "Large motor vibration", 100, 0, 200)
        percent("SmallMotorScale", "Small motor vibration", 100, 0, 200)
    }
}

@Composable
private fun BindDialog(label: String, bindings: List<String>, close: () -> Unit, save: (List<String>) -> Unit) {
    var capturing by remember { mutableStateOf(false) }
    fun arm(add: Boolean) {
        capturing = true
        BindingCapture.start { save(if (add) (bindings + it).distinct() else listOf(it)) }
    }
    DisposableEffect(Unit) { onDispose { BindingCapture.cancel() } }
    if (capturing) LaunchedEffect(Unit) {
        delay(10000)
        BindingCapture.cancel()
        capturing = false
    }
    PadModal("linux.binding", onDismiss = close) {
        Surface(Modifier.padding(24.dp).widthIn(max = 440.dp), shape = RoundedCornerShape(20.dp)) {
            Column(Modifier.verticalScroll(rememberScrollState()).padding(20.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Text(label, style = MaterialTheme.typography.titleLarge)
                if (capturing) {
                    HelpText("Press a gamepad button or move a stick. For a shortcut, hold up to four inputs together and release. Capture ends after 10 seconds.")
                } else {
                    if (bindings.isNotEmpty()) HelpText(bindings.joinToString("\n"))
                    PickerButton(if (bindings.isEmpty()) "Bind" else "Replace all bindings", "binding.replace") { arm(false) }
                    if (bindings.isNotEmpty()) {
                        PickerButton("Add binding", "binding.add") { arm(true) }
                        bindings.forEachIndexed { i, binding ->
                            PickerButton("Remove $binding", "binding.remove.$i") { save(bindings.filterIndexed { j, _ -> i != j }) }
                        }
                    }
                }
                PickerButton("Cancel", "binding.cancel", close)
            }
        }
    }
}
