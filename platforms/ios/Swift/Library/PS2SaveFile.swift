// PS2SaveFile.swift — turns a PS2 save or a whole card into a memory card of its own
// SPDX-License-Identifier: GPL-3.0+

import Foundation

enum PS2SaveFile {
    enum Failure: Error { case unreadable }

    /// Makes a new memory card from `file` and returns its name. Existing cards are never touched.
    static func makeCard(from file: URL, named title: String) throws -> String {
        guard let size = try file.resourceValues(forKeys: [.fileSizeKey]).fileSize, size < 80 << 20 else { throw Failure.unreadable }
        var data = try Data(contentsOf: file)
        if data.starts(with: "PK".utf8) {
            guard let packed = ARMSX2Bridge.saveFile(inArchive: file) else { throw Failure.unreadable }
            data = packed
        }

        let files = FileManager.default
        let staging = files.temporaryDirectory.appending(path: UUID().uuidString)
        defer { try? files.removeItem(at: staging) }
        var type = "ps2"
        if data.starts(with: "Sony PS2 Memory Card Format ".utf8) {
            // 528 bytes per page with the error correction codes, 512 without.
            let sizes = [8, 16, 32, 64]
            if sizes.contains(where: { data.count == $0 * 2048 * 512 }) {
                type = "mc2"
            } else if !sizes.contains(where: { data.count == $0 * 2048 * 528 }) {
                throw Failure.unreadable
            }
            try data.write(to: staging)
        } else {
            let save = try contents(of: data)
            let folder = staging.appending(path: save.folder)
            try files.createDirectory(at: folder, withIntermediateDirectories: true)
            try superblock.write(to: staging.appending(path: "_pcsx2_superblock"))
            for (name, body) in save.files {
                try body.write(to: folder.appending(path: name))
            }
        }

        let cards = URL(filePath: ARMSX2Bridge.memoryCardDirectory())
        let base = String(title.map { "/\\:*?\"<>|".contains($0) || $0.isNewline ? "_" : $0 }.prefix(80))
        var name = "\(base).\(type)"
        var number = 2
        while files.fileExists(atPath: cards.appending(path: name).path) {
            name = "\(base) \(number).\(type)"
            number += 1
        }
        try files.moveItem(at: staging, to: cards.appending(path: name))
        return name
    }

    /// Reads a PSV (PS3 export) or a PSU (uLaunchELF, mymc).
    private static func contents(of data: Data) throws -> (folder: String, files: [String: Data]) {
        func bytes(_ offset: Int, _ count: Int) throws -> Data {
            guard offset + count <= data.count else { throw Failure.unreadable }
            return data.subdata(in: offset..<(offset + count))
        }
        func number(_ offset: Int) throws -> Int {
            try bytes(offset, 4).reversed().reduce(0) { $0 << 8 | Int($1) }
        }
        func fileName(_ offset: Int) throws -> String {
            let name = String(decoding: try bytes(offset, 32).prefix { $0 != 0 }, as: UTF8.self)
            guard !name.isEmpty, !name.hasPrefix("."), !name.hasPrefix("_pcsx2_"),
                  !name.contains(where: { "/\\:*?\"<>|".contains($0) || !$0.isASCII || $0.isNewline })
            else { throw Failure.unreadable }
            return name
        }

        guard data.count > 1536 else { throw Failure.unreadable }
        let isPSV = data.starts(with: [0, 0x56, 0x53, 0x50]) && data[0x3C] == 2
        guard isPSV || (data[0] & 0x20 != 0 && data[576] == 0x2E) else { throw Failure.unreadable }
        let count = try isPSV ? number(0x64) : number(4) - 2
        guard (1...512).contains(count) else { throw Failure.unreadable }

        var files: [String: Data] = [:]
        var entry = isPSV ? 0xA0 : 1536
        for _ in 0..<count {
            let size = try number(entry + (isPSV ? 16 : 4))
            let start = try isPSV ? number(entry + 56) : entry + 512
            let name = try fileName(entry + (isPSV ? 24 : 64))
            files[name] = try bytes(start, size)
            entry += isPSV ? 60 : 512 + (size + 1023) / 1024 * 1024
        }
        guard files.values.reduce(0, { $0 + $1.count }) < 8_000_000 else { throw Failure.unreadable }
        return (try fileName(isPSV ? 0x80 : 64), files)
    }

    /// The first block of a formatted 8 MB card, which marks a folder as a formatted memory card.
    private static var superblock: Data {
        var block = Data(count: 8192)
        block.replaceSubrange(0..<35, with: "Sony PS2 Memory Card Format 1.2.0.0".utf8)
        block.replaceSubrange(0xD0..<0x150, with: Data(repeating: 0xFF, count: 0x80))
        // Page and block sizes, clusters, first and last data cluster, backup blocks, FAT cluster, card type.
        for (offset, value) in [(0x28, 0x0002_0200), (0x2C, 0xFF00_0010), (0x30, 8192), (0x34, 41), (0x38, 8135),
                                (0x40, 1023), (0x44, 1022), (0x50, 8), (0x150, 0x5202)] {
            for byte in 0..<4 { block[offset + byte] = UInt8(value >> (8 * byte) & 0xFF) }
        }
        return block
    }
}
