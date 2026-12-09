// VirtualPadThumbstickSections.swift — thumbstick actions, crosshair, stick feel and gyroscope
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct VirtualPadThumbstickSections: View {
    @State private var settings = SettingsStore.shared
    @State private var dynamicSettings = SettingsStore.shared.dynamicThumbsticks

    static func order(_ dynamic: SettingsStore.DynamicThumbsticks) -> [String] {
        let prefix = "settings.virtual-pad."
        var order: [String] = []
        let actions = { (side: String, enabled: Bool) in
            let id = prefix + side + "-actions"
            return [id] + (enabled ? [id + "/aim", id + "/fire", id + "/holdFire"] : [])
        }
        if dynamic.dynamicThumbsticks { order += actions("left", dynamic.leftThumbstickActionsEnabled) }
        if dynamic.swipeCamera || dynamic.dynamicThumbsticks {
            order += actions("right", dynamic.rightThumbstickActionsEnabled)
        }
        order.append(prefix + "crosshair")
        if dynamic.dynamicCrosshairEnabled {
            if dynamic.swipeCamera {
                order.append(prefix + "crosshair-swipe")
                if dynamic.showCrosshairWhileHoldingSwipe { order.append(prefix + "crosshair-delay") }
            }
            order += ["crosshair-size", "crosshair-opacity", "crosshair-type", "crosshair-animation"].map { prefix + $0 }
        }
        if dynamic.dynamicThumbsticks {
            order += ["stick-radius", "stick-dead-zone", "stick-opacity", "base-opacity", "trail-opacity",
                      "activation-haptics"].map { prefix + $0 }
        }
        if dynamic.gyroscopeCamera {
            order += ["gyro-sensitivity", "gyro-acceleration", "gyro-smoothing", "gyro-dead-zone", "gyro-maximum-rate",
                      "gyro-invert-horizontal", "gyro-invert-vertical"].map { prefix + $0 }
        }
        return order
    }

    var body: some View {
        if dynamicSettings.dynamicThumbsticks {
            actionButtonsSection(
                title: "Action Buttons Left Thumbstick",
                toggleTitle: "Dynamic Actions in Left Thumbstick",
                id: "settings.virtual-pad.left-actions",
                isEnabled: $dynamicSettings.leftThumbstickActionsEnabled,
                aim: $dynamicSettings.leftAimButton,
                fire: $dynamicSettings.leftFireButton,
                holdFire: $dynamicSettings.leftHoldFireButton
            )
        }

        if dynamicSettings.swipeCamera || dynamicSettings.dynamicThumbsticks {
            actionButtonsSection(
                title: "Action Buttons Right Thumbstick",
                toggleTitle: "Dynamic Actions in Right Thumbstick",
                id: "settings.virtual-pad.right-actions",
                isEnabled: $dynamicSettings.rightThumbstickActionsEnabled,
                aim: $dynamicSettings.rightAimButton,
                fire: $dynamicSettings.rightFireButton,
                holdFire: $dynamicSettings.rightHoldFireButton
            )
        }

        crosshairSection
        if dynamicSettings.dynamicThumbsticks { feelSection }
        if dynamicSettings.gyroscopeCamera { gyroSection }
    }

    private var crosshairSection: some View {
        SettingsGroup("Dynamic Crosshair") {
            SettingsToggle(
                "Dynamic Aiming Crosshair", id: "settings.virtual-pad.crosshair",
                isOn: $dynamicSettings.dynamicCrosshairEnabled,
                info: "The crosshair appears while Aim Mode is active and can remain visible while holding Swipe Camera. The hide delay controls how long it stays after the swipe ends. Every animation follows live swipe, thumbstick, and gyroscope direction and speed, then reacts separately to single shots and automatic fire.",
                default: false
            )
            if dynamicSettings.dynamicCrosshairEnabled {
                if dynamicSettings.swipeCamera {
                    SettingsToggle("Show Crosshair While Holding Swipe", id: "settings.virtual-pad.crosshair-swipe",
                                   isOn: $dynamicSettings.showCrosshairWhileHoldingSwipe,
                                   info: "Shows the crosshair while you hold a swipe, not only in Aim Mode.",
                                   default: false)
                    if dynamicSettings.showCrosshairWhileHoldingSwipe {
                        DynamicControlSlider(
                            title: "Crosshair Hide Delay", id: "settings.virtual-pad.crosshair-delay",
                            value: $dynamicSettings.swipeCrosshairHideDelay,
                            range: 0...3, step: 0.1, format: .seconds, defaultValue: 0.5,
                            info: "How long the crosshair stays after the swipe ends."
                        )
                    }
                }

                DynamicControlSlider(
                    title: "Crosshair Size", id: "settings.virtual-pad.crosshair-size",
                    value: $dynamicSettings.dynamicCrosshairSize,
                    range: 12...120, step: 1, format: .points, defaultValue: 32,
                    info: "How big the crosshair is."
                )
                DynamicControlSlider(
                    title: "Crosshair Opacity", id: "settings.virtual-pad.crosshair-opacity",
                    value: $dynamicSettings.dynamicCrosshairOpacity,
                    range: 0.10...1, step: 0.05, format: .unitPercent, defaultValue: 0.70,
                    info: "How see-through the crosshair is."
                )
                SettingsPicker("Crosshair Type", id: "settings.virtual-pad.crosshair-type",
                               selection: $dynamicSettings.dynamicCrosshairType,
                               options: DynamicCrosshairType.allCases.map { ($0, $0.title) },
                               info: "The shape of the crosshair.",
                               default: .fourBoxes)
                SettingsPicker("Crosshair Animation", id: "settings.virtual-pad.crosshair-animation",
                               selection: $dynamicSettings.dynamicCrosshairAnimation,
                               options: DynamicCrosshairAnimation.allCases.map { ($0, $0.title) },
                               info: "How the crosshair moves when you aim and fire.",
                               default: .reactive)
            }
        }
    }

    private var feelSection: some View {
        SettingsGroup("Dynamic Thumbstick Feel") {
            DynamicControlSlider(
                title: "Maximum Radius", id: "settings.virtual-pad.stick-radius",
                value: $dynamicSettings.thumbstickRadius,
                range: 40...60, step: 1, format: .points, defaultValue: 52,
                info: "The compact base stays at the initial touch point. Dead zone begins at 0% and progressively reaches the selected value as the stick moves outward. Analog output saturates at the selected radius while the nub and seven-dot trail continue following overdrag."
            )
            DynamicControlSlider(
                title: "Dead Zone", id: "settings.virtual-pad.stick-dead-zone",
                value: $dynamicSettings.deadZone,
                range: 0...0.25, step: 0.01, format: .unitPercent, defaultValue: 0.08,
                info: "How much stick movement is ignored, so a resting thumb does not move your character."
            )
            DynamicControlSlider(
                title: "Thumbstick Opacity", id: "settings.virtual-pad.stick-opacity",
                value: $dynamicSettings.thumbstickOpacity,
                range: 0...1, step: 0.01, format: .unitPercent, defaultValue: 0.72,
                info: "How see-through the floating stick is."
            )
            DynamicControlSlider(
                title: "Base Opacity", id: "settings.virtual-pad.base-opacity",
                value: $dynamicSettings.baseOpacity,
                range: 0...1, step: 0.01, format: .unitPercent, defaultValue: 0.20,
                info: "How see-through the circle under the stick is."
            )
            DynamicControlSlider(
                title: "Trail Opacity", id: "settings.virtual-pad.trail-opacity",
                value: $dynamicSettings.trailOpacity,
                range: 0...1, step: 0.01, format: .unitPercent, defaultValue: 0.10,
                info: "How see-through the dots between the stick and its base are."
            )
            SettingsToggle("Activation Haptics", id: "settings.virtual-pad.activation-haptics",
                           isOn: $dynamicSettings.activationHaptics,
                           info: "A short tap from the phone when a floating stick appears.",
                           default: true)
        }
    }

    private var gyroSection: some View {
        SettingsGroup("Gyroscope") {
            DynamicControlSlider(
                title: "Gyro Sensitivity", id: "settings.virtual-pad.gyro-sensitivity",
                value: $dynamicSettings.gyroSensitivity,
                range: 0.5...4.0, step: 0.1, format: .multiplier.decimals(1), defaultValue: 1.5,
                info: "Gyroscope input is active only while the virtual controller is on screen. If the sensor is unavailable, the selected touch camera continues working normally."
            )
            DynamicControlSlider(
                title: "Gyro Acceleration", id: "settings.virtual-pad.gyro-acceleration",
                value: $dynamicSettings.gyroAcceleration,
                range: 0...2, step: 0.05, format: .unitPercent, defaultValue: 0.35,
                info: "Turns faster when you tilt the phone quickly. 0 keeps the speed even."
            )
            DynamicControlSlider(
                title: "Gyro Smoothing", id: "settings.virtual-pad.gyro-smoothing",
                value: $dynamicSettings.gyroSmoothing,
                range: 0...0.95, step: 0.05, format: .unitPercent, defaultValue: 0.72,
                info: "Evens out small shakes in the tilt. Higher is smoother but reacts later."
            )
            DynamicControlSlider(
                title: "Gyro Dead Zone", id: "settings.virtual-pad.gyro-dead-zone",
                value: $dynamicSettings.gyroDeadZone,
                range: 0...0.25, step: 0.01, format: .radiansPerSecond, defaultValue: 0.03,
                info: "Tilts smaller than this are ignored, so a steady hand keeps the camera still."
            )
            DynamicControlSlider(
                title: "Maximum Gyro Rate", id: "settings.virtual-pad.gyro-maximum-rate",
                value: $dynamicSettings.gyroMaximumRate,
                range: 1...12, step: 0.5, format: .radiansPerSecond.decimals(1), defaultValue: 6,
                info: "The fastest the camera can turn from tilting."
            )
            SettingsToggle("Invert Gyro Horizontal", id: "settings.virtual-pad.gyro-invert-horizontal",
                           isOn: $dynamicSettings.invertGyroHorizontal,
                           info: "Turning the phone left turns the camera right.",
                           default: false)
            SettingsToggle("Invert Gyro Vertical", id: "settings.virtual-pad.gyro-invert-vertical",
                           isOn: $dynamicSettings.invertGyroVertical,
                           info: "Tilting the phone up moves the camera down.",
                           default: false)
        }
    }

    private func actionButtonsSection(
        title: String,
        toggleTitle: String,
        id: String,
        isEnabled: Binding<Bool>,
        aim: Binding<VirtualPadActionButton>,
        fire: Binding<VirtualPadActionButton>,
        holdFire: Binding<VirtualPadActionButton>
    ) -> some View {
        SettingsGroup(title) {
            SettingsToggle(toggleTitle, id: id, isOn: isEnabled,
                           info: "Turns this stick into aim and fire controls: hold it to aim, tap it to fire, tap it quickly to keep firing. Pick the buttons below.",
                           default: false)
            if isEnabled.wrappedValue {
                let options = VirtualPadActionButton.allCases.map { (id: $0, title: $0.title) }
                SettingsPicker("Aim (Hold Thumbstick)", id: id + "/aim", selection: aim,
                               options: options,
                               info: "The button held while you hold the stick.",
                               default: .rightShoulder)
                SettingsPicker("Fire (Tap Thumbstick)", id: id + "/fire", selection: fire,
                               options: options,
                               info: "The button pressed when you tap the stick.",
                               default: .faceLeft)
                SettingsPicker("Hold Fire (Fast Tap Thumbstick)", id: id + "/holdFire", selection: holdFire,
                               options: options,
                               info: "The button held while you tap the stick quickly in a row.",
                               default: .faceLeft)
            }
        }
    }
}
