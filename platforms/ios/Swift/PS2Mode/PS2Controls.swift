// PS2Controls.swift — PS2 Mode's controller mapping, and Controller Preview
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation
import GameController

/// The Game Controller pane's mapping as its own page: each PS2 button with what it is bound to (Cross
/// listens for the button to use, Triangle clears it), Controller Preview, rumble and Multitap.
@MainActor
final class PS2Controls {
    /// The pane's own rows for the same, which this page stands in for.
    static let replaced = "settings.game-controller.mapping."

    private let controller: PS2Controller
    private var settings: SettingsStore { .shared }
    private var binding: Int?
    private var isPreviewing = false

    init(_ controller: PS2Controller) { self.controller = controller }

    func node() -> PS2Node {
        let folder = PS2Folder(.rows) { [self] in
            let controls = settings.controller
            return [
                buttons(), preview(),
                PS2Node(key: "controls.rumble", title: ps2Text("Game Rumble Strength"), kind: .setting(.range(
                    0...200, step: 5, get: { Double(controls.gameRumbleStrength * 100).rounded() },
                    set: { controls.gameRumbleStrength = Float($0 / 100) }, format: { "\(Int($0))%" }
                )), value: { "\(Int((controls.gameRumbleStrength * 100).rounded()))%" }),
                PS2Node(key: "controls.multitap", title: ps2Text("Multitap Mode"), kind: .setting(.choice(
                    labels: multitapModes.map { ps2Text($0.title) },
                    get: { multitapModes.firstIndex { $0.id == controls.controllerMultitapMode } ?? 0 },
                    set: { controls.controllerMultitapMode = multitapModes[$0].id }
                )), value: { ps2Text(multitapModeTitle(controls.controllerMultitapMode)) }, details: ps2Text("Auto turns multitap on for 3 or more controllers.")),
                PS2Node(key: "controls.reset", title: ps2Text("Reset Button Mapping"), kind: .action { [self] in
                    let gamepad = Self.gamepad
                    let scope = gamepad.map { SettingsStore.shared.localized(format: "Only for %@. Other controllers keep their own mapping.", $0) }
                        ?? ps2Text("This restores every controller button mapping to its default assignment.")
                    controller.ask("\(ps2Text("Reset Controller Mapping?"))\n\(scope)") {
                        if let gamepad {
                            ARMSX2Bridge.resetButtonMapping(for: gamepad)
                        } else {
                            ARMSX2Bridge.resetButtonMappings()
                        }
                    }
                }),
            ]
        }
        return PS2Node(key: "controls", title: ps2Text("Controller mapping"), kind: .folder(folder))
    }

    // MARK: Binding a button

    /// The controller used last, whose mapping this page shows and changes.
    private static var gamepad: String? { ARMSX2Bridge.connectedGamepads().first }

    private static func mapped(_ button: Int) -> Int {
        Int(ARMSX2Bridge.getButtonMapping(Int32(button), for: gamepad ?? ""))
    }

    private func buttons() -> PS2Node {
        let folder = PS2Folder(.rows) { [self] in
            [.line("controls.help", ps2Text("Tap an action, then press a physical controller button."), .dim)] + ps2Buttons.map { button in
                PS2Node(
                    key: "controls.bind.\(button.id)", title: ps2Text(button.name),
                    kind: .action { [self] in binding == nil ? bind(button.id) : (binding = nil) },
                    value: { [weak self] in
                        self?.binding == button.id ? ps2Text("Press a button...") : ps2Text(sdlButtonName(Self.mapped(button.id)))
                    },
                    options: [PS2Option(title: ps2Text("Clear")) {
                        if let gamepad = Self.gamepad { ARMSX2Bridge.setButtonMapping(Int32(button.id), toSDLButton: -1, for: gamepad) }
                    }]
                )
            }
        }
        folder.onClose = { [self] in binding = nil }
        return PS2Node(key: "controls.buttons", title: ps2Text("Button Mapping"), kind: .folder(folder))
    }

    /// Binds the next button pressed. The one that opened this is let go of first, and PS2 Mode's menus
    /// see neither. With nothing pressed for ten seconds the controller goes back to them.
    private func bind(_ button: Int) {
        guard let gamepad = Self.gamepad else { return }
        binding = button
        controller.isPadTaken = true
        ARMSX2Bridge.startButtonCapture(for: gamepad)
        Task {
            func pressed() async -> Int32 {
                try? await Task.sleep(for: .milliseconds(50))
                ARMSX2Bridge.pollGamepadForCapture()
                return ARMSX2Bridge.capturedButton()
            }
            /// Nothing held for two looks running.
            func released() async {
                var free = 0, looks = 0
                while free < 2, looks < 60 {
                    free = await pressed() < 0 ? free + 1 : 0
                    looks += 1
                }
            }
            await released()
            let end = ContinuousClock.now + .seconds(10)
            while binding == button, ContinuousClock.now < end {
                let found = await pressed()
                guard found >= 0 else { continue }
                ARMSX2Bridge.setButtonMapping(Int32(button), toSDLButton: found, for: gamepad)
                break
            }
            await released()
            ARMSX2Bridge.stopButtonCapture()
            binding = nil
            controller.isPadTaken = false
        }
    }

    // MARK: Controller Preview

    /// What the controller presses now, through its mapping, and where its sticks and triggers stand.
    /// The page has the controller until B is held for two seconds, which leaves it.
    private func preview() -> PS2Node {
        func row(_ key: String, _ title: String, _ value: @escaping @MainActor (GCExtendedGamepad) -> String) -> PS2Node {
            PS2Node(key: "preview.\(key)", title: title, kind: .action {}, value: { Self.pad.map(value) ?? "-" })
        }
        func stick(_ stick: GCControllerDirectionPad) -> String {
            String(format: "X %+.2f   Y %+.2f", stick.xAxis.value, stick.yAxis.value)
        }
        let folder = PS2Folder(.rows) {
            [
                PS2Node(key: "preview.pad", title: Self.pad?.controller?.vendorName ?? ps2Text("No controller detected."), kind: .action {},
                        value: { Self.pad == nil ? ps2Text("Connect a controller and press a button.") : nil }),
                row("pressed", ps2Text("Pressed")) { pad in
                    let names = ps2Buttons.filter { Self.isPressed(Self.mapped($0.id), on: pad) }.map { ps2Text($0.name) }
                    return names.isEmpty ? ps2Text("None") : names.joined(separator: ", ")
                },
                row("left", ps2Text("Left Stick")) { stick($0.leftThumbstick) },
                row("right", ps2Text("Right Stick")) { stick($0.rightThumbstick) },
                row("triggers", "L2 / R2") { String(format: "%.2f / %.2f", $0.leftTrigger.value, $0.rightTrigger.value) },
                .line("preview.holdB", ps2Text("Hold B (Circle) for two seconds to exit."), .dim),
            ]
        }
        folder.onOpen = { [self] in
            isPreviewing = true
            Task { await watchForExit() }
        }
        folder.onClose = { [self] in isPreviewing = false }
        return PS2Node(key: "controls.preview", title: ps2Text("Controller Preview"), kind: .folder(folder))
    }

    private func watchForExit() async {
        var heldSince: ContinuousClock.Instant?
        while isPreviewing {
            controller.isPadTaken = Self.pad != nil
            try? await Task.sleep(for: .milliseconds(50))
            guard Self.pad?.buttonB.isPressed == true else {
                heldSince = nil
                continue
            }
            let since = heldSince ?? .now
            heldSince = since
            if since.duration(to: .now) >= .seconds(2) { _ = controller.back() }
        }
        // Letting go of B is not a press of Circle in the list under it.
        while Self.pad?.buttonB.isPressed == true { try? await Task.sleep(for: .milliseconds(50)) }
        controller.isPadTaken = false
    }

    static var pad: GCExtendedGamepad? {
        GCController.current?.extendedGamepad ?? GCController.controllers().lazy.compactMap(\.extendedGamepad).first
    }

    /// `button` as SDL numbers them, which is how the mapping is kept.
    private static func isPressed(_ button: Int, on pad: GCExtendedGamepad) -> Bool {
        let input: GCControllerButtonInput? = switch button {
        case 0: pad.buttonA
        case 1: pad.buttonB
        case 2: pad.buttonX
        case 3: pad.buttonY
        case 4: pad.buttonOptions
        case 5: pad.buttonHome
        case 6: pad.buttonMenu
        case 7: pad.leftThumbstickButton
        case 8: pad.rightThumbstickButton
        case 9: pad.leftShoulder
        case 10: pad.rightShoulder
        case 11: pad.dpad.up
        case 12: pad.dpad.down
        case 13: pad.dpad.left
        case 14: pad.dpad.right
        case 100: pad.leftTrigger
        case 101: pad.rightTrigger
        default: nil
        }
        return input?.isPressed == true
    }
}
#endif
