// SPDX-License-Identifier: GPL-3.0+

import Foundation

enum ImportFileCopier {
    struct NoSpace: Error { let missing: Int64 }

    private static let streamBufferSize = 4 << 20
    private static let unfinishedKey = "ARMSX2iOSUnfinishedImport"

    /// Emptied once per launch, so a copy cut off by iOS doesn't keep its space.
    static let stagingFolder: URL = {
        let folder = FileManager.default.temporaryDirectory.appendingPathComponent("Import", isDirectory: true)
        try? FileManager.default.removeItem(at: folder)
        return folder
    }()

    /// The file an earlier launch was copying when it ended. Answers once, and frees what any copy left.
    static func takeUnfinished() -> String? {
        _ = stagingFolder
        guard let name = UserDefaults.standard.string(forKey: unfinishedKey) else { return nil }
        UserDefaults.standard.removeObject(forKey: unfinishedKey)
        return name
    }

    /// The destination changes only once the whole file is there, so a failed copy never costs the old one.
    static func copy(from sourceURL: URL, to destinationURL: URL, progress: Progress = Progress(totalUnitCount: -1)) throws {
        guard !isSameFile(sourceURL, destinationURL) else { return }
        if isDeliveredCopy(sourceURL) {
            return try replace(destinationURL, with: sourceURL)
        }
        UserDefaults.standard.set(sourceURL.lastPathComponent, forKey: unfinishedKey)
        defer { UserDefaults.standard.removeObject(forKey: unfinishedKey) }
        try download(sourceURL, progress: progress)
        try FileManager.default.createDirectory(at: stagingFolder, withIntermediateDirectories: true)
        let stagedURL = stagingFolder.appendingPathComponent(UUID().uuidString)
        defer { try? FileManager.default.removeItem(at: stagedURL) }
        if !clone(sourceURL, to: stagedURL) {
            try stream(from: sourceURL, to: stagedURL, progress: progress)
        }
        try replace(destinationURL, with: stagedURL)
    }

    /// Waits for a file that is still in iCloud. There is no size to count yet, so the progress only names it.
    static func download(_ url: URL, progress: Progress) throws {
        progress.kind = nil
        progress.totalUnitCount = -1
        progress.completedUnitCount = 0
#if canImport(Darwin)
        progress.localizedDescription = url.lastPathComponent
        nonisolated(unsafe) let coordinator = NSFileCoordinator()
        progress.cancellationHandler = { coordinator.cancel() }
        defer { progress.cancellationHandler = nil }
        var error: NSError?
        coordinator.coordinate(readingItemAt: url, error: &error) { _ in }
        if let error { throw error }
#endif
    }

    static func isSameFile(_ lhs: URL, _ rhs: URL) -> Bool {
        lhs.resolvingSymlinksInPath().path == rhs.resolvingSymlinksInPath().path
    }

    /// For a delivered file that was only read, not moved into the library.
    static func discardCopy(_ url: URL) {
        if isDeliveredCopy(url) { try? FileManager.default.removeItem(at: url) }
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
        // The core's index of a .gz, which holds the length of the game that was here.
        try? FileManager.default.removeItem(atPath: destinationURL.path + ".pindex.tmp")
    }

    /// Instant and without extra space, but only within the phone's own storage.
    private static func clone(_ sourceURL: URL, to destinationURL: URL) -> Bool {
#if canImport(Darwin)
        copyfile(sourceURL.path, destinationURL.path, nil, copyfile_flags_t(COPYFILE_CLONE_FORCE)) == 0
#else
        false
#endif
    }

    static func stream(from sourceURL: URL, to destinationURL: URL, progress: Progress) throws {
        let source = try FileHandle(forReadingFrom: sourceURL)
        defer { try? source.close() }
        let size = Int64(try source.seekToEnd())
        try source.seek(toOffset: 0)
        if let free = ChdConverter.freeBytes(at: destinationURL.deletingLastPathComponent()), free < size {
            throw NoSpace(missing: size - free)
        }
        guard FileManager.default.createFile(atPath: destinationURL.path, contents: nil) else {
            throw temporaryFileCreationError(at: destinationURL)
        }
        let destination = try FileHandle(forWritingTo: destinationURL)
        defer { try? destination.close() }
        progress.kind = .file
        progress.totalUnitCount = size
        let buffer = UnsafeMutableRawPointer.allocate(byteCount: streamBufferSize, alignment: 16)
        defer { buffer.deallocate() }
        while progress.completedUnitCount < size {
            guard !progress.isCancelled else { throw CancellationError() }
            let count = read(source.fileDescriptor, buffer, streamBufferSize)
            guard count > 0 else { throw POSIXError(count < 0 ? POSIXErrorCode(rawValue: errno) ?? .EIO : .EIO) }
            try destination.write(contentsOf: Data(bytesNoCopy: buffer, count: count, deallocator: .none))
            progress.completedUnitCount += Int64(count)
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
