// VirtualPadCustomSkinSection.swift — imported skins on the Virtual Pad page
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct VirtualPadCustomSkinSection: View {
    @Binding var showSkinImporter: Bool
    @Binding var skinPendingRename: VPadSkinDescriptor?
    @Binding var skinRenameDraft: String
    @Binding var skinPendingDelete: VPadSkinDescriptor?

    @State private var settings = SettingsStore.shared
    @State private var skinLibrary = VPadSkinLibraryStore.shared

    var body: some View {
        SettingsGroup("Custom Skin") {
            SettingsToggle(
                "Automatic Download Custom Skin", id: "settings.virtual-pad.auto-download",
                isOn: Bindable(settings.controller).automaticDownloadCustomSkin,
                line: "Gets a matching skin for new games.",
                info: "When a newly added game's serial matches the community catalog, its custom skin and recommended layout are downloaded automatically. You choose whether to apply them when launching the game.",
                default: false
            )
            SettingsButton(
                "Import Skin", id: "settings.virtual-pad.import-skin", icon: "paintpalette",
                info: "Import PNG, JPG or WebP button images, a full controller image, or a zipped skin pack. Name button files cross, circle, square, triangle, up, down, left, right, L1, R1, L2, R2, start, select, analog_base or analog_stick."
            ) {
                showSkinImporter = true
            }
            SettingsLink(.skinBrowser, id: "settings.virtual-pad.browse-skins", icon: "square.grid.2x2")

                ForEach(skinLibrary.importedDescriptors) { skin in
                    HStack {
                        VStack(alignment: .leading, spacing: 2) {
                            Text(skin.displayName)
                            if skin.linkedLayoutPresetID != nil {
                                Text("Includes recommended layout")
                                    .font(.caption)
                                    .foregroundStyle(.secondary)
                            }
                        }
                        Spacer()
                        Menu {
                            Button {
                                selectVirtualPadSkin(id: skin.id)
                            } label: {
                                Label("Set as Global Default", systemImage: "checkmark.circle")
                            }
                            Button {
                                skinPendingRename = skin
                                skinRenameDraft = skin.displayName
                            } label: {
                                Label("Rename Skin", systemImage: "pencil")
                            }
                            Button(role: .destructive) {
                                skinPendingDelete = skin
                            } label: {
                                Label("Delete Skin", systemImage: "trash")
                            }
                        } label: {
                            Image(systemName: "ellipsis.circle")
                        }
                        .controllerAccessibilityMenuTarget(id: "vpad.skin.\(skin.id)", label: skin.displayName)
                    }
                }
        }
    }
}
