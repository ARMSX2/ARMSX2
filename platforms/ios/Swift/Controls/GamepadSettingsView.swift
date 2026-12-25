// GamepadSettingsView.swift — controller mapping, macros and local multiplayer
// SPDX-License-Identifier: GPL-3.0+

import Combine
import GameController
import SwiftUI

struct PS2Button: Identifiable {
    let id: Int
    let name: String
}

let ps2Buttons: [PS2Button] = [
    PS2Button(id: 0,  name: "D-Pad Up"),
    PS2Button(id: 1,  name: "D-Pad Down"),
    PS2Button(id: 2,  name: "D-Pad Left"),
    PS2Button(id: 3,  name: "D-Pad Right"),
    PS2Button(id: 4,  name: "Cross"),
    PS2Button(id: 5,  name: "Circle"),
    PS2Button(id: 6,  name: "Square"),
    PS2Button(id: 7,  name: "Triangle"),
    PS2Button(id: 8,  name: "L1"),
    PS2Button(id: 9,  name: "R1"),
    PS2Button(id: 10, name: "L2"),
    PS2Button(id: 11, name: "R2"),
    PS2Button(id: 12, name: "Start"),
    PS2Button(id: 13, name: "Select"),
    PS2Button(id: 14, name: "L3"),
    PS2Button(id: 15, name: "R3"),
    PS2Button(id: 16, name: "Pressure Modifier"),
]

// s_keyboardMap in ARMSX2Bridge+Input.mm
private let keyboardKeys: [(keys: String, name: String)] = [
    ("↑ ↓ ← →", "D-Pad"),
    ("W A S D", "Left Stick"),
    ("T F G H", "Right Stick"),
    ("I", "Triangle"),
    ("J", "Square"),
    ("K", "Cross"),
    ("L", "Circle"),
    ("Q 1 2", "L1 L2 L3"),
    ("E 3 4", "R1 R2 R3"),
    ("↩", "Start"),
    ("⌫", "Select"),
    ("Esc", "Pause Menu"),
]

let multitapModes: [(id: Int, title: String)] = [
    (0, "Auto (3+ Controllers)"),
    (1, "Disabled"),
    (2, "Port 1 Multitap"),
    (3, "Port 2 Multitap"),
    (4, "Port 1 + Port 2 Multitap"),
]

func multitapModeTitle(_ id: Int) -> String {
    multitapModes.first(where: { $0.id == id })?.title ?? "Auto"
}

// SDL_GamepadButton → display name (matches SDL3 enum order), then the triggers of GamepadTrigger.h
@MainActor
func sdlButtonName(_ idx: Int) -> String {
    switch idx {
    case -1: return "None"
    case 0:  return "A / Cross"
    case 1:  return "B / Circle"
    case 2:  return "X / Square"
    case 3:  return "Y / Triangle"
    case 4:  return "Share / Back"
    case 5:  return "Guide / PS"
    case 6:  return "Options / Start"
    case 7:  return "L-Stick Press"
    case 8:  return "R-Stick Press"
    case 9:  return "L-Shoulder"
    case 10: return "R-Shoulder"
    case 11: return "D-Pad Up"
    case 12: return "D-Pad Down"
    case 13: return "D-Pad Left"
    case 14: return "D-Pad Right"
    case 15: return "Misc / Share"
    case 20: return "Touchpad"
    case 100: return "LT / L2"
    case 101: return "RT / R2"
    default: return SettingsStore.shared.localized(format: "Button %d", idx)
    }
}

struct GamepadSettingsView: View {
    static func controllerTargetOrder(
        controllers: Int,
        leftInstantDeadzoneEnabled: Bool,
        rightInstantDeadzoneEnabled: Bool
    ) -> [String] {
        var order = controllers > 1 ? ["settings.game-controller.mapping.controller"] : []
        order += ps2Buttons.map { "settings.game-controller.mapping.\($0.id)" } + [
            "settings.game-controller.pressure-modifier",
            "settings.game-controller.reset",
            "settings.game-controller.controller-macros",
            "settings.game-controller.local-multiplayer",
            "settings.game-controller.invert-left-horizontal",
            "settings.game-controller.invert-left-vertical",
            "settings.game-controller.invert-right-horizontal",
            "settings.game-controller.invert-right-vertical",
            "settings.game-controller.dead-zone",
            "settings.game-controller.left-instant-deadzone",
        ]
        if leftInstantDeadzoneEnabled {
            order.append("settings.game-controller.left-negative-deadzone")
        }
        order.append("settings.game-controller.right-instant-deadzone")
        if rightInstantDeadzoneEnabled {
            order.append("settings.game-controller.right-negative-deadzone")
        }
        order += [
            "settings.game-controller.game-rumble-strength",
            "settings.game-controller.ui-rumble-strength",
            "settings.game-controller.test-rumble",
        ]
        return order
    }

    private let presentsLinkedPanesModally: Bool
    @Binding private var kindCount: Int

    @Environment(\.menuControllerInputRouter) private var controllerInput
    @State private var settings = SettingsStore.shared
    @State private var capturingIndex: Int? = nil
    @State private var mappingVersion = 0
    @State private var pollTimer: Timer? = nil
    @State private var statusMessage: String?
    @State private var presentedPane: SettingsPane?
    @State private var controllers = ARMSX2Bridge.connectedGamepads()
    @State private var chosenController: String?

    /// The one whose mapping shows.
    private var mappedController: String? {
        controllers.first { $0 == chosenController } ?? controllers.first
    }

    init(
        presentsLinkedPanesModally: Bool = false,
        kindCount: Binding<Int> = .constant(0),
        onOpenPane: @escaping (SettingsPane) -> Void = { _ in }
    ) {
        self.presentsLinkedPanesModally = presentsLinkedPanesModally
        _kindCount = kindCount
    }

    private var activeControllerTargetOrder: [String] {
        Self.controllerTargetOrder(
            controllers: controllers.count,
            leftInstantDeadzoneEnabled:
                settings.controller.gameControllerLeftInstantDeadzoneEnabled,
            rightInstantDeadzoneEnabled:
                settings.controller.gameControllerRightInstantDeadzoneEnabled
        )
    }

    var body: some View {
        // The per-game panel owns the order of the form it shows.
        SettingsForm(order: presentsLinkedPanesModally ? [] : activeControllerTargetOrder) {
            SettingsGroup {
                if presentsLinkedPanesModally {
                    SettingsNote("For all games. Changes apply at once.", warning: true)
                }
                Label(
                    controllers.isEmpty ? settings.localized("No controller connected") : controllers.joined(separator: ", "),
                    systemImage: "gamecontroller"
                )
                .foregroundStyle(controllers.isEmpty ? .secondary : .primary)
            }

            mappingSection

            SettingsGroup {
                linkedPaneRow(.controllerMacros, id: "settings.game-controller.controller-macros",
                              line: "Two-button shortcuts.")
                linkedPaneRow(.localMultiplayer, id: "settings.game-controller.local-multiplayer",
                              line: "3 or 4 players.",
                              value: multitapModeTitle(settings.controller.controllerMultitapMode))
            }

            inversionSection
            deadZoneSection
            rumbleSection
            keyboardSection
        }
        .navigationTitle(settings.localized("Game Controller"))
        .navigationBarTitleDisplayMode(.inline)
        .onDisappear {
            stopCapture()
        }
        .onReceive(
            NotificationCenter.default.publisher(for: .GCControllerDidConnect)
                .merge(with: NotificationCenter.default.publisher(for: .GCControllerDidDisconnect))
        ) { _ in
            let mapped = mappedController
            controllers = ARMSX2Bridge.connectedGamepads()
            if capturingIndex != nil, mappedController != mapped { stopCapture() }
        }
        .onReceive(NotificationCenter.default.publisher(for: .GCControllerDidBecomeCurrent)) { _ in
            if capturingIndex == nil { controllers = ARMSX2Bridge.connectedGamepads() }
        }
        .onChange(of: controllers.count, initial: true) { kindCount = controllers.count }
        .sheet(item: $presentedPane) { pane in
            GamepadLinkedSettingsSheet(pane: pane)
        }
    }

    private var inversionSection: some View {
        SettingsGroup("Stick Inversion") {
            SettingsToggle("Invert Left Horizontal", id: "settings.game-controller.invert-left-horizontal",
                           isOn: Bindable(settings.controller).invertLeftStickX,
                           info: "Flips connected-controller stick axes. The same global inversion choices are shared with Virtual Pad.",
                           default: false)
            SettingsToggle("Invert Left Vertical", id: "settings.game-controller.invert-left-vertical",
                           isOn: Bindable(settings.controller).invertLeftStickY, default: false)
            SettingsToggle("Invert Right Horizontal", id: "settings.game-controller.invert-right-horizontal",
                           isOn: Bindable(settings.controller).invertRightStickX, default: false)
            SettingsToggle("Invert Right Vertical (Camera)", id: "settings.game-controller.invert-right-vertical",
                           isOn: Bindable(settings.controller).invertRightStickY, default: false)
        }
    }

    private var deadZoneSection: some View {
        SettingsGroup("Instant Deadzone") {
            NumberRow(.gameControllerDeadZone, value: Bindable(settings.controller).gameControllerDeadZone,
                      settings: settings)
                .settingsRow("settings.game-controller.dead-zone", line: "Raise it if the camera drifts.",
                             info: "Dead Zone filters stick drift. Instant deadzones add the selected minimum output only after real controller movement.")

            SettingsToggle("Left Thumbstick Instant Deadzone", id: "settings.game-controller.left-instant-deadzone",
                           isOn: Bindable(settings.controller).gameControllerLeftInstantDeadzoneEnabled,
                           info: "Once the left stick leaves the dead zone, it starts at the minimum set below instead of at zero. Helps games that ignore small stick movements.",
                           default: false)
            if settings.controller.gameControllerLeftInstantDeadzoneEnabled {
                NumberRow(.gameControllerLeftNegativeDeadzone,
                          value: Bindable(settings.controller).gameControllerLeftNegativeDeadzone,
                          settings: settings)
                    .settingsRow("settings.game-controller.left-negative-deadzone",
                                 info: "How far the stick jumps once it leaves the dead zone. Further below 0% gives a bigger jump.")
            }

            SettingsToggle("Right Thumbstick Instant Deadzone", id: "settings.game-controller.right-instant-deadzone",
                           isOn: Bindable(settings.controller).gameControllerRightInstantDeadzoneEnabled,
                           info: "Once the right stick leaves the dead zone, it starts at the minimum set below instead of at zero. Helps the camera in games with a large dead zone of their own.",
                           default: false)
            if settings.controller.gameControllerRightInstantDeadzoneEnabled {
                NumberRow(.gameControllerRightNegativeDeadzone,
                          value: Bindable(settings.controller).gameControllerRightNegativeDeadzone,
                          settings: settings)
                    .settingsRow("settings.game-controller.right-negative-deadzone",
                                 info: "How far the stick jumps once it leaves the dead zone. Further below 0% gives a bigger jump.")
            }
        }
    }

    private var rumbleSection: some View {
        SettingsGroup("Feedback") {
            NumberRow(.gameRumbleStrength, value: Bindable(settings.controller).gameRumbleStrength,
                      settings: settings)
                .settingsRow("settings.game-controller.game-rumble-strength",
                             info: "How strongly the controller rumbles when the game asks for it. 100% is the game's own strength.")
            NumberRow(.uiRumbleStrength, value: uiRumbleStrengthDisplayBinding, settings: settings)
                .settingsRow("settings.game-controller.ui-rumble-strength",
                             info: "How strongly the controller rumbles in the menus.")
            SettingsButton("Test Controller Rumble", id: "settings.game-controller.test-rumble",
                           icon: "waveform.path",
                           line: controllers.isEmpty ? "Connect a controller first." : nil,
                           info: "Makes the connected controller rumble for a moment, to check that rumble works.") {
                ARMSX2Bridge.testControllerRumble()
                statusMessage = settings.localized("Controller rumble test sent.")
            }
            .disabled(controllers.isEmpty)
            if let statusMessage {
                SettingsNote(statusMessage)
            }
        }
    }

    private var keyboardSection: some View {
        SettingsGroup("Keyboard") {
            VStack(spacing: 8) {
                ForEach(keyboardKeys, id: \.keys) { row in
                    HStack {
                        Text(row.keys)
                        Spacer()
                        Text(settings.localized(row.name))
                            .foregroundStyle(.secondary)
                    }
                    .accessibilityElement(children: .combine)
                }
            }
        }
    }

    private var mappingSection: some View {
        let controller = mappedController
        let mapping = Dictionary(uniqueKeysWithValues: ps2Buttons.map {
            ($0.id, Int(ARMSX2Bridge.getButtonMapping(Int32($0.id), for: controller ?? "")))
        })
        return SettingsGroup("Button Mapping") {
            if controllers.count > 1, let controller {
                SettingsPicker("Mapping For", id: "settings.game-controller.mapping.controller",
                               selection: Binding(get: { controller }, set: { chosenController = $0 }),
                               options: controllers.map { ($0, $0) },
                               info: "Each kind of controller keeps its own button mapping. Choose the one to change here.")
            }
            SettingsLabel(controller == nil ? "Connect a controller first." : "Tap a row, then press a button.",
                          line: controllers.count > 1 ? controller.map { settings.localized(format: "Only for %@. Other controllers keep their own mapping.", $0) } : nil,
                          info: "Tap a row, then press a button or pull a trigger on your controller to assign it. Only L2 and R2 follow how far a trigger is pulled. Each kind of controller keeps its own button mapping.")
            ForEach(ps2Buttons) { btn in
                mappingRow(btn, mapping: mapping)
            }
            NumberRow(.pressureModifier, value: Bindable(settings.controller).pressureModifier,
                      settings: settings)
                .settingsRow("settings.game-controller.pressure-modifier")
            ConfirmedSettingsResetButton(
                settings.localized("Reset Button Mapping"),
                confirmationTitle: settings.localized("Reset Controller Mapping?"),
                confirmationMessage: controller.map {
                    settings.localized(format: "Only for %@. Other controllers keep their own mapping.", $0)
                } ?? settings.localized("This restores every controller button mapping to its default assignment."),
                completionMessage: settings.localized("Defaults Restored"),
                controllerTargetID: "settings.game-controller.reset"
            ) {
                if let controller {
                    ARMSX2Bridge.resetButtonMapping(for: controller)
                } else {
                    ARMSX2Bridge.resetButtonMappings()
                }
                mappingVersion += 1
            }
        }
    }

    /// The persisted value predates the 0...200% presentation and stores the
    /// actual gain divided by two. Keep that representation so existing 50%
    /// installs remain full-strength, while the UI correctly calls it 100%.
    private var uiRumbleStrengthDisplayBinding: Binding<Float> {
        Binding(
            get: { settings.controller.uiRumbleStrength * 2 },
            set: { settings.controller.uiRumbleStrength = min(max($0 / 2, 0), 1) }
        )
    }

    @ViewBuilder
    private func linkedPaneRow(_ pane: SettingsPane, id: String, line: String, value: String? = nil) -> some View {
        if presentsLinkedPanesModally {
            SettingsButton(pane.title, id: id, icon: pane.icon, line: value ?? line) {
                presentedPane = pane
            }
        } else {
            SettingsLink(pane, id: id, line: line, value: value, icon: pane.icon)
        }
    }

    @ViewBuilder
    private func mappingRow(_ btn: PS2Button, mapping: [Int: Int]) -> some View {
        let isCapturing = capturingIndex == btn.id
        let currentSDL = mapping[btn.id] ?? -1
        let shared = currentSDL < 0 ? [] : ps2Buttons
            .filter { $0.id != btn.id && mapping[$0.id] == currentSDL }
            .map { settings.localized($0.name) }

        Button {
            toggleCapture(for: btn.id)
        } label: {
            HStack {
                // Left: assigned controller button (prominent)
                if isCapturing {
                    Text(settings.localized("Press a button..."))
                        .font(.body)
                        .fontWeight(.medium)
                        .foregroundStyle(.orange)
                } else {
                    VStack(alignment: .leading, spacing: 2) {
                        Text(settings.localized(sdlButtonName(currentSDL)))
                            .font(.body)
                            .controllerFocusedTextColor()
                        if !shared.isEmpty {
                            Text(String(format: settings.localized("Also set for %@"), shared.joined(separator: ", ")))
                                .font(.caption)
                                .foregroundStyle(.orange)
                        }
                    }
                }
                Spacer()
                // Right: PS2 function name (secondary)
                Text(settings.localized(btn.name))
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
            .id(mappingVersion)
        }
        .controllerAccessibilityActionTarget(
            id: "settings.game-controller.mapping.\(btn.id)",
            label: settings.localized(btn.name)
        ) {
            toggleCapture(for: btn.id)
        }
#if ARMSX2_PS2_MODE
        .ps2Details("Tap a row, then press a button.",
                    value: isCapturing ? "Press a button..." : sdlButtonName(currentSDL))
#endif
        .settingsRowBackground(
            rowID: "settings.game-controller.mapping.\(btn.id)", isCapturing: isCapturing
        )
        .disabled(controllers.isEmpty)
        .opacity(controllers.isEmpty ? 0.5 : 1)
    }

    private func toggleCapture(for ps2Index: Int) {
        if capturingIndex == ps2Index {
            stopCapture()
        } else {
            startCapture(for: ps2Index)
        }
    }

    private func startCapture(for ps2Index: Int) {
        guard let controller = mappedController else { return }
        capturingIndex = ps2Index
        controllerInput?.isMappingButton = true
        ARMSX2Bridge.startButtonCapture(for: controller)
        pollTimer?.invalidate()
        // Until then the controller cannot steer the page, and it may have no button left to press.
        let deadline = Date.now.addingTimeInterval(10)
        pollTimer = Timer.scheduledTimer(withTimeInterval: 0.05, repeats: true) { _ in
            ARMSX2Bridge.pollGamepadForCapture()
            let captured = ARMSX2Bridge.capturedButton()
            if captured >= 0 {
                ARMSX2Bridge.setButtonMapping(Int32(ps2Index), toSDLButton: captured, for: controller)
            }
            if captured >= 0 || Date.now > deadline {
                Task { @MainActor in
                    stopCapture()
                    mappingVersion += 1
                }
            }
        }
    }

    private func stopCapture() {
        pollTimer?.invalidate()
        pollTimer = nil
        capturingIndex = nil
        controllerInput?.isMappingButton = false
        ARMSX2Bridge.stopButtonCapture()
        controllers = ARMSX2Bridge.connectedGamepads()
    }
}

private struct GamepadLinkedSettingsSheet: View {
    private static let doneControllerTargetID =
        "per-game.game-controller.linked.done"

    let pane: SettingsPane

    @Environment(\.dismiss) private var dismiss
    @Environment(\.menuControllerInputRouter) private var controllerInput
    @State private var settings = SettingsStore.shared

    private var controllerTargetOrder: [String] {
        let contentOrder: [String]
        switch pane {
        case .localMultiplayer:
            contentOrder = LocalMultiplayerSettingsView.controllerTargetOrder
        case .controllerMacros:
            contentOrder = ControllerMacrosSettingsView.controllerTargetOrder
        default:
            contentOrder = []
        }
        return contentOrder + [Self.doneControllerTargetID]
    }

    var body: some View {
        NavigationStack {
            Group {
                switch pane {
                case .localMultiplayer:
                    LocalMultiplayerSettingsView()
                case .controllerMacros:
                    ControllerMacrosSettingsView()
                default:
                    EmptyView()
                }
            }
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button(settings.localized("Done")) {
                        close()
                    }
                    .controllerAccessibilityActionTarget(
                        id: Self.doneControllerTargetID,
                        label: settings.localized("Done"),
                        activationFeedback: .silent,
                        action: close
                    )
                }
            }
        }
        .controllerAccessibilityTargetOrder(controllerTargetOrder)
        .background {
            ControllerRightStickScrollTarget(
                controllerInput: controllerInput,
                axes: .vertical,
                priority: 320,
                isEnabled: true,
                searchesNearbyScrollViews: true
            )
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .allowsHitTesting(false)
        }
        .controllerAccessibilityNavigation(
            controllerInput: controllerInput,
            scopeKey: "per-game.game-controller.linked.\(pane.rawValue)",
            priority: 320,
            orbStyle: .plain,
            onBack: {
                close()
                return true
            },
            onContextMenu: SettingsNavigator.shared.showFocusedInfo,
            usesExplicitTargetGeometryOnly: true,
            preservesFocusDuringRightStickScrolling: false,
            focusScrollBehavior: .maintainWithinViewport,
            focusTopAlignmentMargin: 84,
            focusBottomAlignmentMargin: 84,
            preferredInitialFocusLabel: controllerTargetOrder.first
        )
    }

    private func close() {
        MenuAudioPackManager.shared.playEvent(.return)
        dismiss()
    }
}

struct ControllerMacrosSettingsView: View {
    static var controllerTargetOrder: [String] {
        ControllerMacroAction.allCases.flatMap { action in
            [
                "controller.macros.\(action.rawValue).first",
                "controller.macros.\(action.rawValue).second",
            ]
        } + ["controller.macros.reset"]
    }

    @State private var settings = SettingsStore.shared

    var body: some View {
        SettingsForm(order: Self.controllerTargetOrder) {
            ForEach(ControllerMacroAction.allCases) { action in
                SettingsGroup(action.title, note: action.detail) {
                    SettingsPicker("First Button", id: "controller.macros.\(action.rawValue).first",
                                   selection: buttonBinding(for: action, first: true),
                                   options: ControllerMacroButton.allCases.map { ($0, $0.title) },
                                   info: "The first button of the shortcut. Hold it and press the second right after.",
                                   default: action.defaultBinding.first)
                    SettingsPicker("Second Button", id: "controller.macros.\(action.rawValue).second",
                                   selection: buttonBinding(for: action, first: false),
                                   options: ControllerMacroButton.allCases.map { ($0, $0.title) },
                                   info: "The second button of the shortcut. Press it together with the first.",
                                   default: action.defaultBinding.second)
                }
            }

            SettingsGroup {
                ConfirmedSettingsResetButton(
                    settings.localized("Reset Controller Shortcuts"),
                    confirmationTitle: settings.localized("Reset Controller Shortcuts?"),
                    confirmationMessage: settings.localized("This restores all controller shortcuts to their default button combinations."),
                    completionMessage: settings.localized("Defaults Restored"),
                    controllerTargetID: "controller.macros.reset"
                ) {
                    settings.controller.resetControllerMacros()
                }
            }
        }
        .navigationTitle(settings.localized("Controller Shortcuts"))
        .navigationBarTitleDisplayMode(.inline)
    }

    private func buttonBinding(
        for action: ControllerMacroAction,
        first: Bool
    ) -> Binding<ControllerMacroButton> {
        Binding(
            get: {
                let binding = settings.controller.controllerMacroBinding(for: action)
                return first ? binding.first : binding.second
            },
            set: { selected in
                let current = settings.controller.controllerMacroBinding(for: action)
                let updated: ControllerMacroBinding
                if first {
                    updated = ControllerMacroBinding(
                        first: selected,
                        second: selected == current.second
                            ? current.first
                            : current.second
                    )
                } else {
                    updated = ControllerMacroBinding(
                        first: selected == current.first
                            ? current.second
                            : current.first,
                        second: selected
                    )
                }
                settings.controller.setControllerMacroBinding(updated, for: action)
            }
        )
    }
}

struct LocalMultiplayerSettingsView: View {
    static let controllerTargetOrder = [
        "settings.local-multiplayer.multitap-mode",
    ]

    @State private var settings = SettingsStore.shared

    var body: some View {
        SettingsForm(order: Self.controllerTargetOrder) {
            SettingsGroup("Multitap", note: "Restart the game to apply.") {
                SettingsPicker(
                    "Multitap Mode", id: "settings.local-multiplayer.multitap-mode",
                    selection: Bindable(settings.controller).controllerMultitapMode,
                    options: multitapModes,
                    line: "Auto turns multitap on for 3 or more controllers.",
                    info: "Disabled maps controllers 1-2 to normal PS2 ports. Port 1 Multitap maps controllers 1-4 to 1A/1B/1C/1D. Port 2 Multitap keeps controller 1 on Port 1 and maps controllers 2-4 to Port 2 multitap slots.",
                    default: 0
                )
                HStack {
                    Text(settings.localized("Current Mode"))
                    Spacer()
                    Text(settings.localized(multitapModeTitle(settings.controller.controllerMultitapMode)))
                        .foregroundStyle(.secondary)
                }
            }
        }
        .navigationTitle(settings.localized("Local Multiplayer"))
        .navigationBarTitleDisplayMode(.inline)
    }
}
