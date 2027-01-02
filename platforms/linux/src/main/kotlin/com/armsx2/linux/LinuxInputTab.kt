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
import com.armsx2.i18n.str
import com.armsx2.navigation.SettingsCategory
import com.armsx2.ui.InGameOverlay
import com.armsx2.ui.common.PadModal
import com.armsx2.ui.home.LibraryKeyboard
import com.armsx2.ui.settings.*
import kotlinx.coroutines.delay
import com.armsx2.ui.settingshub.SettingsSearchEntry
import kotlin.math.roundToInt

private val inputOptions by lazy {
    // Host names for Android's SysHotkey actions plus window and pointer control.
    // Filter only the editor and search. The host still owns all saved bindings.
    val hotkeys = buildSet {
        addAll(listOf(
            "OpenPauseMenu", "SaveStateToSlot", "LoadStateFromSlot", "NextSaveStateSlot", "PreviousSaveStateSlot",
            "ToggleTextureDumping", "Screenshot", "ToggleOSD", "HoldTurbo", "ToggleTurbo", "ToggleSlowMotion",
            "IncreaseUpscaleMultiplier", "DecreaseUpscaleMultiplier", "OpenAchievementsList",
            "SaveStateAndExit", "ShutdownVM", "QuitApplication", "ResetVM", "ToggleFullscreen", "ToggleMouseLock",
        ))
        for (slot in 1..10) {
            add("SaveStateToSlot$slot")
            add("LoadStateFromSlot$slot")
        }
    }
    HostBridge.getInputOptions().asList().chunked(3)
        .filter { it[0] != "Hotkeys" || it[1] in hotkeys }
        .groupBy({ it[0] }, { it[1] to it[2] })
}

internal val inputSearchEntries by lazy {
    buildList {
        add(SettingsSearchEntry("Input profile", false, SettingsCategory.Controls, gameOnly = true, focusId = "profile.game"))
        add(SettingsSearchEntry("Save new input profile", false, SettingsCategory.Controls, focusId = "profile.new"))
        add(SettingsSearchEntry("Load input profile", false, SettingsCategory.Controls, focusId = "profile.load"))
        add(SettingsSearchEntry("Menu buttons", false, SettingsCategory.Controls, focusId = "section.Menu buttons"))
        add(SettingsSearchEntry("Automatic mapping", false, SettingsCategory.Controls, focusId = "input.map"))
        add(SettingsSearchEntry("Test rumble", false, SettingsCategory.Controls, focusId = "input.testRumble"))
        add(SettingsSearchEntry("Macros", false, SettingsCategory.Controls, focusId = "section.Macros"))
        for (label in listOf("Controller port", "Controller type", "Stick dead zone", "Stick sensitivity", "Multitap"))
            add(SettingsSearchEntry(label, false, SettingsCategory.Controls))
        for ((id, label) in inputOptions["Hotkeys"].orEmpty())
            add(SettingsSearchEntry(label, false, SettingsCategory.Hotkeys, focusId = "Hotkeys/$id"))
    }
}

private class InputSettings {
    private val values = mutableStateMapOf<String, List<String>>()
    init { reload() }

    fun reload() {
        values.clear()
        values.putAll(HostBridge.getBaseSettings().asList().chunked(3).groupBy({ it[0] + "/" + it[1] }, { it[2] }))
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
    if (InGameOverlay.editingGame) {
        Column(Modifier.fillMaxWidth()) { Profiles(forGame = true) {} }
        return
    }
    val settings = remember(category) { InputSettings() }
    var editing by remember(category) { mutableStateOf<Pair<String, String>?>(null) }
    var slot by remember { mutableIntStateOf(1) }
    val hotkeys = category == SettingsCategory.Hotkeys
    val section = if (hotkeys) "Hotkeys" else "Pad$slot"
    val type = settings.read("$section/Type") ?: if (slot == 1) "DualShock2" else "None"
    Column(Modifier.fillMaxWidth()) {
        HelpText("Global settings. A game using an input profile can override these bindings.")
        if (!hotkeys) {
            Profiles(forGame = false) { settings.reload(); slot = 1 }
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
            if (!inputOptions[type].isNullOrEmpty()) key(section, type) {
                DeviceMapping(settings, slot, slots.first { it.first == slot }.second)
                MotorBindings(settings, section, type)
                Macros(settings, section, type) { editing = it to "Macro trigger" }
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
            CollapsibleSection("Menu buttons") {
                val modes = listOf("auto", "false", "true")
                SegmentedGridRow("Confirm button", listOf("Automatic", "Bottom", "Right"),
                    modes.indexOf(settings.read("UI/SwapOKFullscreenUI") ?: "auto"),
                    description = "Automatic uses the controller layout, system language and BIOS region.") {
                    settings.set("UI/SwapOKFullscreenUI", "string", modes[it])
                    LinuxInput.readSettings()
                }
                SegmentedGridRow("Swap X and Y on Nintendo controllers", listOf("Automatic", "Off", "On"),
                    modes.indexOf(settings.read("UI/SDL2NintendoLayout") ?: "false")) {
                    settings.set("UI/SDL2NintendoLayout", "string", modes[it])
                    LinuxInput.readSettings()
                }
            }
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
private fun InputPicker(title: String, initial: String, close: () -> Unit, content: @Composable () -> Unit) {
    PadModal("input.picker", onDismiss = close, initialFocusId = initial) {
        Surface(Modifier.padding(24.dp).widthIn(max = 480.dp), shape = RoundedCornerShape(20.dp)) {
            Column(Modifier.verticalScroll(rememberScrollState()).padding(20.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Text(title, style = MaterialTheme.typography.titleLarge)
                content()
                PickerButton("Back", "input.back", close)
            }
        }
    }
}

@Composable
private fun DeviceMapping(settings: InputSettings, slot: Int, port: String) {
    var devices by remember { mutableStateOf<List<List<String>>?>(null) }
    var selected by remember { mutableStateOf<List<String>?>(null) }
    fun close() { devices = null; selected = null }
    DescribedActionRow("input.map", "Automatic mapping", "Set up port $port from a connected gamepad.") {
        devices = HostBridge.getMappingDevices().asList().chunked(2)
    }
    val available = devices ?: return
    val device = selected
    key(device) {
        val focus = if (device == null && available.isNotEmpty()) "input.device.0" else "input.back"
        InputPicker("Automatic mapping", focus, ::close) {
            if (device == null) {
                if (available.isEmpty()) HelpText("No gamepads support automatic mapping. Connect a gamepad and try again.")
                available.forEachIndexed { i, entry ->
                    PickerButton("${entry[0]} · ${entry[1]}", "input.device.$i") { selected = entry }
                }
            } else {
                HelpText("Replace bindings on port $port with defaults for ${device[1]}? This also adds available pause shortcuts.")
                PickerButton("Map gamepad", "input.apply") {
                    if (HostBridge.mapController(slot - 1, device[0])) {
                        settings.reload()
                        Toasts.show("Mapped ${device[0]} to port $port.", 3000)
                    } else Toasts.show("Could not map ${device[0]}. Check the controller connection.", 4000)
                    close()
                }
            }
        }
    }
}

@Composable
private fun MotorBindings(settings: InputSettings, section: String, type: String) {
    val outputs = inputOptions["$type.motors"].orEmpty()
    if (outputs.isEmpty()) return
    for ((name, label) in outputs) key(name) {
        val id = "$section/$name"
        var motors by remember { mutableStateOf<Array<String>?>(null) }
        DescribedActionRow(id, label, settings.read(id) ?: "Unbound") { motors = HostBridge.getVibrationMotors() }
        motors?.let { available ->
            fun set(value: String?) { settings.set(id, "string", value); motors = null }
            InputPicker(label, if (available.isEmpty()) "input.back" else "input.motor.0", { motors = null }) {
                if (available.isEmpty()) HelpText("No vibration motors detected.")
                available.forEachIndexed { index, binding ->
                    PickerButton(binding, "input.motor.$index") { set(binding) }
                }
                PickerButton("Unbind", "input.unbind") { set(null) }
            }
        }
    }
    val large = settings.read("$section/LargeMotor").orEmpty()
    val small = settings.read("$section/SmallMotor").orEmpty()
    val label = when (section) {
        "Pad1" -> str("pad.testRumble.player1")
        "Pad2" -> str("pad.testRumble.player2")
        else -> "Test rumble"
    }
    var result by remember(large, small) { mutableStateOf("") }
    DescribedActionRow("input.testRumble", label, result.ifEmpty { "Pulse the assigned motors for half a second." }) {
        result = when {
            large.isEmpty() && small.isEmpty() -> "No motors assigned."
            HostBridge.testRumble(large, small) -> "Rumble sent."
            else -> "No assigned motor responded."
        }
    }
}

@Composable
private fun Macros(settings: InputSettings, section: String, type: String, bind: (String) -> Unit) {
    CollapsibleSection("Macros") {
        var index by remember { mutableIntStateOf(0) }
        SegmentedGridRow("Macro number", (1..16).map { it.toString() }, index, columns = 4) { index = it }
        val id = "$section/Macro${index + 1}"
        key(id) {
            DescribedActionRow(id, "Trigger", settings[id].joinToString(" / ").ifEmpty { "Unbound" }) { bind(id) }
            val buttons = inputOptions[type].orEmpty()
            val binds = id + "Binds"
            val selected = settings.read(binds).orEmpty().split('&').map { it.trim() }.filter { it.isNotEmpty() }
            var choosing by remember { mutableStateOf(false) }
            val summary = selected.joinToString(" + ") { name -> buttons.firstOrNull { it.first == name }?.second ?: name }
            DescribedActionRow(binds, "Buttons", summary.ifEmpty { "None" }) { choosing = true }
            if (choosing) {
                InputPicker("Macro ${index + 1} buttons", "macro.${buttons.first().first}", { choosing = false }) {
                    for ((name, label) in buttons) {
                        PickerButton(if (name in selected) "✓ $label" else label, "macro.$name") {
                            val next = if (name in selected) selected - name else selected + name
                            settings.set(binds, "string", next.takeIf { it.isNotEmpty() }?.joinToString(" & "))
                        }
                    }
                }
            }
            ToggleRow("Press to toggle", settings.read(id + "Toggle").toBoolean()) {
                settings.set(id + "Toggle", "bool", it.toString())
            }
            IntSliderRow("Repeat interval", settings.read(id + "Frequency")?.toIntOrNull()?.coerceIn(0, 60) ?: 0, 0, 60,
                "Alternate between pressing and releasing the buttons every few frames.", { if (it == 0) "Off" else "$it frames" }) {
                settings.set(id + "Frequency", "int", it.toString())
            }
            fun percent(key: String, fallback: Int) = settings.read(id + key)?.toFloatOrNull()?.takeIf { it.isFinite() }
                ?.let { (it * 100).roundToInt() } ?: fallback
            IntSliderRow("Macro pressure", percent("Pressure", 100).coerceIn(1, 100), 1, 100, valueFormatter = { "$it%" }) {
                settings.set(id + "Pressure", "float", (it / 100f).toString())
            }
            IntSliderRow("Trigger dead zone", percent("Deadzone", 0).coerceIn(0, 100), 0, 100, valueFormatter = { "$it%" }) {
                settings.set(id + "Deadzone", "float", (it / 100f).toString())
            }
        }
    }
}

private enum class ProfileAction(val title: String) {
    Select("Input profile"), Load("Load input profile"), Save("Overwrite input profile")
}

@Composable
private fun Profiles(forGame: Boolean, reloaded: () -> Unit) {
    var action by remember { mutableStateOf<ProfileAction?>(null) }
    var target by remember { mutableStateOf<String?>(null) }
    fun dismiss() { action = null; target = null }
    fun save(name: String, overwrite: Boolean) {
        val ok = HostBridge.saveInputProfile(name, overwrite)
        Toasts.show(if (ok) "Saved $name." else "Could not save $name.", 3000)
        dismiss()
    }
    if (forGame) {
        val name = InGameOverlay.settingsState.value.system.inputProfileName
        DescribedActionRow("profile.game", "Input profile", name.ifBlank { "Shared" }) { action = ProfileAction.Select }
        HelpText("Choose a profile just for this game. Manage profiles in global Controls.")
    } else {
        DescribedActionRow("profile.new", "Save new input profile", "Copy shared controllers and USB devices. Hotkeys stay separate.") {
            LibraryKeyboard.open("", placeholder = "Profile name", onDone = { text ->
                val name = text.trim()
                when {
                    name.isBlank() || name in listOf(".", "..", "Shared") || name.any { it == '/' || it == '\\' || it.isISOControl() } ->
                        Toasts.show("Choose a different profile name.", 3000)
                    name in HostBridge.getInputProfiles() -> { action = ProfileAction.Save; target = name }
                    else -> save(name, false)
                }
            })
        }
        DescribedActionRow("profile.load", ProfileAction.Load.title, "Replace shared controls with a saved profile.") { action = ProfileAction.Load }
        DescribedActionRow("profile.save", ProfileAction.Save.title, "Update an existing profile with shared controls.") { action = ProfileAction.Save }
    }
    val mode = action ?: return
    val names = remember(mode) { HostBridge.getInputProfiles().filterNot { it == "Shared" } }
    fun select(name: String) {
        val current = InGameOverlay.settingsState.value
        InGameOverlay.saveSettings(current.copy(system = current.system.copy(inputProfileName = name)))
        dismiss()
    }
    val selected = target
    key(selected) {
        PadModal("input.profile", onDismiss = ::dismiss, initialFocusId = when {
            selected != null || (names.isEmpty() && !forGame) -> "profile.cancel"
            forGame -> "profile.shared"
            else -> "profile.item.0"
        }) {
            Surface(Modifier.padding(24.dp).widthIn(max = 440.dp), shape = RoundedCornerShape(20.dp)) {
                Column(Modifier.verticalScroll(rememberScrollState()).padding(20.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                    Text(mode.title, style = MaterialTheme.typography.titleLarge)
                    if (selected != null) {
                        val load = mode == ProfileAction.Load
                        HelpText(if (load) "Replace shared controllers and USB settings with $selected?" else "Replace the saved settings in $selected?")
                        PickerButton(if (load) "Load" else "Overwrite", "profile.confirm") {
                            if (load) {
                                if (HostBridge.loadInputProfile(selected)) reloaded() else Toasts.show("Could not load $selected.", 3000)
                                dismiss()
                            } else save(selected, true)
                        }
                    } else {
                        if (forGame) PickerButton("Shared", "profile.shared") { select("") }
                        if (names.isEmpty()) HelpText("No saved profiles.")
                        names.forEachIndexed { index, name ->
                            PickerButton(name, "profile.item.$index") { if (forGame) select(name) else target = name }
                        }
                    }
                    PickerButton("Cancel", "profile.cancel", ::dismiss)
                }
            }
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
    var fullAxis by remember { mutableStateOf(false) }
    fun arm(add: Boolean) {
        capturing = true
        BindingCapture.start(fullAxis) { save(if (add) (bindings + it).distinct() else listOf(it)) }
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
                    HelpText("Press a key or button, move a stick or mouse, or scroll. For a shortcut, hold up to four inputs together and release. Capture ends after 10 seconds.")
                } else {
                    if (bindings.isNotEmpty()) HelpText(bindings.joinToString("\n"))
                    PickerButton(if (bindings.isEmpty()) "Bind" else "Replace all bindings", "binding.replace") { arm(false) }
                    ToggleRow("Full axis", fullAxis, "Use both directions of a controller axis as one input.") { fullAxis = it }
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
