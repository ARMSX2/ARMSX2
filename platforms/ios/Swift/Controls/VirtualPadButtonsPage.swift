// VirtualPadButtonsPage.swift — touch buttons, sticks and phone rumble
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct VirtualPadButtonsPage: View {
    @State private var settings = SettingsStore.shared

    private static let order = [
        "settings.virtual-pad.dpad-diagonals",
        "settings.virtual-pad.combo-zones",
        "settings.virtual-pad.stick-size",
        "settings.virtual-pad.invert-left-horizontal",
        "settings.virtual-pad.invert-left-vertical",
        "settings.virtual-pad.invert-right-horizontal",
        "settings.virtual-pad.invert-right-vertical",
        "settings.virtual-pad.phone-rumble",
        "settings.virtual-pad.longer-rumble",
    ]

    var body: some View {
        SettingsForm(order: Self.order) {
            SettingsGroup("Buttons and Sticks") {
                SettingsToggle("D-pad Diagonals", id: "settings.virtual-pad.dpad-diagonals",
                               isOn: Bindable(settings.controller).dpadDiagonalsEnabled,
                               line: "Slide one finger for diagonals.",
                               info: "Allows one-finger diagonal and quarter-circle motions on the virtual D-pad.",
                               default: true)
                SettingsToggle("Face Button Combo Zones", id: "settings.virtual-pad.combo-zones",
                               isOn: Bindable(settings.controller).faceComboZonesEnabled,
                               line: "Press between two buttons to get both.",
                               info: "Touching the gap between two face buttons presses both, for moves that need two buttons at once.",
                               default: true)
                NumberRow(.analogStickSize, value: Bindable(settings.controller).analogStickScale, settings: settings)
                    .settingsRow("settings.virtual-pad.stick-size",
                                 info: "How big the on-screen sticks are. Bigger is easier to hit but covers more of the game.")
            }

            SettingsGroup("Stick Inversion") {
                SettingsToggle("Invert Left Horizontal", id: "settings.virtual-pad.invert-left-horizontal",
                               isOn: Bindable(settings.controller).invertLeftStickX,
                               info: "Flips the virtual and connected-controller stick axes. Useful for games with fixed inverted camera or flight controls. Per-game overrides are available in the game’s Virtual Pad settings.",
                               default: false)
                SettingsToggle("Invert Left Vertical", id: "settings.virtual-pad.invert-left-vertical",
                               isOn: Bindable(settings.controller).invertLeftStickY, default: false)
                SettingsToggle("Invert Right Horizontal", id: "settings.virtual-pad.invert-right-horizontal",
                               isOn: Bindable(settings.controller).invertRightStickX, default: false)
                SettingsToggle("Invert Right Vertical (Camera)", id: "settings.virtual-pad.invert-right-vertical",
                               isOn: Bindable(settings.controller).invertRightStickY, default: false)
            }

            SettingsGroup("Feedback") {
                NumberRow(.phoneRumbleStrength, value: Bindable(settings.controller).phoneRumbleStrength,
                          settings: settings)
                    .settingsRow("settings.virtual-pad.phone-rumble",
                                 line: "Only when no controller is connected.",
                                 info: "Controls the iPhone Taptic Engine when no controller is connected. 25% preserves the original Core Haptics intensity; 100% applies up to 3x gain, and 0% disables phone rumble. Has no effect on a controller's own motors.")
                SettingsToggle("Increase Duration of Rumble and Interpolation", id: "settings.virtual-pad.longer-rumble",
                               isOn: Bindable(settings.controller).increaseRumbleDurationAndInterpolation,
                               info: "Makes short and weak rumbles on the phone last a little longer and feel stronger, so you notice them. Off plays them exactly as the game sends them.",
                               default: true)
            }
        }
        .navigationTitle(settings.localized("Buttons and Sticks"))
        .navigationBarTitleDisplayMode(.inline)
    }
}
