package com.armsx2.ui.ps2

import android.view.KeyEvent
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.lifecycle.viewmodel.compose.viewModel
import com.armsx2.i18n.str
import com.armsx2.input.ControllerMappings
import com.armsx2.input.ControllerPreviewState
import com.armsx2.input.PadRouter
import com.armsx2.ui.controls.ControllerManagerViewModel

/**
 * The app's Controls screen as PS2 Mode lists it, named Controller mapping as the in-game menu names
 * it, first inside System Configuration's Controls: whose controls are being set, the buttons each
 * with what it is bound to (Cross listens for the button to use, Triangle clears it), the mapping
 * profiles, the hotkeys, and the switches: rumble, Multitap, the D-pad as the left stick, every
 * controller as player 1, and which player each controller is. It is the Controls screen's own view
 * model, so it binds and saves exactly as that screen does.
 */
@Composable
internal fun ps2ControlsNode(controller: Ps2Controller): Ps2Node.Folder {
    val vm: ControllerManagerViewModel = viewModel()
    val (on, off) = ps2OnOff()
    val players = (0 until PadRouter.MAX_PADS).map { "P${it + 1}" }
    val player1 = str("pad.player1")
    val player2 = str("pad.player2")
    val title = str("pad.controllerMapping")
    val playerTitle = str("pad.editing.label")
    val playerDesc = str("pad.editing.description")
    val buttonsTitle = str("pad.section.buttonMapping")
    val buttonsHelp = str("pad.instruction.tapThenPress")
    val profilesTitle = str("pad.section.padProfiles")
    val hotkeysTitle = str("tab.hotkeys")
    val rumble = str("pad.rumble.label")
    val rumbleDesc = str("pad.rumble.description")
    val multitap = str("pad.multitap.label")
    val multitapDesc = str("pad.multitap.description")
    val dpad = str("pad.dpadAsLeftStick.label")
    val dpadDesc = str("pad.dpadAsLeftStick.description")
    val allToOne = str("pad.allToPlayer1.label")
    val allToOneDesc = str("pad.allToPlayer1.description")
    val controllers = str("pad.section.controllers")
    val auto = str("pad.assign.auto")
    val press = str("hotkeys.capturePrompt")
    val clear = str("pad.action.clear")
    val none = str("pad.padProfiles.none")
    val saveAs = str("pad.padProfiles.saveAs")
    val namePlaceholder = str("pad.padProfiles.namePlaceholder")
    val notSet = str("hotkeys.notSet")
    val resetWord = str("action.reset")
    val deleteWord = str("action.delete")
    val replaceWord = str("memcard.import.replace")
    val replaceAsk = str("memcard.import.clash.title") + "\n" + str("controls.replaceProfileBody")

    // A button being bound takes the next key pressed, before PS2 Mode's menus see it.
    val capturing = vm.state.value.capturingAction
    LaunchedEffect(capturing) {
        controller.keyCapture = if (capturing == null) null else { ev ->
            when {
                ev.action == KeyEvent.ACTION_DOWN && ev.repeatCount == 0 && vm.state.value.capturingAction != null -> vm.captureKey(ev.keyCode)
                else -> true
            }
        }
    }
    DisposableEffect(Unit) {
        onDispose {
            controller.keyCapture = null
            vm.cancelCapture()
        }
    }

    fun playerName(p: Int) = when (p) { 0 -> player1; 1 -> player2; else -> players[p] }
    val preview = ps2PreviewNode()

    fun bindings(): List<Ps2Node> {
        val s = vm.state.value
        return ControllerMappings.actions.map { action ->
            val bound = ControllerMappings.physicalFor(action, s.player)
            Ps2Node.Action(
                "controls.bind.${action.id}", action.label,
                sub = if (s.capturingAction == action) press else ControllerMappings.labelForKey(bound),
                options = if (bound != KeyEvent.KEYCODE_UNKNOWN) listOf(Ps2Option(clear) { vm.clear(action) }) else emptyList(),
            ) { if (vm.state.value.capturingAction == action) vm.cancelCapture() else vm.beginCapture(action) }
        }
    }

    fun profiles(): List<Ps2Node> = buildList {
        val s = vm.state.value
        s.profiles.forEach { name ->
            add(
                Ps2Node.Action(
                    "controls.profile.$name", name,
                    sub = if (s.loadedProfile == s.player to name) playerName(s.player) else null,
                    options = listOf(Ps2Option(deleteWord) {
                        controller.ask("$deleteWord\n$name", yes = deleteWord) {
                            ControllerMappings.deleteProfile(name)
                            vm.refresh()
                        }
                    }),
                ) { vm.loadProfile(name) },
            )
        }
        if (s.profiles.isEmpty()) add(Ps2Node.Line("controls.profiles.none", none, Ps2LineStyle.DIM))
        add(Ps2Node.Action("controls.profile.save", saveAs) {
            controller.type(namePlaceholder) { typed ->
                val name = typed.trim()
                if (ControllerMappings.isProfileNameTaken(name)) controller.ask(replaceAsk.format(name), yes = replaceWord) { vm.saveProfile(name) }
                else vm.saveProfile(name)
            }
        })
    }

    fun hotkeys(): List<Ps2Node> {
        @Suppress("UNUSED_EXPRESSION") ControllerMappings.hotkeyBindTick.value
        val capturingHotkey = ControllerMappings.captureHotkey.value
        return ControllerMappings.hotkeysInDisplayOrder.map { hk ->
            val binding = ControllerMappings.hotkeyLabel(hk)
            Ps2Node.Action(
                "controls.hotkey.${hk.name}", hk.label,
                sub = when {
                    capturingHotkey == hk -> press
                    binding.isEmpty() -> notSet
                    else -> binding
                },
                options = if (binding.isEmpty()) emptyList() else listOf(Ps2Option(clear) { vm.clearHotkey(hk) }),
            ) { vm.beginHotkeyCapture(hk) }
        }
    }

    // The buttons and the hotkeys stop waiting for a press when their list closes.
    val endsCapture: @Composable () -> Unit = { DisposableEffect(Unit) { onDispose(vm::cancelCapture) } }

    fun toggle(key: String, label: String, desc: String, get: () -> Boolean, set: (Boolean) -> Unit) = Ps2Node.Setting(
        key, label, Ps2Editor.Toggle(get, set), { if (get()) on else off }, description = desc,
    )

    return Ps2Node.Folder("controls", title, layout = Ps2Layout.ROWS, live = true, host = { LaunchedEffect(Unit) { vm.refresh() } }) {
        val s = vm.state.value
        buildList {
            // Two maps are kept, Player 1's and Player 2's (Multitap's other players use Player 1's),
            // so those are the two to edit, as the Controls screen offers them.
            add(
                Ps2Node.Setting(
                    "controls.player", playerTitle,
                    Ps2Editor.Choice(listOf(player1, player2), { vm.state.value.player.coerceIn(0, 1) }) { vm.setPlayer(it) },
                    { playerName(vm.state.value.player) },
                    description = playerDesc,
                ),
            )
            add(Ps2Node.Folder("controls.buttons", buttonsTitle, layout = Ps2Layout.ROWS, live = true, host = endsCapture) { listOf(Ps2Node.Line("controls.buttons.help", buttonsHelp, Ps2LineStyle.DIM)) + bindings() })
            add(Ps2Node.Folder("controls.profiles", profilesTitle, layout = Ps2Layout.ROWS, live = true) { profiles() })
            add(Ps2Node.Folder("controls.hotkeys", hotkeysTitle, layout = Ps2Layout.ROWS, live = true, host = endsCapture) { hotkeys() })
            add(preview)
            add(toggle("controls.rumble", rumble, rumbleDesc, { vm.state.value.rumble }) { vm.setRumble(it) })
            add(toggle("controls.multitap", multitap, multitapDesc, { vm.state.value.multitap }) { vm.setMultitap(it) })
            add(toggle("controls.dpad", dpad, dpadDesc, { vm.state.value.dpadAsStick }) { vm.setDpadAsStick(it) })
            add(toggle("controls.allToOne", allToOne, allToOneDesc, { vm.state.value.allToPlayer1 }) { vm.setAllToPlayer1(it) })
            if (!s.allToPlayer1 && s.pads.isNotEmpty()) {
                add(
                    Ps2Node.Folder("controls.pads", controllers, layout = Ps2Layout.ROWS, live = true) {
                        val now = vm.state.value
                        val count = if (now.multitap) PadRouter.MAX_PADS else 2
                        now.pads.map { pad ->
                            Ps2Node.Setting(
                                "controls.pad.${pad.descriptor}", pad.name,
                                Ps2Editor.Choice(listOf(auto) + (0 until count).map { playerName(it) }, { now.pins[pad.descriptor]?.plus(1) ?: 0 }) { i ->
                                    vm.setPin(pad.descriptor, if (i == 0) null else i - 1)
                                },
                                { now.pins[pad.descriptor]?.let { playerName(it) } ?: auto },
                            )
                        }
                    },
                )
            }
            add(Ps2Node.Action("controls.reset", "$resetWord  (${playerName(s.player)})") {
                controller.ask("$resetWord\n${playerName(vm.state.value.player)}", yes = resetWord) { vm.resetPlayer() }
            })
        }
    }
}

/**
 * Controller Preview as PS2 Mode lists it: the pad's name, the PS2 buttons it presses now (through
 * Player 1's mapping, named as Controls names them), and where the sticks and the analog triggers
 * stand; the page has the pad until B is held, which leaves it. Open while its page is: its host comes
 * and goes with it. Contributed by JMaio (PR #1099).
 */
@Composable
internal fun ps2PreviewNode(): Ps2Node.Folder {
    val title = str("pad.preview.title")
    val noPad = str("pad.preview.noController")
    val connect = str("pad.preview.connectHint")
    val pressedWord = str("pad.preview.pressed")
    val noneWord = str("pad.gesture.none")
    val leftWord = str("pad.leftStick.label")
    val rightWord = str("pad.rightStick.label")
    val holdB = str("pad.preview.holdB")
    fun stick(x: Float, y: Float) = String.format(java.util.Locale.US, "X %+.2f   Y %+.2f", x, y)
    fun trigger(v: Float) = if (v < 0f) "-" else String.format(java.util.Locale.US, "%.2f", v)
    return Ps2Node.Folder(
        "controls.preview", title, layout = Ps2Layout.ROWS, live = true,
        host = {
            DisposableEffect(Unit) {
                ControllerPreviewState.open()
                // Without touch, holding B is the way out: it leaves this page, as Circle would.
                ControllerPreviewState.onHeld = { Ps2Ui.controller.back() }
                onDispose { ControllerPreviewState.close() }
            }
        },
    ) {
        val s = ControllerPreviewState
        val name = s.deviceName.value
        val pressed = s.pressedTargets()
        val names = ControllerMappings.actions.filter { it.targetKeyCode in pressed }.joinToString(", ") { it.label }
        // The pad's name, what it presses and where its sticks and triggers stand, all in the one
        // screenful the pad can't scroll while the page has it; then the way out. Holding B leaves
        // (it takes the pad until then), so there is no Capture switch here.
        buildList {
            add(Ps2Node.Action("preview.pad", name ?: noPad, sub = if (name == null) connect else null) {})
            add(Ps2Node.Action("preview.pressed", pressedWord, sub = names.ifEmpty { noneWord }) {})
            add(Ps2Node.Action("preview.left", leftWord, sub = stick(s.leftX.floatValue, s.leftY.floatValue)) {})
            add(Ps2Node.Action("preview.right", rightWord, sub = stick(s.rightX.floatValue, s.rightY.floatValue)) {})
            add(Ps2Node.Action("preview.triggers", "L2 / R2", sub = "${trigger(s.leftTrigger.floatValue)} / ${trigger(s.rightTrigger.floatValue)}") {})
            add(Ps2Node.Line("preview.holdB", holdB, Ps2LineStyle.DIM))
        }
    }
}
