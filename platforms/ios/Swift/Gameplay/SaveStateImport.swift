// SaveStateImport.swift — takes a save state someone shared into a free slot of its game
// SPDX-License-Identifier: GPL-3.0+

import Foundation

enum SaveStateImport {
    enum Outcome: Equatable { case slot(Int), full, failed }

    static func stem(of fileName: String) -> String? { // "SLUS-21050 (BEBF8793)" from "SLUS-21050 (BEBF8793).01 2.p2s"
        fileName.wholeMatch(of: /(.+ \([0-9A-Fa-f]{8}\))\.(?:\d{2}|autosave|resume)(?:\D.*)?\.p2s/.ignoresCase()).map { String($0.1) }
    }

    static func isState(_ url: URL) -> Bool {
        guard let file = try? FileHandle(forReadingFrom: url) else { return false }
        defer { try? file.close() }
        return (try? file.read(upToCount: 4)) == Data([0x50, 0x4B, 3, 4]) // a zip
    }

    static func copy(_ url: URL, stem: String, to folder: URL) -> Outcome {
        let files = FileManager.default
        func target(_ slot: Int) -> URL { folder.appendingPathComponent(String(format: "%@.%02d.p2s", stem, slot)) }
        guard isState(url) else { return .failed }
        guard let slot = (1...8).first(where: { !files.fileExists(atPath: target($0).path) }) else { return .full }
        try? files.createDirectory(at: folder, withIntermediateDirectories: true)
        return (try? files.copyItem(at: url, to: target(slot))) == nil ? .failed : .slot(slot)
    }
}
