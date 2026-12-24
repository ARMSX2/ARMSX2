// VirtualPadLayoutSection.swift — saved pad layouts and the layouts file warning
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct VirtualPadLayoutSection: View {
    let exportLayout: @MainActor (PadLayoutPreset) -> Void
    @Binding var showLayoutImporter: Bool
    @Binding var layoutPendingRename: PadLayoutPreset?
    @Binding var layoutRenameDraft: String
    @Binding var layoutPendingDelete: PadLayoutPreset?

    @State private var settings = SettingsStore.shared
    @State private var layoutPresets = PadLayoutPresetStore.shared

    var body: some View {
        SettingsGroup("Layout") {
            PadLayoutFileNotice()

            SettingsButton(
                "Import Layout", id: "settings.virtual-pad.import-layout", icon: "square.and.arrow.down",
                info: "Simple custom pad skins show behind the buttons in Edit Layout. Advanced skin packages can include their own PS2 control layout. Non-PS2 Delta/Manic skins are not converted automatically."
            ) {
                showLayoutImporter = true
            }

            ForEach(layoutPresets.presets) { preset in
                SettingsChoiceRow(
                    title: preset.title, id: "vpad.layout.\(preset.id)", icon: "square.resize",
                    isChosen: layoutPresets.globalPresetID == preset.id,
                    more: [
                        .init(title: settings.localized("Rename")) {
                            layoutPendingRename = preset
                            layoutRenameDraft = preset.title
                        },
                        .init(title: settings.localized("Share")) { exportLayout(preset) },
                        .init(title: settings.localized("Delete"), isDestructive: true) { layoutPendingDelete = preset },
                    ]
                ) {
                    layoutPresets.globalPresetID = preset.id
                }
            }
        }
    }
}

struct PadLayoutFileNotice: View {
    @State private var settings = SettingsStore.shared
    @State private var layoutPresets = PadLayoutPresetStore.shared

    var body: some View {
        if let notice = unreadableFileNotice {
            SettingsNote(notice, warning: true)
        }
    }

    private var unreadableFileNotice: String? {
        if let name = layoutPresets.setAsideName {
            return String(format: settings.localized("Your layouts file couldn't be read. It was kept as %@, and layouts start fresh."), name)
        }
        if layoutPresets.readOnly {
            return settings.localized("Your layouts file couldn't be read. Saved layouts can't be changed until the app restarts.")
        }
        return nil
    }
}
