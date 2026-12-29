// PadShortcutButton.swift — the touch pad's own round buttons, for commands and what the player made
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct PadShortcutButton: View {
    let shortcut: PadShortcut
    let position: PadGroupPosition
    let run: (PadShortcut) -> Void

    var body: some View {
        PadIconButton(symbol: shortcut.symbol, name: SettingsStore.shared.localized(shortcut.title), position: position) { down in
            if down { run(shortcut) }
        }
    }
}

struct PadCustomButtonView: View {
    let button: PadCustomButton
    let position: PadGroupPosition
    @State private var playing = false
    @State private var touch: PadMacroTouch?

    var body: some View {
        PadIconButton(symbol: button.symbol, name: button.name, position: position, lit: playing) { down in
            switch button.action {
            case .rapidFire(let fire): press(fire, down)
            case .macros(let trigger):
                if touch?.trigger != trigger { touch = PadMacroTouch(trigger, play: play, release: stop) }
                touch?.changed(down)
            }
        }
        // It ends by itself, and pausing the game ends it too.
        .task(id: playing) {
            while playing, !Task.isCancelled {
                try? await Task.sleep(for: .milliseconds(100))
                playing = ARMSX2Bridge.padMacroTime(button.id) >= 0
            }
        }
        .onAppear { playing = ARMSX2Bridge.padMacroTime(button.id) >= 0 }
    }

    private func press(_ fire: PadRapidFire, _ down: Bool) {
        switch (down, fire.mode) {
        case (true, .toggle) where playing, (false, .hold): stop()
        case (true, _): start(fire.phases, repeats: fire.mode == .count ? fire.count : 0)
        case (false, _): break
        }
    }

    private func play(_ id: UUID, held: Bool) {
        guard let macro = PadMacroLibrary.shared[id] else { return }
        // A short one starts over, so quick taps all count.
        if playing, !held, macro.ms > 3000 { return stop() }
        let looping = held && (touch?.trigger.repeatsWhileHeld ?? false)
        start(macro.phases(looping: looping), repeats: looping ? 0 : 1)
    }

    private func start(_ phases: [ARMSX2PadMacroPhase], repeats: Int) {
        playing = EmulatorBridge.shared.startMacro(button.id, phases: phases, repeats: repeats)
    }

    private func stop() {
        ARMSX2Bridge.stopPadMacro(button.id)
        playing = false
    }
}

private struct PadIconButton: View {
    let symbol: String
    let name: String
    let position: PadGroupPosition
    var lit = false
    let press: (Bool) -> Void
    @State private var pressed = false
    @Environment(\.padOpacity) private var padOpacity
    @Environment(\.padSkinDescriptor) private var descriptor
    @Environment(\.uiAccentColour) private var accent

    var body: some View {
        let width = 36 * position.scaleX, height = 36 * position.scaleY
        UIKitPadPressSurface(onPress: changed) {
            ZStack {
                // The skin's own stick knob, so the button fits every skin.
                if let knob = ControllerAsset.image(
                    named: ControllerAsset.analogStickFileName(isLeft: true, descriptor: descriptor), descriptor: descriptor
                ) {
                    Image(uiImage: knob).resizable()
                } else {
                    Ellipse().fill(.thinMaterial)
                }
                if lit { Ellipse().strokeBorder(accent, lineWidth: 2) }
                Image(systemName: symbol)
                    .font(.system(size: min(width, height) * 0.4, weight: .bold))
                    .foregroundStyle(.white)
                    .shadow(color: .black, radius: 1.5, y: 0.5)
            }
            .frame(width: width, height: height)
            .scaleEffect(pressed ? 0.91 : 1)
        }
        .frame(
            width: PadLayoutMetrics.touchLength(baseLength: 36, hitScale: position.hitScaleX),
            height: PadLayoutMetrics.touchLength(baseLength: 36, hitScale: position.hitScaleY)
        )
        .opacity((lit ? 1 : padOpacity) * Double(position.opacity))
        .accessibilityElement(children: .ignore)
        .accessibilityLabel(Text(name))
        .accessibilityAddTraits(.isButton)
        .accessibilityAction {
            press(true)
            press(false)
        }
    }

    private func changed(_ down: Bool) {
        pressed = down
        if down, SettingsStore.shared.controller.hapticFeedback { GameEventHaptics.shared.light.impactOccurred() }
        press(down)
    }
}
