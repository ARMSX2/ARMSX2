// SPDX-License-Identifier: GPL-3.0+

import Foundation
import Darwin

enum ImportFileCopier {
    private static let streamBufferSize = 1024 * 1024

    static func copy(from sourceURL: URL, to destinationURL: URL, replacing: Bool = false) throws {
        let fm = FileManager.default
        if sourceURL.resolvingSymlinksInPath().standardizedFileURL == destinationURL.resolvingSymlinksInPath().standardizedFileURL,
           fm.fileExists(atPath: sourceURL.path) {
            return
        }
        if !replacing && fm.fileExists(atPath: destinationURL.path) {
            throw NSError(domain: NSPOSIXErrorDomain, code: Int(EEXIST))
        }

        let stagedURL = streamingTemporaryURL(for: destinationURL)
        defer { try? fm.removeItem(at: stagedURL) }
        do {
            try fm.copyItem(at: sourceURL, to: stagedURL)
        } catch {
            try? fm.removeItem(at: stagedURL)
            try copyByStreaming(from: sourceURL, to: stagedURL)
        }

        let result = replacing
            ? Darwin.rename(stagedURL.path, destinationURL.path)
            : renamex_np(stagedURL.path, destinationURL.path, UInt32(RENAME_EXCL))
        if result != 0 {
            throw NSError(domain: NSPOSIXErrorDomain, code: Int(errno))
        }
    }

    private static func copyByStreaming(from sourceURL: URL, to destinationURL: URL) throws {
        var sourceHandle: FileHandle?
        var destinationHandle: FileHandle?

        do {
            let source = try FileHandle(forReadingFrom: sourceURL)
            sourceHandle = source
            guard FileManager.default.createFile(atPath: destinationURL.path, contents: nil) else {
                throw temporaryFileCreationError(at: destinationURL)
            }
            let destination = try FileHandle(forWritingTo: destinationURL)
            destinationHandle = destination

            while true {
                let chunk = try source.read(upToCount: streamBufferSize) ?? Data()
                if chunk.isEmpty {
                    break
                }
                try destination.write(contentsOf: chunk)
            }

            try destination.close()
            destinationHandle = nil
            try source.close()
            sourceHandle = nil
        } catch {
            try? destinationHandle?.close()
            try? sourceHandle?.close()
            throw error
        }
    }

    private static func streamingTemporaryURL(for destinationURL: URL) -> URL {
        let fileName = destinationURL.lastPathComponent
        let temporaryName = ".\(fileName).import-\(UUID().uuidString).tmp"
        return destinationURL.deletingLastPathComponent().appendingPathComponent(temporaryName)
    }

    private static func temporaryFileCreationError(at url: URL) -> NSError {
        NSError(
            domain: NSCocoaErrorDomain,
            code: NSFileWriteUnknownError,
            userInfo: [NSFilePathErrorKey: url.path]
        )
    }
}
