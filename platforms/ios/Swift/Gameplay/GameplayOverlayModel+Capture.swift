// GameplayOverlayModel+Capture.swift — the pause menu's Graphics Capture row
// SPDX-License-Identifier: GPL-3.0+

import UIKit

enum PauseCaptureState: Equatable {
    case running
    case ready(GSCaptureFiles, UIImage?)
    /// The capture's folder in Graphics Captures.
    case kept(URL)
    case failed(GSCaptureFailure)
}

enum PauseCaptureAction {
    case capture, report, keep, share
}

extension GameplayOverlayModel {
    static let keptCaptures = 10

    /// Files > ARMSX2 > Graphics Captures.
    static var graphicsCapturesFolder: URL {
        URL.documentsDirectory.appendingPathComponent("Graphics Captures", isDirectory: true)
    }

    /// `.report` only stages the capture; the caller opens Report a Problem.
    func pauseCaptureAction(_ action: PauseCaptureAction, buttonsHeld: @escaping () -> Bool) {
        switch action {
        case .capture:
            guard pauseCapture != .running, !gsCapture.busy else { return }
            discardPauseCapture()
            pauseCapture = .running
            Task { @MainActor in
                let result = await gsCapture.capture(buttonsHeld: buttonsHeld)
                // The menu closed while it ran: drop it.
                guard pauseCapture == .running else {
                    if case .success(let files) = result { try? FileManager.default.removeItem(at: files.folder) }
                    return
                }
                switch result {
                case .success(let files): pauseCapture = .ready(files, UIImage(contentsOfFile: files.picture.path))
                case .failure(let failure): pauseCapture = .failed(failure)
                }
                if let line = readyLine { UIAccessibility.post(notification: .announcement, argument: SettingsStore.shared.localized(line)) }
            }
        case .report:
            guard case .ready(let files, _) = pauseCapture else { return }
            reportCaptureFiles = files
            pauseCapture = nil
        case .keep:
            guard case .ready(let files, _) = pauseCapture else { return }
            do {
                pauseCapture = .kept(try Self.keep(files))
            } catch {
                pauseCapture = .failed(.refused)
            }
        case .share:
            guard case .kept(let folder) = pauseCapture else { return }
            pauseCaptureSharing = ShareSheetItem(url: folder)
        }
    }

    private var readyLine: String? {
        switch pauseCapture {
        case .ready: "Graphics capture ready."
        case .failed(let failure): failure.message
        default: nil
        }
    }

    /// Drops a capture nobody reported or kept.
    func discardPauseCapture() {
        if case .ready(let files, _) = pauseCapture { try? FileManager.default.removeItem(at: files.folder) }
        if let files = reportCaptureFiles { try? FileManager.default.removeItem(at: files.folder) }
        reportCaptureFiles = nil
        // A running capture stops; its task then deletes the files.
        if pauseCapture == .running { gsCapture.interrupt(.stopped) }
        pauseCapture = nil
    }

    /// Moves the capture's folder into Graphics Captures and keeps the newest ten there.
    static func keep(_ files: GSCaptureFiles, in folder: URL = graphicsCapturesFolder) throws -> URL {
        let manager = FileManager.default
        try manager.createDirectory(at: folder, withIntermediateDirectories: true)
        let destination = folder.appendingPathComponent(files.baseName, isDirectory: true)
        try? manager.removeItem(at: destination)
        try manager.moveItem(at: files.folder, to: destination)
        let kept = (try? manager.contentsOfDirectory(at: folder, includingPropertiesForKeys: [.creationDateKey])) ?? []
        let newestFirst = kept.sorted {
            let a = (try? $0.resourceValues(forKeys: [.creationDateKey]).creationDate) ?? .distantPast
            let b = (try? $1.resourceValues(forKeys: [.creationDateKey]).creationDate) ?? .distantPast
            return a > b
        }
        for old in newestFirst.dropFirst(keptCaptures) where old != destination { try? manager.removeItem(at: old) }
        return destination
    }
}
