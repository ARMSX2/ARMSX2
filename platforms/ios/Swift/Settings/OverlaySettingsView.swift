// OverlaySettingsView.swift — OSD preset selector
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct OverlaySettingsView: View {
    @State private var settings = SettingsStore.shared

    static let controllerTargetOrder = [
        "overlay.preset",
        "overlay.position",
        "overlay.size",
        "overlay.color",
        "overlay.notifications",
        "overlay.show-fps",
        "overlay.show-vps",
        "overlay.show-speed",
        "overlay.show-cpu",
        "overlay.show-gpu",
        "overlay.show-resolution",
        "overlay.show-gs-stats",
        "overlay.show-indicators",
        "overlay.show-settings",
        "overlay.show-inputs",
        "overlay.show-frame-times",
        "overlay.show-version",
        "overlay.show-hardware-info",
        "overlay.show-texture-replacements",
        "overlay.show-device-stats",
    ]

    var body: some View {
        SettingsForm(order: Self.controllerTargetOrder) {
            SettingsGroup("Performance Overlay") {
                Picker(settings.localized("Preset"), selection: $settings.osdPreset) {
                    ForEach(OsdPreset.allCases, id: \.self) { preset in
                        Text(settings.localized(preset.label)).tag(preset)
                    }
                }
                .pickerStyle(.segmented)
                .controllerAccessibilityOptionsPickerTarget(
                    label: settings.localized("Preset"),
                    selection: $settings.osdPreset,
                    options: OsdPreset.allCases.map {
                        (id: $0, title: settings.localized($0.label))
                    }
                )
                .settingsRow("overlay.preset")

                SettingsPicker("Position", id: "overlay.position", selection: $settings.osdPerformancePosition,
                               options: [(0, "Hidden"), (1, "Top Left"), (3, "Top Right")],
                               info: "Where the performance overlay sits. Hidden turns it off.",
                               default: SettingsStore.defaultOsdPerformancePosition)
                NumberRow(.osdScale, value: $settings.osdScale, settings: settings)
                    .settingsRow("overlay.size")
                SettingsPicker("Overlay Colour", id: "overlay.color", selection: $settings.osdColor,
                               options: SettingsOptions.osdColor, default: 0)
            }

            SettingsGroup("Notifications") {
                SettingsToggle("On-screen Notifications", id: "overlay.notifications", isOn: $settings.osdShowMessages,
                               line: "Short messages while you play.",
                               info: "Shows transient in-game messages such as shader compilation, save states, and settings-applied notices. Turn off to hide them. Critical errors and alerts are not affected.",
                               default: true)
            }

            SettingsGroup("Displayed Items") {
                SettingsToggle("Show FPS", id: "overlay.show-fps", isOn: $settings.osdShowFPS)
                SettingsToggle("Show VPS", id: "overlay.show-vps", isOn: $settings.osdShowVPS)
                SettingsToggle("Show Speed", id: "overlay.show-speed", isOn: $settings.osdShowSpeed)
                SettingsToggle("Show CPU", id: "overlay.show-cpu", isOn: $settings.osdShowCPU)
                SettingsToggle("Show GPU", id: "overlay.show-gpu", isOn: $settings.osdShowGPU)
                SettingsToggle("Show Resolution", id: "overlay.show-resolution", isOn: $settings.osdShowResolution)
                SettingsToggle("Show GS Stats", id: "overlay.show-gs-stats", isOn: $settings.osdShowGSStats)
                SettingsToggle("Show Indicators", id: "overlay.show-indicators", isOn: $settings.osdShowIndicators)
                SettingsToggle("Show Settings", id: "overlay.show-settings", isOn: $settings.osdShowSettings)
                SettingsToggle("Show Inputs", id: "overlay.show-inputs", isOn: $settings.osdShowInputs)
                SettingsToggle("Show Frame Times", id: "overlay.show-frame-times", isOn: $settings.osdShowFrameTimes)
                SettingsToggle("Show Version", id: "overlay.show-version", isOn: $settings.osdShowVersion)
                SettingsToggle("Show Hardware Info", id: "overlay.show-hardware-info", isOn: $settings.osdShowHardwareInfo)
                SettingsToggle("Show Texture Replacements", id: "overlay.show-texture-replacements",
                               isOn: $settings.osdShowTextureReplacements, default: false)
                SettingsToggle("Show Device Stats", id: "overlay.show-device-stats", isOn: $settings.osdShowDeviceStats,
                               line: "Battery, heat and memory use.",
                               info: "Device Stats adds battery, iOS heat state, Low Power Mode, and emulator RAM usage. iOS does not expose exact CPU/GPU temperatures, so Heat is an OS-reported warning level rather than a thermometer reading.")
            }
        }
        .navigationTitle(settings.localized("Overlay"))
        .navigationBarTitleDisplayMode(.inline)
    }
}
