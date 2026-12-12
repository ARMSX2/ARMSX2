// SettingsPresetsView.swift — Cross-category settings presets
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import UniformTypeIdentifiers
import UIKit

private extension UTType {
    static let armsx2SettingsPreset = UTType(
        exportedAs: "com.armsx2.settings-preset",
        conformingTo: .plainText
    )
}

private struct SettingsPresetDocument: FileDocument {
    static var readableContentTypes: [UTType] { [.armsx2SettingsPreset, .plainText] }

    var data: Data

    init(data: Data) {
        self.data = data
    }

    init(configuration: ReadConfiguration) throws {
        data = configuration.file.regularFileContents ?? Data()
    }

    func fileWrapper(configuration: WriteConfiguration) throws -> FileWrapper {
        FileWrapper(regularFileWithContents: data)
    }
}

private enum SettingsPresetsSheet: String, Identifiable {
    case folderPicker
    case presetImporter

    var id: String { rawValue }
}

private struct SettingsPresetsMessage: Identifiable {
    let id = UUID()
    let title: String
    let text: String
    var actions: [ControllerPrompt.Action]?
}

/// Plain system folder picker. The selected URL is forwarded unchanged so its
/// provider-granted access token remains attached.
private struct ARMSX2FolderPicker: UIViewControllerRepresentable {
    let onComplete: (Result<URL, Error>) -> Void

    func makeCoordinator() -> Coordinator {
        Coordinator(onComplete: onComplete)
    }

    func makeUIViewController(context: Context) -> UIDocumentPickerViewController {
        let picker = UIDocumentPickerViewController(forOpeningContentTypes: [.folder])
        picker.allowsMultipleSelection = false
        picker.delegate = context.coordinator
        return picker
    }

    func updateUIViewController(
        _ uiViewController: UIDocumentPickerViewController,
        context: Context
    ) {}

    final class Coordinator: NSObject, UIDocumentPickerDelegate {
        private let onComplete: (Result<URL, Error>) -> Void

        init(onComplete: @escaping (Result<URL, Error>) -> Void) {
            self.onComplete = onComplete
        }

        func documentPicker(
            _ controller: UIDocumentPickerViewController,
            didPickDocumentsAt urls: [URL]
        ) {
            guard let url = urls.first else {
                onComplete(.failure(CocoaError(.fileNoSuchFile)))
                return
            }
            onComplete(.success(url))
        }

        func documentPickerWasCancelled(_ controller: UIDocumentPickerViewController) {
            onComplete(.failure(CocoaError(.userCancelled)))
        }
    }
}

struct SettingsPresetsView: View {
    @State private var settings = SettingsStore.shared
    @Environment(\.uiAccentColour) private var accentColour
    @State private var folderAccess = InitialContentBootstrap.shared
    @State private var presentedSheet: SettingsPresetsSheet?
    @State private var message: SettingsPresetsMessage?
    @State private var exportDocument = SettingsPresetDocument(data: Data())
    @State private var isExportingPreset = false

    var body: some View {
        SettingsForm(order: order) {
            devicePresetsSection
            presetFilesSection
            folderAccessSection
        }
        .navigationTitle(settings.localized("Settings Presets"))
        .navigationBarTitleDisplayMode(.inline)
        .sheet(item: $presentedSheet) { sheet in
            switch sheet {
            case .folderPicker:
                ARMSX2FolderPicker { result in
                    handleFolderPickerResult(result)
                }
            case .presetImporter:
                ImportDocumentPicker(
                    allowedContentTypes: presetImportContentTypes,
                    allowsMultipleSelection: false,
                    asCopy: true
                ) { result in
                    handlePresetPickerResult(result)
                }
            }
        }
        .fileExporter(
            isPresented: $isExportingPreset,
            document: exportDocument,
            contentType: .armsx2SettingsPreset,
            defaultFilename: "ARMSX2 Custom Preset.ini"
        ) { result in
            switch result {
            case .success:
                message = SettingsPresetsMessage(
                    title: "Preset Exported",
                    text: "The current preset settings were exported as an .ini file."
                )
            case .failure(let error):
                showUnlessCancelled(error, title: "Preset Export Failed")
            }
        }
        .controllerPrompt(
            settings.localized(message?.title ?? ""),
            isPresented: Binding(
                get: { message != nil },
                set: { if !$0 { message = nil } }
            ),
            message: settings.localized(message?.text ?? ""),
            actions: message?.actions ?? [.ok]
        )
    }

    private var order: [String] {
        BuiltInSettingsPreset.allCases.map(rowID) + [
            "settings.presets.export",
            "settings.presets.import",
            "settings.presets.select-folder",
        ] + (folderAccess.hasSelectedFolder
            ? ["settings.presets.scan-folder", "settings.presets.remove-folder"] : [])
    }

    private func rowID(_ preset: BuiltInSettingsPreset) -> String { "settings.presets.\(preset.rawValue)" }

    private var devicePresetsSection: some View {
        SettingsGroup("Device Presets") {
            let active = BuiltInSettingsPreset.active(settings: settings)
            ForEach(BuiltInSettingsPreset.allCases) { preset in
                let isActive = preset == active
                Button {
                    ask(preset)
                } label: {
                    HStack(spacing: 10) {
                        SettingsLabel(preset.rawValue, line: preset.summary)
                        if isActive {
                            Image(systemName: "checkmark")
                                .foregroundStyle(accentColour)
                                .accessibilityHidden(true)
                        }
                    }
                    .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .accessibilityAddTraits(isActive ? .isSelected : [])
                .controllerAccessibilityActionTarget(label: settings.localized(preset.rawValue)) {
                    ask(preset)
                }
                .settingsRow(rowID(preset))
            }
            SettingsNote("A check mark means your picture already matches. You see what changes before anything happens.")
        }
    }

    private var presetFilesSection: some View {
        SettingsGroup("Preset Files") {
            SettingsButton("Export Current Preset", id: "settings.presets.export", icon: "square.and.arrow.up",
                           info: "Saves Fast Boot, cheats, widescreen, Fast CDVD, FXAA, CAS, aspect ratio, Queue Size and the button skin as an .ini file.") {
                exportDocument = SettingsPresetDocument(
                    data: SettingsPresetFile.exportData(name: "ARMSX2 Custom Preset", settings: settings)
                )
                isExportingPreset = true
            }
            SettingsButton("Import Preset", id: "settings.presets.import", icon: "square.and.arrow.down",
                           line: "Asks before it changes anything.",
                           info: "Loads a settings file. You see what it changes before anything is applied.") {
                presentedSheet = .presetImporter
            }
        }
    }

    private var folderAccessSection: some View {
        SettingsGroup("ARMSX2 Import Folder") {
            SettingsLabel("ARMSX2 Folder", line: folderAccess.selectedFolderName ?? "Not Selected")
                .accessibilityElement(children: .combine)
            SettingsButton(folderAccess.hasSelectedFolder ? "Change ARMSX2 Folder" : "Select ARMSX2 Folder",
                           id: "settings.presets.select-folder", icon: "folder.badge.plus",
                           line: "Imports BIOS files, games, skins and presets.",
                           info: "Looks in the BIOS, GAMES, PRESETS and SKINS folders. PRESETS/logo.png becomes the Games logo and PRESETS/audiopack.zip the menu sounds. New games get covers. A skin ZIP that starts with 1 becomes the default skin. Existing files are not overwritten.") {
                presentedSheet = .folderPicker
            }
            if folderAccess.hasSelectedFolder {
                SettingsButton("Scan Selected Folder", id: "settings.presets.scan-folder", icon: "arrow.clockwise",
                               action: scanSelectedFolder)
                    .disabled(folderAccess.isRunning)
                SettingsButton("Remove Folder Access", id: "settings.presets.remove-folder",
                               icon: "folder.badge.minus", role: .destructive) {
                    folderAccess.removeSelectedFolder()
                    message = SettingsPresetsMessage(
                        title: "Folder Access Removed",
                        text: "ARMSX2 will no longer use the saved permission for that folder."
                    )
                }
            }
            if folderAccess.isRunning {
                ProgressView()
                    .frame(maxWidth: .infinity)
            }
        }
    }

    private var presetImportContentTypes: [UTType] {
        var types: [UTType] = [.armsx2SettingsPreset, .plainText, .text, .data]
        if let iniType = UTType(filenameExtension: "ini") {
            types.insert(iniType, at: 0)
        }
        return Array(Set(types))
    }

    private func ask(_ preset: BuiltInSettingsPreset) {
        if preset == .defaultPreset {
            message = SettingsPresetsMessage(
                title: "Reset Settings?",
                text: BuiltInSettingsPreset.resetMessage,
                actions: [
                    .cancel,
                    .init(title: settings.localized("Reset Settings"), isDestructive: true) {
                        preset.apply()
                        announceSettingsResetSuccess(settings.localized("All Settings Restored"))
                    },
                ]
            )
            return
        }
        let current = settings.presetPicture
        ask(title: String(format: settings.localized("Use %@?"), settings.localized(preset.rawValue)),
            changes: current.changes(to: preset.picture(from: current))) {
            preset.apply()
        }
    }

    /// One question for everything, since a second prompt would replace the first.
    private func ask(
        title: String,
        intro: String? = nil,
        changes: [String],
        isDestructive: Bool = false,
        apply: @escaping @MainActor () -> Void
    ) {
        let lines = changes.isEmpty ? [settings.localized("Your settings already match.")] : changes
        message = SettingsPresetsMessage(
            title: title,
            text: ([intro].compactMap { $0 } + [lines.joined(separator: "\n")]).joined(separator: "\n\n"),
            actions: changes.isEmpty ? [.ok] : [
                .cancel,
                .init(title: settings.localized("Apply"), isDestructive: isDestructive) {
                    apply()
                    announceSettingsResetSuccess(settings.localized("Preset applied"))
                },
            ]
        )
    }

    private func handleFolderPickerResult(_ result: Result<URL, Error>) {
        presentedSheet = nil
        switch result {
        case .success(let url):
            Task { @MainActor in
                show(await folderAccess.selectARMSX2Folder(url))
            }
        case .failure(let error):
            showUnlessCancelled(error, title: "Folder Selection Failed")
        }
    }

    private func scanSelectedFolder() {
        Task { @MainActor in
            show(await folderAccess.scanSelectedFolder())
        }
    }

    private func show(_ scan: FolderScanResult) {
        let current = settings.presetPicture
        let changes = scan.presets.changes(from: current, startingAt: current)
        guard !changes.isEmpty else {
            message = SettingsPresetsMessage(title: "ARMSX2 Folder", text: scan.message)
            return
        }
        ask(title: "Apply the presets in this folder?", intro: scan.message, changes: changes,
            isDestructive: scan.presets.resetsEverything) {
            scan.presets.apply()
        }
    }

    private func handlePresetPickerResult(_ result: Result<[URL], Error>) {
        presentedSheet = nil
        switch result {
        case .success(let urls):
            guard let url = urls.first else { return }
            importPreset(at: url)
        case .failure(let error):
            showUnlessCancelled(error, title: "Preset Import Failed")
        }
    }

    private func importPreset(at url: URL) {
        guard url.pathExtension.caseInsensitiveCompare("ini") == .orderedSame else {
            message = SettingsPresetsMessage(
                title: "Preset Import Failed",
                text: "Select an ARMSX2 preset with the .ini extension."
            )
            return
        }

        let stem = url.deletingPathExtension().lastPathComponent
        let accessing = url.startAccessingSecurityScopedResource()
        defer {
            if accessing {
                url.stopAccessingSecurityScopedResource()
            }
        }

        do {
            let file = try SettingsPresetFile.read(Data(contentsOf: url), fallbackName: stem)
            let presets = FoundPresets(named: [stem, file.name])
            ask(title: String(format: settings.localized("Use %@?"), file.name),
                changes: file.changes(with: presets), isDestructive: presets.resetsEverything) {
                file.apply(with: presets)
            }
        } catch SettingsPresetFileError.noSupportedSettings {
            let presets = FoundPresets(named: [stem])
            guard !presets.isEmpty else {
                message = SettingsPresetsMessage(
                    title: "Preset Import Failed",
                    text: SettingsPresetFileError.noSupportedSettings.localizedDescription
                )
                return
            }
            let current = settings.presetPicture
            ask(title: String(format: settings.localized("Use %@?"), stem),
                changes: presets.changes(from: current, startingAt: current),
                isDestructive: presets.resetsEverything) {
                presets.apply()
            }
        } catch {
            message = SettingsPresetsMessage(
                title: "Preset Import Failed",
                text: error.localizedDescription
            )
        }
    }

    private func showUnlessCancelled(_ error: Error, title: String) {
        guard !FileImportHandler.isUserCancelledPickerError(error) else { return }
        message = SettingsPresetsMessage(title: title, text: error.localizedDescription)
    }
}
