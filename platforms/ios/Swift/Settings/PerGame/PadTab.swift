// PadTab.swift — one game's pad layout, skin, stick inversion and pressure modifier
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

/// Everything here is written at once, so none of it waits for Save.
struct PadTab: View {
    @Bindable var draft: PerGameSettingsDraft
    @Binding var showPadLayoutEditor: Bool
    @State private var settings = SettingsStore.shared
    @State private var layoutPresets = PadLayoutPresetStore.shared
    @State private var skinLibrary = VPadSkinLibraryStore.shared

    private static let inversionSection = "ARMSX2iOS/UI"

    var body: some View {
        PerGameTab(page: .pad, draft: draft) {
            PerGameGroup(note: "Changes apply at once.") {
                if let identity = draft.padLayoutIdentity {
                    layoutRows(identity)
                } else {
                    PerGameNote("Start this game once before choosing a custom layout or skin.", warning: true)
                }
            }

            // Both live in the game's file, which needs the CRC.
            if draft.hasGameSettingsIdentity {
                PerGameGroup("Stick Inversion") {
                    inversion("Invert Left Horizontal", "InvertLeftStickX", settings.controller.invertLeftStickX)
                    inversion("Invert Left Vertical", "InvertLeftStickY", settings.controller.invertLeftStickY)
                    inversion("Invert Right Horizontal", "InvertRightStickX", settings.controller.invertRightStickX)
                    inversion("Invert Right Vertical (Camera)", "InvertRightStickY", settings.controller.invertRightStickY)
                }
                PerGameGroup("Pressure Modifier") {
                    PerGamePicker("Pressure Modifier Strength", id: "per-game.pad.pressure-modifier",
                                  selection: Binding(get: { draft.pressureModifierPercent }, set: { setPressure($0) }),
                                  global: Int((settings.controller.pressureModifier * 100).rounded()),
                                  options: stride(from: 10, through: 90, by: 5).map { (id: $0, title: "\($0)%") })
                }
            }
        }
    }

    @ViewBuilder
    private func layoutRows(_ identity: PadLayoutGameIdentity) -> some View {
        PerGamePicker("Layout", id: "per-game.pad.layout",
                      selection: Binding(get: { layoutPresets.presetID(for: identity) },
                                         set: { layoutPresets.setPreset($0, for: identity) }),
                      same: nil, global: nil,
                      globalTitle: layoutPresets.effectivePreset(for: nil)?.displayName ?? "Current Layout",
                      options: layoutPresets.presets.map { (id: Optional($0.id), title: $0.displayName) },
                      info: "The on-screen button layout this game uses. Same follows the default layout.")
        PerGamePicker("Skin", id: "per-game.pad.skin",
                      selection: Binding(get: { skinID(identity) }, set: { setSkin($0, identity) }),
                      same: nil, global: nil,
                      globalTitle: skinLibrary.selectedDescriptor.displayName,
                      options: skinLibrary.allDescriptors.map { (id: Optional($0.id), title: $0.displayName) },
                      info: "The look of the on-screen buttons in this game. Same follows the skin chosen under Virtual Pad.")

        if let linked = linkedLayout {
            PerGameButton("Apply Linked Skin Layout to This Game", id: "per-game.pad.apply-linked-layout",
                           icon: "square.and.arrow.down") {
                layoutPresets.setPreset(linked.id, for: identity)
            }
        }
        PerGameButton("Edit Layout for This Game", id: "per-game.pad.edit-layout", icon: "square.resize") {
            showPadLayoutEditor = true
        }
        ConfirmedSettingsResetButton(
            settings.localized("Reset Virtual Pad"),
            confirmationTitle: settings.localized("Reset this game's Virtual Pad?"),
            confirmationMessage: settings.localized("The layout, skin, stick inversion and pressure modifier go back to your settings for all games."),
            completionMessage: settings.localized("Defaults Restored"),
            controllerTargetID: "per-game.pad.reset-all"
        ) {
            layoutPresets.clearVPadOverrides(for: identity)
            guard draft.hasGameSettingsIdentity else { return }
            for key in SettingsStore.Controller.stickInversionKeys { setInversion(key, -1) }
            setPressure(-1)
        }
        .uiCriticalForegroundStyle()
    }

    private func inversion(_ title: String, _ key: String, _ global: Bool) -> some View {
        PerGamePicker(title, id: "per-game.pad.inversion.\(key)",
                      selection: Binding(get: { draft.stickInversion[key] ?? -1 }, set: { setInversion(key, $0) }),
                      isOn: global)
    }

    private func setInversion(_ key: String, _ value: Int) {
        guard value != draft.stickInversion[key] ?? -1 else { return }
        draft.stickInversion[key] = value
        if value == -1 {
            ARMSX2Bridge.deletePerGameINIValue(Self.inversionSection, key: key, forISO: draft.targetISO)
        } else {
            ARMSX2Bridge.setPerGameINIBool(Self.inversionSection, key: key, value: value == 1, forISO: draft.targetISO)
        }
        if draft.savesToRunningGame {
            settings.controller.reloadStickInversionOverrides()
        }
    }

    // No reload call: every per-game INI write reloads the running game's settings,
    // and with them Pad::LoadConfig.
    private func setPressure(_ percent: Int) {
        guard percent != draft.pressureModifierPercent else { return }
        draft.pressureModifierPercent = percent
        if percent == -1 {
            ARMSX2Bridge.deletePerGameINIValue("Pad1", key: "PressureModifier", forISO: draft.targetISO)
        } else {
            ARMSX2Bridge.setPerGameINIFloat("Pad1", key: "PressureModifier", value: Float(percent) / 100,
                                            forISO: draft.targetISO)
        }
    }

    private var linkedLayout: PadLayoutPreset? {
        let skin = layoutPresets.effectiveSkinDescriptor(for: draft.padLayoutIdentity, using: skinLibrary)
        return layoutPresets.preset(id: skin.linkedLayoutPresetID)
    }

    private func skinID(_ identity: PadLayoutGameIdentity) -> String? {
        layoutPresets.skinID(for: identity).flatMap { skinLibrary.descriptor(id: $0)?.id }
    }

    private func setSkin(_ id: String?, _ identity: PadLayoutGameIdentity) {
        if let id {
            layoutPresets.setSkin(id, for: identity, using: skinLibrary)
        } else {
            layoutPresets.clearSkin(for: identity)
        }
    }
}
