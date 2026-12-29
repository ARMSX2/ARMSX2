// SettingsPresetsView.swift — Cross-category settings presets
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import UniformTypeIdentifiers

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

struct SettingsPresetsMessage {
    let title: String
    let text: String
    var actions: [ControllerPrompt.Action]?

    /// One question for everything, since a second prompt would replace the first.
    @MainActor
    static func question(
        title: String,
        intro: String? = nil,
        changes: [String],
        isDestructive: Bool = false,
        apply: @escaping @MainActor () -> Void
    ) -> Self {
        let settings = SettingsStore.shared
        let lines = changes.isEmpty ? [settings.localized("Your settings already match.")] : changes
        return Self(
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
}

struct SettingsPresetsView: View {
    @State private var settings = SettingsStore.shared
    @Environment(\.uiAccentColour) private var accentColour
    @State private var isImportingPreset = false
    @State private var message: SettingsPresetsMessage?
    @State private var exportDocument = SettingsPresetDocument(data: Data())
    @State private var isExportingPreset = false

    var body: some View {
        SettingsForm(order: order) {
            devicePresetsSection
            presetFilesSection
        }
        .navigationTitle(settings.localized("Settings Presets"))
        .navigationBarTitleDisplayMode(.inline)
        .sheet(isPresented: $isImportingPreset) {
            ImportDocumentPicker(
                allowedContentTypes: presetImportContentTypes,
                allowsMultipleSelection: false,
                asCopy: true
            ) { result in
                handlePresetPickerResult(result)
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
        ]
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
#if ARMSX2_PS2_MODE
                .ps2Selected(isActive, preset.summary)
#endif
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
                isImportingPreset = true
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
        message = .question(title: String(format: settings.localized("Use %@?"), settings.localized(preset.rawValue)),
                            changes: current.changes(to: preset.picture(from: current))) {
            preset.apply()
        }
    }

    private func handlePresetPickerResult(_ result: Result<[URL], Error>) {
        isImportingPreset = false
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
            message = .question(title: String(format: settings.localized("Use %@?"), file.name),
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
            message = .question(title: String(format: settings.localized("Use %@?"), stem),
                                changes: presets.changes(from: current, startingAt: current),
                                isDestructive: presets.resetsEverything) {
                presets.apply()
            }
        } catch SettingsPresetFileError.invalidValue(let section, let key, let value) {
            message = SettingsPresetsMessage(
                title: "Preset Import Failed",
                text: settings.localized("The preset has a value that does not fit.") + "\n[\(section)] \(key) = \(value)"
            )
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
