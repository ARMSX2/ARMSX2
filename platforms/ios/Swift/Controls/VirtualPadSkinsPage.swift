// VirtualPadSkinsPage.swift — touch button skins and layouts
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import UIKit
import UniformTypeIdentifiers

struct VirtualPadSkinsPage: View {
    @State private var settings = SettingsStore.shared
    @State private var layoutPresets = PadLayoutPresetStore.shared
    @State private var skinLibrary = VPadSkinLibraryStore.shared
    @State private var showSkinImporter = false
    @State private var showSkinImportAlert = false
    @State private var lastSkinImportResult: VPadSkinImportResult?
    @State private var skinImportMessage = ""
    @State private var showLayoutImporter = false
    @State private var showLayoutImportAlert = false
    @State private var layoutImportMessage = ""
    @State private var layoutExportItem: ShareSheetItem?
    @State private var layoutPendingRename: PadLayoutPreset?
    @State private var layoutRenameDraft = ""
    @State private var layoutPendingDelete: PadLayoutPreset?
    @State private var skinPendingDelete: VPadSkinDescriptor?
    @State private var skinPendingRename: VPadSkinDescriptor?
    @State private var skinRenameDraft = ""
    @State private var skinImport = VPadSkinImportFlow()

    private var order: [String] {
        ["settings.virtual-pad.auto-download", "settings.virtual-pad.import-skin",
         "settings.virtual-pad.browse-skins"]
            + skinLibrary.importedDescriptors.map { "vpad.skin.\($0.id)" }
            + ["settings.virtual-pad.import-layout"]
            + layoutPresets.presets.map { "vpad.layout.\($0.id)" }
    }

    var body: some View {
        SettingsForm(order: order) {
            VirtualPadCustomSkinSection(
                showSkinImporter: $showSkinImporter,
                skinPendingRename: $skinPendingRename,
                skinRenameDraft: $skinRenameDraft,
                skinPendingDelete: $skinPendingDelete
            )
            VirtualPadLayoutSection(
                exportLayout: exportLayout,
                showLayoutImporter: $showLayoutImporter,
                layoutPendingRename: $layoutPendingRename,
                layoutRenameDraft: $layoutRenameDraft,
                layoutPendingDelete: $layoutPendingDelete
            )
        }
        .navigationTitle(settings.localized("Skins and Layouts"))
        .navigationBarTitleDisplayMode(.inline)
        .sheet(isPresented: $showLayoutImporter) {
            ImportDocumentPicker(
                allowedContentTypes: [.json, .data],
                allowsMultipleSelection: true
            ) { result in
                switch result {
                case .success(let urls):
                    layoutImportMessage = importLayouts(urls)
                case .failure(let error):
                    layoutImportMessage = "Layout import failed: \(error.localizedDescription)"
                }
                showLayoutImportAlert = true
            }
        }
        .sheet(item: $layoutExportItem) { item in
            ActivityShareSheet(activityItems: [item.url])
        }
        .controllerPrompt(
            settings.localized("Layout Import"),
            isPresented: $showLayoutImportAlert,
            message: layoutImportMessage,
            actions: [.ok]
        )
        .alert(
            settings.localized("Rename Layout"),
            isPresented: Binding<Bool>(
                get: { layoutPendingRename != nil },
                set: { if !$0 { layoutPendingRename = nil } }
            )
        ) {
            TextField(settings.localized("Name"), text: $layoutRenameDraft)
            Button(settings.localized("Rename")) {
                if let preset = layoutPendingRename, layoutRenameDraft != preset.title {
                    do {
                        try layoutPresets.renamePreset(
                            id: preset.id,
                            to: layoutRenameDraft
                        )
                    } catch {
                        layoutImportMessage =
                            "Layout rename failed: \(error.localizedDescription)"
                        showLayoutImportAlert = true
                    }
                }
                layoutPendingRename = nil
            }
            Button(settings.localized("Cancel"), role: .cancel) {
                layoutPendingRename = nil
            }
        } message: {
            Text(settings.localized("Choose a new name for this layout."))
        }
        .controllerPrompt(
            settings.localized("Delete Layout?"),
            isPresented: Binding<Bool>(
                get: { layoutPendingDelete != nil },
                set: { if !$0 { layoutPendingDelete = nil } }
            ),
            message: settings.localized(
                "Games using this layout will fall back to their next available layout."
            ),
            actions: [
                .cancel,
                .init(
                    title: "\(settings.localized("Delete")) \(layoutPendingDelete?.displayName ?? "")",
                    isDestructive: true
                ) {
                    guard let preset = layoutPendingDelete else { return }
                    do {
                        try layoutPresets.deletePreset(id: preset.id)
                    } catch {
                        layoutImportMessage =
                            "Layout deletion failed: \(error.localizedDescription)"
                        showLayoutImportAlert = true
                    }
                },
            ]
        )
        .sheet(isPresented: $showSkinImporter) {
            ImportDocumentPicker(
                allowedContentTypes: [
                    .image,
                    UTType(filenameExtension: "zip") ?? .data,
                    UTType(filenameExtension: "skin") ?? .data,
                    UTType(filenameExtension: "manic") ?? .data,
                    UTType(filenameExtension: "armsx2skin") ?? .data,
                    UTType(filenameExtension: "deltaskin") ?? .data,
                    UTType(filenameExtension: "manicskin") ?? .data,
                    .data
                ],
                allowsMultipleSelection: true
            ) { result in
                switch result {
                case .success(let urls):
                    Task {
                        let outcome = await skinImport.importCustomSkins(urls)
                        lastSkinImportResult = outcome.importResult
                        skinImportMessage = outcome.message
                        showSkinImportAlert = true
                    }
                case .failure(let error):
                    lastSkinImportResult = nil
                    skinImportMessage = "Skin import failed: \(error.localizedDescription)"
                    showSkinImportAlert = true
                }
            }
        }
        .controllerPrompt(
            settings.localized("Custom Skin"),
            isPresented: $showSkinImportAlert,
            message: skinImportMessage,
            actions: skinImportActions
        )
        .alert(settings.localized("Rename Skin"), isPresented: Binding<Bool>(
            get: { skinPendingRename != nil },
            set: { if !$0 { skinPendingRename = nil } }
        )) {
            TextField(settings.localized("Name"), text: $skinRenameDraft)
            Button(settings.localized("Save")) {
                if let skin = skinPendingRename {
                    try? skinLibrary.renameImportedSkin(id: skin.id, to: skinRenameDraft)
                }
                skinPendingRename = nil
            }
            Button(settings.localized("Cancel"), role: .cancel) {
                skinPendingRename = nil
            }
        } message: {
            Text(settings.localized("Choose a display name for this imported skin."))
        }
        .controllerPrompt(
            settings.localized("Delete Skin?"),
            isPresented: Binding<Bool>(
                get: { skinPendingDelete != nil },
                set: { if !$0 { skinPendingDelete = nil } }
            ),
            message: settings.localized("This removes the imported skin. Linked layout presets are kept."),
            actions: [
                .cancel,
                .init(title: "\(settings.localized("Delete")) \(skinPendingDelete?.displayName ?? "")", isDestructive: true) {
                    guard let skin = skinPendingDelete else { return }
                    try? skinLibrary.deleteImportedSkin(id: skin.id, layoutPresets: layoutPresets)
                    selectVirtualPadSkin(id: skinLibrary.selectedSkinID)
                },
            ]
        )
        .controllerPrompt(
            String(format: settings.localized("%@ is already installed"),
                   skinImport.skinReplacePrompt?.name ?? settings.localized("This skin")),
            isPresented: Binding<Bool>(
                get: { skinImport.skinReplacePrompt != nil },
                set: {
                    if !$0 {
                        skinImport.skinReplacePrompt = nil
                        // A tapped button gets there first. This only catches a
                        // dialog that went away without one, which would
                        // otherwise leave the import waiting forever.
                        DispatchQueue.main.async { skinImport.resumeSkinReplace(.cancel) }
                    }
                }
            ),
            message: settings.localized("Replace it, or keep both copies?"),
            actions: [
                .init(title: settings.localized("Cancel"), isCancel: true) { skinImport.resumeSkinReplace(.cancel) },
                .init(title: settings.localized("Keep Both")) { skinImport.resumeSkinReplace(.keepBoth) },
                .init(title: settings.localized("Replace")) {
                    if let prompt = skinImport.skinReplacePrompt {
                        skinImport.resumeSkinReplace(.replace(prompt.existingSkinID))
                    }
                },
            ]
        )
    }

    private var skinImportActions: [ControllerPrompt.Action] {
        guard let result = lastSkinImportResult else { return [.ok] }
        let skinID = result.descriptor.id
        let layoutID = result.descriptor.linkedLayoutPresetID
        var actions: [ControllerPrompt.Action] = [
            .init(title: settings.localized("Later"), isCancel: true),
            .init(title: settings.localized("Apply Skin Only Globally")) { selectVirtualPadSkin(id: skinID) },
        ]
        if result.includesLinkedLayout {
            actions.append(.init(title: settings.localized("Apply Skin + Layout Globally")) {
                selectVirtualPadSkin(id: skinID)
                layoutPresets.globalPresetID = layoutID
            })
            actions.append(.init(title: settings.localized("Apply Layout Only Globally")) {
                layoutPresets.globalPresetID = layoutID
            })
        }
        return actions
    }

    private func importLayouts(_ urls: [URL]) -> String {
        var messages: [String] = []
        for sourceURL in urls {
            let accessGranted = sourceURL.startAccessingSecurityScopedResource()
            defer {
                if accessGranted {
                    sourceURL.stopAccessingSecurityScopedResource()
                }
            }
            do {
                let data = try Data(contentsOf: sourceURL)
                let preset = try layoutPresets.importLayout(data: data, fallbackName: sourceURL.lastPathComponent)
                messages.append("Imported layout '\(preset.displayName)'.")
            } catch {
                messages.append("Layout import failed for \(sourceURL.lastPathComponent): \(error.localizedDescription)")
            }
        }
        return messages.isEmpty ? "No layout files were selected." : messages.joined(separator: "\n\n")
    }

    private func exportLayout(_ preset: PadLayoutPreset) {
        do {
            let data = try PadLayoutImportExport.exportData(for: preset, macros: PadMacroLibrary.shared.macros)
            let url = FileManager.default.temporaryDirectory
                .appendingPathComponent(PadLayoutImportExport.exportedFileName(for: preset.displayName))
            try data.write(to: url, options: .atomic)
            layoutExportItem = ShareSheetItem(url: url)
        } catch {
            layoutImportMessage = "Layout export failed: \(error.localizedDescription)"
            showLayoutImportAlert = true
        }
    }
}
