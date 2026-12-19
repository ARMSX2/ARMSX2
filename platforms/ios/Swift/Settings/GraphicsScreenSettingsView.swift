// GraphicsScreenSettingsView.swift — deinterlacing, PCRTC, crop and the other screen options
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct GraphicsScreenSettingsView: View {
    @State private var settings = SettingsStore.shared

    private var order: [String] {
        var order = [
            "settings.graphics.deinterlace",
            "settings.graphics.screen-offsets",
            "settings.graphics.overscan",
            "settings.graphics.anti-blur",
            "settings.graphics.interlace-offset",
            "settings.graphics.skip-duplicate-frames",
            "settings.graphics.integer-scaling",
            "settings.graphics.display-filtering",
            "settings.graphics.vertical-stretch",
            "settings.graphics.crop-left",
            "settings.graphics.crop-top",
            "settings.graphics.crop-right",
            "settings.graphics.crop-bottom",
            "settings.graphics.auto-progressive-scan",
            "settings.graphics.side-by-side-vr",
        ]
        if settings.sideBySideVR {
            order += ["settings.graphics.vr-size", "settings.graphics.vr-distance", "settings.graphics.vr-height"]
        }
        return order
    }

    var body: some View {
        SettingsForm(order: order) {
            SettingsGroup {
                SettingsPicker("Deinterlace", id: "settings.graphics.deinterlace",
                               selection: $settings.interlaceMode, options: SettingsOptions.deinterlace,
                               line: "Try another mode if the picture flickers.", default: 0)
                SettingsToggle("Screen Offsets", id: "settings.graphics.screen-offsets",
                               isOn: $settings.pcrtcOffsets, default: false)
                SettingsToggle("Show Overscan", id: "settings.graphics.overscan",
                               isOn: $settings.pcrtcOverscan, default: false)
                SettingsToggle("Anti-Blur", id: "settings.graphics.anti-blur",
                               isOn: $settings.pcrtcAntiBlur, default: true)
                SettingsToggle("Disable Interlace Offset", id: "settings.graphics.interlace-offset",
                               isOn: $settings.disableInterlaceOffset, default: false)
                SettingsToggle("Skip Duplicate Frames", id: "settings.graphics.skip-duplicate-frames",
                               isOn: $settings.skipDuplicateFrames, default: true)
                SettingsToggle("Integer Scaling", id: "settings.graphics.integer-scaling",
                               isOn: $settings.integerScaling, line: "Sharp pixels, larger borders.", default: false)
                SettingsPicker("Display Filtering", id: "settings.graphics.display-filtering",
                               selection: $settings.displayFiltering, options: SettingsOptions.displayFiltering,
                               line: "How the picture is smoothed to fit the screen.", default: 1)
                NumberRow(.stretchY, value: $settings.stretchY, settings: settings)
                    .settingsRow("settings.graphics.vertical-stretch")
            }

            SettingsGroup("Crop", note: "Trims edges a TV would have hidden, in PS2 pixels.") {
                NumberRow(.cropLeft, value: $settings.cropLeft, settings: settings)
                    .settingsRow("settings.graphics.crop-left")
                NumberRow(.cropTop, value: $settings.cropTop, settings: settings)
                    .settingsRow("settings.graphics.crop-top")
                NumberRow(.cropRight, value: $settings.cropRight, settings: settings)
                    .settingsRow("settings.graphics.crop-right")
                NumberRow(.cropBottom, value: $settings.cropBottom, settings: settings)
                    .settingsRow("settings.graphics.crop-bottom")
            }

            SettingsGroup("More") {
                SettingsToggle("Auto Progressive Scan", id: "settings.graphics.auto-progressive-scan",
                               isOn: $settings.autoProgressiveScan,
                               line: "Holds Triangle and Cross at boot for 480p.", default: false)
                SettingsToggle("Side-by-Side VR", id: "settings.graphics.side-by-side-vr",
                               isOn: $settings.sideBySideVR, line: "For phone VR headsets.", default: false)
                if settings.sideBySideVR {
                    NumberRow(.vrSize, value: $settings.vrSize, settings: settings)
                        .settingsRow("settings.graphics.vr-size")
                    NumberRow(.vrDistance, value: $settings.vrDistance, settings: settings)
                        .settingsRow("settings.graphics.vr-distance")
                    NumberRow(.vrHeight, value: $settings.vrHeight, settings: settings)
                        .settingsRow("settings.graphics.vr-height")
                }
            }
        }
        .navigationTitle(settings.localized("Screen"))
        .navigationBarTitleDisplayMode(.inline)
    }
}
