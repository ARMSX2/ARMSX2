// PS2Saves.swift — saves copied and deleted, and cards formatted, as the PS2's Browser does it
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation

/// A folder card's saves are folders, changed as such. An 8 MB file card is made into a folder card by
/// the core, changed there, and made back into a file card; everything on the new one is read back and
/// compared before it takes the old one's place. The card is kept in its backups first, and its file
/// system is only ever written by the core. Blocks: never on the main thread.
enum PS2Saves {
    enum Result: Sendable {
        case ok, noSpace, exists, unformatted, unsupported, protected, failed
    }

    /// 16384 pages of 512 + 16 bytes, and the KB the core lets a folder card fill.
    private static let cardBytes = 16_384 * 528, cardKB = 7_999
    private static var files: FileManager { .default }
    private static let lock = NSLock()

    /// Whether `card` has a save in `folder` already; Copy then asks before it writes over it.
    static func has(_ folder: String, on card: URL) -> Bool { PS2MemoryCard.saveNames(card).contains(folder) }

    static func copy(_ folder: String, from: URL, to: URL, overwriting: Bool = false) -> Result {
        work { temporary in
            guard isPlain(folder), from.standardizedFileURL.path != to.standardizedFileURL.path else { return .failed }
            if PS2MemoryCard.save(from, folder)?.isProtected == true { return .protected }
            guard PS2MemoryCard.isFormatted(to) else { return .unformatted }
            guard isSupported(from), isSupported(to) else { return .unsupported }
            let original = PS2MemoryCard.isFolder(to) ? nil : try Data(contentsOf: to)
            guard let save = PS2MemoryCard(from)?.contents(of: folder), let target = PS2MemoryCard(to) else { return .failed }
            if target.saveNames.contains(folder), !overwriting { return .exists }

            guard let source = asFolder(from, temporary.appendingPathComponent("from")),
                  let card = asFolder(to, temporary.appendingPathComponent("to")) else { return .failed }
            // Copied aside and compared first: a copy cut short by a full disk never reaches the card.
            let aside = temporary.appendingPathComponent("save")
            try files.createDirectory(at: aside, withIntermediateDirectories: true)
            let staged = aside.appendingPathComponent(folder), place = card.appendingPathComponent(folder)
            try files.copyItem(at: source.appendingPathComponent(folder), to: staged)
            guard let copied = PS2MemoryCard(aside), copied.contents() == save, let room = PS2MemoryCard(card) else { return .failed }
            // The save it replaces gives its room back.
            let freed = room.usedKB(by: folder), wanted = copied.usedKB(by: folder)
            // One more for the card's own list, which a new save may make longer.
            if room.usedKB - freed + wanted + 1 > cardKB { return .noSpace }

            if let original {
                guard let others = target.contents(without: folder) else { return .failed }
                try put(staged, at: place)
                return try finish(card, as: to, was: original, holding: others.merging(save) { $1 }, in: temporary, short: .noSpace)
            }
            guard ARMSX2Bridge.backUpMemoryCard(atPath: to.path), ARMSX2Bridge.areMemoryCardsClosed() else { return .failed }
            try put(staged, at: place)
            return .ok
        }
    }

    static func delete(_ folder: String, from card: URL) -> Result {
        work { temporary in
            guard isPlain(folder) else { return .failed }
            guard isSupported(card) else { return .unsupported }
            guard has(folder, on: card) else { return .failed }
            let deleted = temporary.appendingPathComponent("deleted")
            if PS2MemoryCard.isFolder(card) {
                guard ARMSX2Bridge.backUpMemoryCard(atPath: card.path), ARMSX2Bridge.areMemoryCardsClosed() else { return .failed }
                // Moved off the card in one step, so it is never left with half a save.
                try files.moveItem(at: card.appendingPathComponent(folder), to: deleted)
                return .ok
            }
            let original = try Data(contentsOf: card)
            guard let others = PS2MemoryCard(card)?.contents(without: folder),
                  let changed = asFolder(card, temporary.appendingPathComponent("card")) else { return .failed }
            try files.moveItem(at: changed.appendingPathComponent(folder), to: deleted)
            return try finish(changed, as: card, was: original, holding: others, in: temporary, short: .failed)
        }
    }

    /// Formats a card that is not, as the BIOS does when it opens one. A folder card with folders in it
    /// is left alone.
    static func format(_ card: URL) -> Result {
        work { temporary in
            if PS2MemoryCard.isFormatted(card) { return .ok }
            if PS2MemoryCard.isFolder(card) {
                let names = try files.contentsOfDirectory(atPath: card.path)
                guard names.allSatisfy({ $0.hasPrefix(PS2MemoryCard.ownPrefix) }) else { return .unsupported }
                let block = card.appendingPathComponent("_pcsx2_superblock")
                try keepUnformatted(block, of: card)
                guard ARMSX2Bridge.areMemoryCardsClosed() else { return .failed }
                try Data(formattedBlock).write(to: block, options: .atomic)
                return PS2MemoryCard.isFormatted(card) ? .ok : .failed
            }
            guard isSupported(card) else { return .unsupported }
            let original = try Data(contentsOf: card)
            let empty = temporary.appendingPathComponent("card")
            try files.createDirectory(at: empty, withIntermediateDirectories: true)
            try Data(formattedBlock).write(to: empty.appendingPathComponent("_pcsx2_superblock"))
            return try finish(empty, as: card, was: original, holding: [:], in: temporary, short: .failed)
        }
    }

    // MARK: Steps

    private static func work(_ body: (URL) throws -> Result) -> Result {
        lock.withLock {
            // Never while a game has the cards open.
            guard ARMSX2Bridge.areMemoryCardsClosed() else { return .failed }
            let temporary = files.temporaryDirectory.appendingPathComponent("ps2-saves-\(UUID().uuidString)")
            defer { try? files.removeItem(at: temporary) }
            do {
                try files.createDirectory(at: temporary, withIntermediateDirectories: true)
                return try body(temporary)
            } catch {
                ps2ModeLog("memory card: \(error)")
                return .failed
            }
        }
    }

    /// A save's folder and nothing else: the name comes from a card, and is made part of a path.
    private static func isPlain(_ folder: String) -> Bool {
        !folder.isEmpty && folder != "." && folder != ".." && !folder.contains("/") && !folder.hasPrefix(PS2MemoryCard.ownPrefix)
    }

    private static func isSupported(_ card: URL) -> Bool {
        PS2MemoryCard.isFolder(card) || (try? files.attributesOfItem(atPath: card.path))?[.size] as? Int == cardBytes
    }

    private static func asFolder(_ card: URL, _ place: URL) -> URL? {
        if PS2MemoryCard.isFolder(card) { return card }
        guard PS2MemoryCard(card)?.isSound == true else { return nil }
        return ARMSX2Bridge.convertMemoryCard(atPath: card.path, toPath: place.path) ? place : nil
    }

    /// In one step, over what is there.
    private static func put(_ staged: URL, at place: URL) throws {
        if files.fileExists(atPath: place.path) {
            _ = try files.replaceItemAt(place, withItemAt: staged)
        } else {
            try files.moveItem(at: staged, to: place)
        }
    }

    /// Makes `folder` into a file card that takes `card`'s place, if it holds `expected` to the byte.
    /// `short` is what it means when something had no room on it.
    private static func finish(_ folder: URL, as card: URL, was original: Data, holding expected: [String: [UInt8]], in temporary: URL,
                               short: Result) throws -> Result {
        let made = temporary.appendingPathComponent("made.ps2")
        guard ARMSX2Bridge.convertMemoryCard(atPath: folder.path, toPath: made.path), isSupported(made), PS2MemoryCard.isFormatted(made),
              let held = PS2MemoryCard(made)?.contents() else { return .failed }
        if held != expected { return held.count < expected.count ? short : .failed }

        if PS2MemoryCard.isFormatted(card) {
            guard ARMSX2Bridge.backUpMemoryCard(atPath: card.path) else { return .failed }
        } else {
            try keepUnformatted(card, of: card)
        }
        // Written beside the card, safe on the disk, and renamed over it: the card is never half written.
        let part = card.appendingPathExtension("part")
        defer { try? files.removeItem(at: part) }
        try? files.removeItem(at: part)
        try files.copyItem(at: made, to: part)
        let handle = try FileHandle(forWritingTo: part)
        try handle.synchronize()
        try handle.close()
        guard try Data(contentsOf: part) == Data(contentsOf: made),
              // Not if a game was played, or the card changed, meanwhile.
              try Data(contentsOf: card) == original, ARMSX2Bridge.areMemoryCardsClosed(),
              rename(part.path, card.path) == 0 else { return .failed }
        return .ok
    }

    /// Before another card takes its place.
    static func keep(_ card: URL) -> Bool {
        ARMSX2Bridge.areMemoryCardsClosed() && (ARMSX2Bridge.backUpMemoryCard(atPath: card.path)
            || !PS2MemoryCard.isFormatted(card) && (try? keepUnformatted(card, of: card)) != nil)
    }

    /// The core backs up formatted cards only, and one that lost its superblock may still hold saves:
    /// it is kept as it is beside those backups. One never written to has nothing to keep.
    private static func keepUnformatted(_ file: URL, of card: URL) throws {
        guard files.fileExists(atPath: file.path), try Data(contentsOf: file).contains(where: { $0 != 0xFF }) else { return }
        let backups = card.deletingLastPathComponent().deletingLastPathComponent()
            .appendingPathComponent("memcard-backups").appendingPathComponent(card.lastPathComponent)
        try files.createDirectory(at: backups, withIntermediateDirectories: true)
        try files.copyItem(at: file, to: backups.appendingPathComponent("\(Int(Date().timeIntervalSince1970 * 1_000))-unformatted.ps2"))
    }

    /// Block 0 of an 8 MB card as the BIOS's own Format leaves it: the superblock (version 1.2.0.0,
    /// 512-byte pages, 2 to a cluster, 16 to a block, 8,192 clusters, allocatable 41 to 8,135, the root at
    /// 0, backup blocks 1,023 and 1,022, the indirect FAT at cluster 8, no bad blocks, a PS2 card with
    /// ECC), the BIOS's own words after it, and the rest erased.
    private static let formattedBlock: [UInt8] = {
        var block = [UInt8](repeating: 0xFF, count: 8_192)
        func put(_ offset: Int, _ bytes: [UInt8]) { block.replaceSubrange(offset..<offset + bytes.count, with: bytes) }
        func words(_ values: [Int]) -> [UInt8] { values.flatMap { value in (0..<4).map { UInt8(truncatingIfNeeded: value >> ($0 * 8)) } } }
        let name = Array("Sony PS2 Memory Card Format 1.2.0.0".utf8)
        put(0, name + [UInt8](repeating: 0, count: 0x28 - name.count))
        put(0x28, [0, 2, 2, 0, 16, 0, 0, 0xFF])
        put(0x30, words([8_192, 41, 8_135, 0, 1_023, 1_022, 0, 0]))
        put(0x50, words([8] + [Int](repeating: 0, count: 31)))
        put(0x150, [2, 0x2B, 0, 0] + words([0x400, 0x100, 8, -1, 0, 0, 0, 0x1F41, 0, 0]))
        return block
    }()
}
#endif
