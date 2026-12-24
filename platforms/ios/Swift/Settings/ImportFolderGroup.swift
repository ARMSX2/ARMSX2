// ImportFolderGroup.swift — Storage's folder that BIOS files, games, skins and presets come in from
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import UIKit
import UniformTypeIdentifiers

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

struct ImportFolderGroup: View {
    @State private var settings = SettingsStore.shared
    @State private var folderAccess = InitialContentBootstrap.shared
    @State private var isPickingFolder = false
    let onImported: () async -> Void

    static var order: [String] {
        ["settings.storage.select-folder"] + (InitialContentBootstrap.shared.hasSelectedFolder
            ? ["settings.storage.scan-folder", "settings.storage.remove-folder"] : [])
    }

    var body: some View {
        SettingsGroup("ARMSX2 Import Folder") {
            SettingsLabel("ARMSX2 Folder", line: folderAccess.selectedFolderName ?? "Not Selected")
                .accessibilityElement(children: .combine)
            SettingsButton(folderAccess.hasSelectedFolder ? "Change ARMSX2 Folder" : "Select ARMSX2 Folder",
                           id: "settings.storage.select-folder", icon: "folder.badge.plus",
                           line: "Imports BIOS files, games, skins and presets.",
                           info: "Looks in the BIOS, GAMES, PRESETS and SKINS folders. PRESETS/logo.png becomes the Games logo and PRESETS/audiopack.zip the menu sounds. New games get covers. A skin ZIP that starts with 1 becomes the default skin. Existing files are not overwritten.") {
                ControllerPrompt.shared.askInPlace("Select ARMSX2 Folder") { isPickingFolder = true }
            }
            .sheet(isPresented: $isPickingFolder) { ARMSX2FolderPicker(onComplete: handleFolderPickerResult) }
            if folderAccess.hasSelectedFolder {
                SettingsButton("Scan Selected Folder", id: "settings.storage.scan-folder", icon: "arrow.clockwise",
                               action: scanSelectedFolder)
                    .disabled(folderAccess.isRunning)
                SettingsButton("Remove Folder Access", id: "settings.storage.remove-folder",
                               icon: "folder.badge.minus", role: .destructive) {
                    folderAccess.removeSelectedFolder()
                    say(title: "Folder Access Removed", "ARMSX2 will no longer use the saved permission for that folder.")
                }
            }
            if folderAccess.isRunning {
                ProgressView()
                    .frame(maxWidth: .infinity)
            }
        }
    }

    private func handleFolderPickerResult(_ result: Result<URL, Error>) {
        isPickingFolder = false
        switch result {
        case .success(let url):
            Task { @MainActor in
                show(await folderAccess.selectARMSX2Folder(url))
                await onImported()
            }
        case .failure(let error):
            guard !FileImportHandler.isUserCancelledPickerError(error) else { return }
            say(title: "Folder Selection Failed", error.localizedDescription)
        }
    }

    private func scanSelectedFolder() {
        Task { @MainActor in
            show(await folderAccess.scanSelectedFolder())
            await onImported()
        }
    }

    private func show(_ scan: FolderScanResult) {
        let current = settings.presetPicture
        let changes = scan.presets.changes(from: current, startingAt: current)
        guard !changes.isEmpty else {
            say(title: "ARMSX2 Folder", scan.message)
            return
        }
        let question = SettingsPresetsMessage.question(
            title: "Apply the presets in this folder?", intro: scan.message, changes: changes,
            isDestructive: scan.presets.resetsEverything, apply: scan.presets.apply
        )
        say(title: question.title, question.text, actions: question.actions)
    }

    private func say(title: String, _ text: String, actions: [ControllerPrompt.Action]? = nil) {
        ControllerPrompt.shared.ask(settings.localized(title), message: settings.localized(text), actions: actions ?? [.ok])
    }
}
