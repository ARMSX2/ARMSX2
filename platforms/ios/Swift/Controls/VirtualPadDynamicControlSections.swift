// VirtualPadDynamicControlSections.swift — dynamic control presets, thumbsticks and sensitivity
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct VirtualPadDynamicControlSections: View {
    @State private var settings = SettingsStore.shared
    @State private var dynamicSettings = SettingsStore.shared.dynamicThumbsticks

    private static func presetID(_ preset: BuiltInDynamicControlPreset) -> String {
        "settings.virtual-pad.preset.\(preset.rawValue)"
    }

    static func order(_ dynamic: SettingsStore.DynamicThumbsticks) -> [String] {
        var order = BuiltInDynamicControlPreset.allCases.map(presetID)
        order += ["legacy-sticks", "dynamic-sticks", "swipe-camera", "gyro-camera", "left-instant-deadzone"]
            .map { "settings.virtual-pad." + $0 }
        if dynamic.leftInstantDeadzoneEnabled { order.append("settings.virtual-pad.left-negative-deadzone") }
        order.append("settings.virtual-pad.right-instant-deadzone")
        if dynamic.rightInstantDeadzoneEnabled { order.append("settings.virtual-pad.right-negative-deadzone") }
        order += ["settings.virtual-pad.left-area", "settings.virtual-pad.right-area"]
        if dynamic.swipeCamera {
            order.append("settings.virtual-pad.convert-swipe")
            if dynamic.convertSwipeToDynamicJoystick {
                order += ["settings.virtual-pad.convert-threshold", "settings.virtual-pad.pull-back"]
            }
        }
        order += ["settings.virtual-pad.movement-sensitivity", "settings.virtual-pad.look-sensitivity"]
        if dynamic.swipeCamera {
            order += profileOrder("swipe", hasToggle: false, enabled: true)
            order += profileOrder("aim", hasToggle: true, enabled: dynamic.swipeSensitivityWhileAimingEnabled)
            order += profileOrder("no-aim", hasToggle: true, enabled: dynamic.swipeSensitivityWhileNotAimingEnabled)
        }
        return order
    }

    private static func profileOrder(_ name: String, hasToggle: Bool, enabled: Bool) -> [String] {
        let id = "settings.virtual-pad.sensitivity.\(name)"
        return (hasToggle ? [id] : []) + (enabled ? [id + "/value", id + "/horizontal", id + "/vertical"] : [])
    }

    var body: some View {
        SettingsGroup("Dynamic Control Presets") {
            ForEach(BuiltInDynamicControlPreset.allCases) { preset in
                SettingsButton(
                    preset.rawValue, id: Self.presetID(preset),
                    icon: preset.isActive(settings: dynamicSettings) ? "checkmark.circle.fill" : "circle",
                    line: preset.summary
                ) {
                    ask(preset)
                }
            }
        }

        SettingsGroup {
            SettingsToggle(
                "Legacy Thumbsticks", id: "settings.virtual-pad.legacy-sticks",
                isOn: Binding(
                    get: { dynamicSettings.legacyThumbsticks },
                    set: {
                        dynamicSettings.setLegacyThumbsticks($0)
                        PadLayoutPresetStore.shared.followGlobalStickMode()
                    }
                ),
                line: "Sticks stay in place.",
                info: "Legacy and Dynamic Thumbsticks are mutually exclusive. Dynamic Thumbsticks makes both sticks float in layouts that don't set their own; set each stick in Edit Layout. Swipe Camera uses the right stick's zone, while Gyroscope Camera augments the active right-side control.",
                default: true
            )
            SettingsToggle(
                "Dynamic Thumbsticks", id: "settings.virtual-pad.dynamic-sticks",
                isOn: Binding(
                    get: { dynamicSettings.dynamicThumbsticks },
                    set: {
                        dynamicSettings.setDynamicThumbsticks($0)
                        PadLayoutPresetStore.shared.followGlobalStickMode()
                    }
                ),
                line: "Sticks appear where you touch.",
                info: "Each stick appears where your thumb lands instead of in a fixed spot. A layout can set this for each stick in Edit Layout.",
                default: false
            )
            SettingsToggle("Swipe Camera", id: "settings.virtual-pad.swipe-camera",
                           isOn: $dynamicSettings.swipeCamera,
                           line: "Swipe on the right to look around.",
                           info: "Swiping on the right half of the screen moves the camera, as the right stick does. The settings below set how it responds.",
                           default: false)
            SettingsToggle("Gyroscope Camera", id: "settings.virtual-pad.gyro-camera",
                           isOn: $dynamicSettings.gyroscopeCamera,
                           line: "Tilt the phone to look around.",
                           info: "Tilting the phone moves the camera, as the right stick does. Works only while the on-screen controls are shown.",
                           default: false)
        }

        instantSection
        sensitivitySection
    }

    private var instantSection: some View {
        SettingsGroup("Instant Movement & Aiming") {
            SettingsToggle(
                "Left Thumbstick Instant Deadzone", id: "settings.virtual-pad.left-instant-deadzone",
                isOn: $dynamicSettings.leftInstantDeadzoneEnabled,
                info: "Instant deadzones add the selected minimum output only after real movement, while preserving the progressive Dynamic Thumbstick deadzone.",
                default: false
            )
            if dynamicSettings.leftInstantDeadzoneEnabled {
                DynamicControlSlider(
                    title: "Left Negative Deadzone", id: "settings.virtual-pad.left-negative-deadzone",
                    value: $dynamicSettings.leftNegativeDeadzone,
                    range: -0.25...0, step: 0.01, format: .unitPercent, defaultValue: -0.08,
                    info: "How far the stick jumps once it leaves the dead zone. Further below 0% gives a bigger jump."
                )
            }

            SettingsToggle(
                "Right Thumbstick Instant Deadzone", id: "settings.virtual-pad.right-instant-deadzone",
                isOn: $dynamicSettings.rightInstantDeadzoneEnabled,
                info: "Instant deadzones add the selected minimum output only after real movement, while preserving the progressive Dynamic Thumbstick deadzone.",
                default: false
            )
            if dynamicSettings.rightInstantDeadzoneEnabled {
                DynamicControlSlider(
                    title: "Right Negative Deadzone", id: "settings.virtual-pad.right-negative-deadzone",
                    value: $dynamicSettings.rightNegativeDeadzone,
                    range: -0.25...0, step: 0.01, format: .unitPercent, defaultValue: -0.08,
                    info: "How far the stick jumps once it leaves the dead zone. Further below 0% gives a bigger jump."
                )
            }

            DynamicControlSlider(
                title: "Left Thumbstick Movement Area", id: "settings.virtual-pad.left-area",
                value: $dynamicSettings.leftThumbstickAreaScale,
                range: 1...5, step: 0.25, format: .multiplier, defaultValue: 3,
                info: "Movement areas default to 3× without enlarging the visible controls."
            )
            DynamicControlSlider(
                title: "Right Thumbstick Movement Area", id: "settings.virtual-pad.right-area",
                value: $dynamicSettings.rightThumbstickAreaScale,
                range: 1...5, step: 0.25, format: .multiplier, defaultValue: 3,
                info: "Movement areas default to 3× without enlarging the visible controls."
            )

            if dynamicSettings.swipeCamera {
                SettingsToggle(
                    "Convert Swipe to Dynamic Joystick", id: "settings.virtual-pad.convert-swipe",
                    isOn: $dynamicSettings.convertSwipeToDynamicJoystick,
                    info: "Swipe conversion enters Dynamic Thumbstick mode at the selected outward distance. Pulling back by the selected distance returns to Swipe Camera and temporarily rebases the next outward conversion point until the screen is released.",
                    default: false
                )
                if dynamicSettings.convertSwipeToDynamicJoystick {
                    DynamicControlSlider(
                        title: "Convert Into Dynamic Thumbstick", id: "settings.virtual-pad.convert-threshold",
                        value: Binding(
                            get: { dynamicSettings.convertIntoDynamicThumbstickThreshold },
                            set: { dynamicSettings.setConvertIntoDynamicThumbstickThreshold($0) }
                        ),
                        range: 0.01...3, step: 0.01, format: .unitPercent, defaultValue: 1,
                        info: "How far you drag a swipe before it turns into a thumbstick."
                    )
                    DynamicControlSlider(
                        title: "Pulling Back Distance", id: "settings.virtual-pad.pull-back",
                        value: Binding(
                            get: { dynamicSettings.pullingBackDistance },
                            set: { dynamicSettings.setPullingBackDistance($0) }
                        ),
                        range: 0.01...1, step: 0.01, format: .unitPercent, defaultValue: 0.05,
                        info: "How far you drag back toward the start to turn the thumbstick into a swipe again."
                    )
                }
            }
        }
    }

    private var sensitivitySection: some View {
        SettingsGroup("Dynamic Control Sensitivity") {
            DynamicControlSlider(
                title: "Movement Sensitivity", id: "settings.virtual-pad.movement-sensitivity",
                value: $dynamicSettings.movementSensitivity,
                range: 0.33...2.0, step: 0.01, format: .unitPercent, defaultValue: 1,
                info: "How strongly the left stick responds. Higher reaches full speed with less movement."
            )
            DynamicControlSlider(
                title: "Look Sensitivity", id: "settings.virtual-pad.look-sensitivity",
                value: $dynamicSettings.lookSensitivity,
                range: 0.43...1.71, step: 0.01, format: .unitPercent, defaultValue: 1,
                info: "How fast the camera turns with the right stick. Higher turns faster."
            )
            if dynamicSettings.swipeCamera {
                DynamicSwipeSensitivityControl(
                    title: "Swipe Sensitivity", id: "settings.virtual-pad.sensitivity.swipe",
                    showsEnableToggle: false,
                    isEnabled: .constant(true),
                    value: $dynamicSettings.swipeSensitivity,
                    horizontalSensitivity: $dynamicSettings.swipeHorizontalSensitivity,
                    verticalSensitivity: $dynamicSettings.swipeVerticalSensitivity,
                    defaultValue: 0.28,
                    info: "Each swipe profile has overall, horizontal, and vertical sensitivity. Disabled aim-state profiles fall back to Swipe Sensitivity."
                )
                DynamicSwipeSensitivityControl(
                    title: "Sensitivity While on Aim Mode", id: "settings.virtual-pad.sensitivity.aim",
                    showsEnableToggle: true,
                    isEnabled: $dynamicSettings.swipeSensitivityWhileAimingEnabled,
                    value: $dynamicSettings.swipeSensitivityWhileAiming,
                    horizontalSensitivity: $dynamicSettings.swipeHorizontalSensitivityWhileAiming,
                    verticalSensitivity: $dynamicSettings.swipeVerticalSensitivityWhileAiming,
                    defaultValue: 0.28
                )
                DynamicSwipeSensitivityControl(
                    title: "Sensitivity While Not Aiming", id: "settings.virtual-pad.sensitivity.no-aim",
                    showsEnableToggle: true,
                    isEnabled: $dynamicSettings.swipeSensitivityWhileNotAimingEnabled,
                    value: $dynamicSettings.swipeSensitivityWhileNotAiming,
                    horizontalSensitivity: $dynamicSettings.swipeHorizontalSensitivityWhileNotAiming,
                    verticalSensitivity: $dynamicSettings.swipeVerticalSensitivityWhileNotAiming,
                    defaultValue: 0.46
                )
            }
        }
    }

    private func ask(_ preset: BuiltInDynamicControlPreset) {
        ControllerPrompt.shared.ask(
            String(format: settings.localized("Apply %@?"), settings.localized(preset.rawValue)),
            message: settings.localized(preset.summary) + "\n\n"
                + settings.localized("Your other Virtual Pad settings stay as they are."),
            actions: [
                .cancel,
                .init(title: settings.localized("Apply")) { preset.apply(settings: dynamicSettings) },
            ]
        )
    }
}

/// A NumberRow that always steps.
struct DynamicControlSlider: View {
    let title: String
    let id: String
    @Binding var value: Double
    let range: ClosedRange<Double>
    let step: Double
    /// Always a real format: a finished readout cannot label its bounds or be typed into.
    var format: NumberFormat = .plain
    let defaultValue: Double
    var info: String?

    var body: some View {
        NumberRow(title,
                  value: $value,
                  in: range,
                  format: format,
                  step: step,
                  detents: NumberRow.stops(in: range, step: step),
                  default: defaultValue,
                  settings: SettingsStore.shared)
            .settingsRow(id, info: info)
    }
}

private struct DynamicSwipeSensitivityControl: View {
    let title: String
    let id: String
    let showsEnableToggle: Bool
    @Binding var isEnabled: Bool
    @Binding var value: Double
    @Binding var horizontalSensitivity: Double
    @Binding var verticalSensitivity: Double
    let defaultValue: Double
    var info: String?

    var body: some View {
        if showsEnableToggle {
            SettingsToggle(title, id: id, isOn: $isEnabled, default: true)
        }
        if isEnabled {
            // Under its own switch the row is just the amount, not the same words twice.
            DynamicControlSlider(
                title: showsEnableToggle ? "Sensitivity" : title, id: id + "/value",
                value: $value,
                range: 0.08...0.75, step: 0.01, format: .degreesPerPoint,
                defaultValue: defaultValue, info: info
            )
            DynamicControlSlider(
                title: "Horizontal Swipe Sensitivity", id: id + "/horizontal",
                value: $horizontalSensitivity,
                range: 0.25...2, step: 0.01, format: .unitPercent, defaultValue: 1,
                info: "How fast a sideways swipe turns the camera, on top of the overall sensitivity."
            )
            DynamicControlSlider(
                title: "Vertical Swipe Sensitivity", id: id + "/vertical",
                value: $verticalSensitivity,
                range: 0.25...2, step: 0.01, format: .unitPercent, defaultValue: 1,
                info: "How fast an up or down swipe moves the camera, on top of the overall sensitivity."
            )
        }
    }
}
