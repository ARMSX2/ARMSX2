// SPDX-License-Identifier: GPL-3.0+

import Foundation

enum ImportFileCopier {
    private static let streamBufferSize = 1024 * 1024

    /// Emptied once per launch, so a copy cut off by iOS doesn't keep its space.
    private static let stagingFolder: URL = {
        let folder = FileManager.default.temporaryDirectory.appendingPathComponent("Import", isDirectory: true)
        try? FileManager.default.removeItem(at: folder)
        return folder
    }()

    /// The destination changes only once the whole file is there, so a failed copy never costs the old one.
    static func copy(from sourceURL: URL, to destinationURL: URL) throws {
        guard !isSameFile(sourceURL, destinationURL) else { return }
        if isDeliveredCopy(sourceURL) {
            return try replace(destinationURL, with: sourceURL)
        }
        try FileManager.default.createDirectory(at: stagingFolder, withIntermediateDirectories: true)
        let stagedURL = stagingFolder.appendingPathComponent(UUID().uuidString)
        defer { try? FileManager.default.removeItem(at: stagedURL) }
        do {
            try FileManager.default.copyItem(at: sourceURL, to: stagedURL)
        } catch let error where (error as? CocoaError)?.code != .fileWriteOutOfSpace {
            NSLog("[ARMSX2 iOS Import] copyItem failed for %@, retrying with streaming copy: %@",
                  sourceURL.lastPathComponent, error.localizedDescription)
            try copyByStreaming(from: sourceURL, to: stagedURL)
        }
        try replace(destinationURL, with: stagedURL)
    }

    static func isSameFile(_ lhs: URL, _ rhs: URL) -> Bool {
        lhs.resolvingSymlinksInPath().path == rhs.resolvingSymlinksInPath().path
    }

    /// The document picker and AirDrop leave a copy of their own that nothing else removes.
    private static func isDeliveredCopy(_ url: URL) -> Bool {
        let path = url.resolvingSymlinksInPath().path
        return [FileManager.default.temporaryDirectory, .documentsDirectory.appendingPathComponent("Inbox")].contains {
            path.hasPrefix($0.resolvingSymlinksInPath().path + "/")
        }
    }

    private static func replace(_ destinationURL: URL, with sourceURL: URL) throws {
        guard rename(sourceURL.path, destinationURL.path) == 0 else {
            throw POSIXError(POSIXErrorCode(rawValue: errno) ?? .EIO)
        }
    }

    private static func copyByStreaming(from sourceURL: URL, to destinationURL: URL) throws {
        let source = try FileHandle(forReadingFrom: sourceURL)
        defer { try? source.close() }
        guard FileManager.default.createFile(atPath: destinationURL.path, contents: nil) else {
            throw temporaryFileCreationError(at: destinationURL)
        }
        let destination = try FileHandle(forWritingTo: destinationURL)
        defer { try? destination.close() }
        while let chunk = try source.read(upToCount: streamBufferSize), !chunk.isEmpty {
            try destination.write(contentsOf: chunk)
        }
    }

    private static func temporaryFileCreationError(at url: URL) -> NSError {
        NSError(
            domain: NSCocoaErrorDomain,
            code: NSFileWriteUnknownError,
            userInfo: [NSFilePathErrorKey: url.path]
        )
    }
}
