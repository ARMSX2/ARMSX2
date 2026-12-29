// PerGameShaderSection.swift — the shader chain rows on the per-game Graphics tab
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

private struct PerGameShaderCatalogRequest: Identifiable {
    let id = "per-game-shader-catalog"
}

/// Three states, not the global section's two: Same, Off, and a preset of this game's own.
/// The preset row is a Button and not a link, because the wide panel has no navigation stack.
struct PerGameShaderSection: View {
    let enabled: Bool
    @Binding var chain: Int
    @Binding var presetRef: String
    let settings: SettingsStore
    let onBrowse: () -> Void
    var showsClearPresetAction = true

    @Environment(\.menuControllerInputRouter) private var controllerInput
    @State private var catalogRequest: PerGameShaderCatalogRequest?

    var body: some View {
        PerGameGroup("Shaders", note: "Slider values belong to the preset, so games on the same preset share them.") {
            PerGamePicker("Shaders", id: "per-game.graphics.shader-chain", selection: $chain,
                          isOn: settings.shaderChainEnabled,
                          info: "Turns the TV or CRT shader on or off for this game. The shaders themselves are picked below.")
                .disabled(!enabled)

            PerGameButton("Download Shaders", id: "per-game.graphics.download-shaders", icon: "arrow.down.circle") {
                catalogRequest = PerGameShaderCatalogRequest()
            }
            .sheet(item: $catalogRequest) { _ in
                NavigationStack {
                    ShaderCatalogBrowserView(
                        localized: settings.localized,
                        onSelect: selectDownloadedPreset,
                        controllerInput: controllerInput
                    )
                }
                .presentationDetents([.large])
            }

            if chain == 1 {
                Button(action: onBrowse) {
                    HStack {
                        Text(settings.localized("Preset"))
                        Spacer()
                        Text(presetName)
                            .foregroundStyle(.secondary)
                            .lineLimit(1)
                            .truncationMode(.middle)
                        Image(systemName: "chevron.forward")
                            .font(.footnote.weight(.semibold))
                            .foregroundStyle(.tertiary)
                    }
                }
                .tint(.primary)
                .controllerAccessibilityActionTarget(
                    id: "per-game.graphics.shader-preset",
                    label: settings.localized("Preset"),
                    action: onBrowse
                )
                .disabled(!enabled)

                if showsClearPresetAction, !presetRef.isEmpty {
                    PerGameButton("Clear Preset", id: "per-game.graphics.clear-shader-preset", icon: "xmark.circle", role: .destructive) {
                        presetRef = ""
                    }
                    .disabled(!enabled)
                }
            }
        }
    }

    private var presetName: String {
        ShaderPresetLibrary.displayName(for: presetRef) ?? settings.localized("None")
    }

    private func selectDownloadedPreset(_ token: String) {
        chain = 1
        presetRef = token
    }
}
