// SPDX-License-Identifier: GPL-3.0+

import Foundation
import SwiftUI
import UniformTypeIdentifiers
import UIKit

struct ImportDocumentPicker: UIViewControllerRepresentable {
    let allowedContentTypes: [UTType]
    let allowsMultipleSelection: Bool
    /// False opens a file where it is, or as a copy in an app that iOS only gives copies.
    let asCopy: Bool
    /// For a folder, or a file that is used where it is later on.
    let neverCopies: Bool
    let onComplete: (Result<[URL], Error>) -> Void

    init(
        allowedContentTypes: [UTType] = [],
        allowsMultipleSelection: Bool,
        asCopy: Bool = true,
        neverCopies: Bool = false,
        onComplete: @escaping (Result<[URL], Error>) -> Void
    ) {
        self.allowedContentTypes = allowedContentTypes
        self.allowsMultipleSelection = allowsMultipleSelection
        self.asCopy = asCopy
        self.neverCopies = neverCopies
        self.onComplete = onComplete
    }

    func makeCoordinator() -> Coordinator {
        Coordinator(onComplete: onComplete)
    }

    func makeUIViewController(context: Context) -> UIDocumentPickerViewController {
        let copies = !neverCopies && (asCopy || AppSignature.otherID != nil)
        let picker = UIDocumentPickerViewController(forOpeningContentTypes: allowedContentTypes, asCopy: copies)
        picker.allowsMultipleSelection = allowsMultipleSelection
        picker.delegate = context.coordinator
        return picker
    }

    func updateUIViewController(_ uiViewController: UIDocumentPickerViewController, context: Context) {}

    final class Coordinator: NSObject, UIDocumentPickerDelegate {
        private let onComplete: (Result<[URL], Error>) -> Void

        init(onComplete: @escaping (Result<[URL], Error>) -> Void) {
            self.onComplete = onComplete
        }

        func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
            onComplete(.success(urls))
        }

        func documentPickerWasCancelled(_ controller: UIDocumentPickerViewController) {
            onComplete(.failure(CocoaError(.userCancelled)))
        }
    }
}

extension View {
    /// Use in place of `.fileImporter`, which can't ask for a copy.
    func filePicker(isPresented: Binding<Bool>, types: [UTType], onComplete: @escaping (Result<[URL], Error>) -> Void) -> some View {
        sheet(isPresented: isPresented) {
            ImportDocumentPicker(allowedContentTypes: types, allowsMultipleSelection: false, asCopy: false) { result in
                isPresented.wrappedValue = false
                onComplete(result)
            }
        }
    }
}

extension AppSignature {
    @MainActor static var warning: String {
        SettingsStore.shared.localized(format: "iOS won't open folders or external games for this copy of ARMSX2. It was signed for the app ID %1$@, but its bundle ID is %2$@. Sign it again so the two match, or copy your games into the iso folder of ARMSX2 in the Files app.", otherID ?? "", Bundle.main.bundleIdentifier ?? "")
    }
}

extension ControllerPrompt {
    /// Goes on to a picker that never copies, after a warning where iOS won't answer it.
    func askInPlace(_ title: String, open: @escaping @MainActor () -> Void) {
        guard !AppSignature.opensFolders else { return open() }
        let settings = SettingsStore.shared
        ask(settings.localized(title), message: AppSignature.warning,
            actions: [.cancel, .init(title: settings.localized("Try Anyway"), run: open)])
    }
}
