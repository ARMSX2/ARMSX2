// GraphicsScreenSettingsView.swift — deinterlacing and the PCRTC screen options
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct GraphicsScreenSettingsView: View {
    @State private var settings = SettingsStore.shared

    private static let order = [
        "settings.graphics.deinterlace",
        "settings.graphics.screen-offsets",
        "settings.graphics.overscan",
        "settings.graphics.anti-blur",
        "settings.graphics.interlace-offset",
        "settings.graphics.skip-duplicate-frames",
        "settings.graphics.integer-scaling",
    ]

    var body: some View {
        SettingsForm(order: Self.order) {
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
            }
        }
        .navigationTitle(settings.localized("Screen"))
        .navigationBarTitleDisplayMode(.inline)
    }
}
