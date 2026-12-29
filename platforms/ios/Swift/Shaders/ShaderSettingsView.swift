// ShaderSettingsView.swift — the RetroArch shader chain as its own settings page
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct ShaderSettingsView: View {
    @State private var settings = SettingsStore.shared
    @Environment(\.menuControllerInputRouter) private var controllerInput
    @Environment(\.menuBackgroundHost) private var backgroundHost
    @State private var controllerTargetOrder: [String] = []
    @State private var ownsFrozenBackground = false

    var body: some View {
        ShaderWorkspaceView(
            enabled: $settings.shaderChainEnabled,
            presetRef: $settings.shaderChainPresetRef,
            settings: settings,
            controllerInput: controllerInput,
            savesToRunningGame: false,
            onLivePreviewChange: nil,
            reportedControllerTargetOrder: $controllerTargetOrder
        )
        .controllerAccessibilityTargetOrder(controllerTargetOrder)
        .navigationTitle(settings.localized("Shaders"))
        .navigationBarTitleDisplayMode(.inline)
        .animation(.smooth(duration: 0.28), value: controllerTargetOrder)
        .onAppear {
            guard !ownsFrozenBackground else { return }
            ownsFrozenBackground = true
            backgroundHost?.beginFrozenPresentation()
        }
        .onDisappear {
            guard ownsFrozenBackground else { return }
            ownsFrozenBackground = false
            backgroundHost?.endFrozenPresentation()
        }
    }
}
