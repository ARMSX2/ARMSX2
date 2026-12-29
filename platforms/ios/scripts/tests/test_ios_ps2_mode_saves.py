# test_ios_ps2_mode_saves.py — PS2 Mode's memory cards: read, and their saves copied, deleted and formatted
# SPDX-License-Identifier: GPL-3.0+

import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import SWIFT, block, bridge_text, read

# The core's card conversion, which is not built here, as plain code over the same two forms of a card.
CONVERSION = r"""
import Foundation

func convertCard(_ from: URL, _ to: URL) -> Bool {
    guard PS2MemoryCard.isFormatted(from), let held = PS2MemoryCard(from)?.contents() else { return false }
    if PS2MemoryCard.isFolder(from) {
        try! cardImage(held).write(to: to)
    } else {
        try! FileManager.default.createDirectory(at: to, withIntermediateDirectories: true)
        try! cardImage([:]).prefix(512).write(to: to.appendingPathComponent("_pcsx2_superblock"))
        for (path, bytes) in held.sorted(by: { $0.key < $1.key }) {
            let place = to.appendingPathComponent(path)
            if path.hasSuffix("/") {
                try! FileManager.default.createDirectory(at: place, withIntermediateDirectories: true)
            } else {
                try! Data(bytes).write(to: place)
            }
        }
    }
    return true
}
"""

CHECKS = r"""
import Foundation

func le(_ value: Int, _ bytes: Int) -> [UInt8] { (0..<bytes).map { UInt8(truncatingIfNeeded: value >> ($0 * 8)) } }

/// An 8 MB card with `contents` (folders one deep), its files' clusters far apart so only the FAT finds
/// them. The spare bytes of each page are junk, which a reader must step over.
func cardImage(_ contents: [String: [UInt8]], ecc: Bool = true, mode: Int = 0x8427) -> Data {
    var data = [UInt8](repeating: 0xFF, count: 8_192 * 1_024)
    func put(_ at: Int, _ bytes: [UInt8]) { data.replaceSubrange(at..<at + bytes.count, with: bytes) }
    let name = Array("Sony PS2 Memory Card Format 1.2.0.0".utf8)
    put(0, name + [UInt8](repeating: 0, count: 0x28 - name.count) + le(512, 2) + le(2, 2) + le(16, 2) + le(0xFF00, 2))
    put(0x30, [8_192, 41, 8_135, 0, 1_023, 1_022, 0, 0, 8].flatMap { le($0, 4) })
    put(0x54, [UInt8](repeating: 0, count: 124))
    put(0x150, [2, 0x2B, 0, 0])
    for i in 0..<32 { put(8 * 1_024 + i * 4, le(9 + i, 4)) }
    for i in 0..<8_192 { put(9 * 1_024 + i * 4, le(0x7FFF_FFFF, 4)) }
    var free = 0, used = Set<Int>()
    func store(_ bytes: [UInt8]) -> Int {
        guard !bytes.isEmpty else { return 0xFFFF_FFFF }
        let chain = stride(from: 0, to: bytes.count, by: 1_024).map { _ -> Int in
            while used.contains(free) { free = (free + 1) % 8_135 }
            let taken = free
            used.insert(taken)
            free = (free + 2_711) % 8_135
            return taken
        }
        for (i, cluster) in chain.enumerated() {
            put((41 + cluster) * 1_024, Array(bytes[(i * 1_024)..<min(bytes.count, (i + 1) * 1_024)]))
            put(9 * 1_024 + cluster * 4, le(i + 1 < chain.count ? 0x8000_0000 | chain[i + 1] : 0xFFFF_FFFF, 4))
        }
        return chain[0]
    }
    func entry(_ name: String, _ mode: Int, _ length: Int, _ cluster: Int) -> [UInt8] {
        let time: [UInt8] = [0, 42, 8, 20, 28, 11] + le(2004, 2)
        let head = le(mode, 4) + le(length, 4) + time + le(cluster, 4) + le(0, 4) + time
        return head + [UInt8](repeating: 0, count: 0x20) + Array(name.utf8) + [UInt8](repeating: 0, count: 0x1C0 - name.utf8.count)
    }
    let saves = contents.keys.filter { $0.hasSuffix("/") }.sorted()
    let rootLength = (saves.count + 2) * 512
    // The root comes first, at cluster 0; filled in once its saves are placed.
    _ = store([UInt8](repeating: 0, count: rootLength))
    var root = entry(".", 0x8427, saves.count + 2, 0) + entry("..", 0x8427, 0, 0)
    for save in saves {
        let files = contents.keys.filter { $0.hasPrefix(save) && $0 != save }.sorted()
        var folder = entry(".", 0x8427, 0, 0) + entry("..", 0x8427, 0, 0)
        for file in files { folder += entry(String(file.dropFirst(save.count)), 0x8497, contents[file]!.count, store(contents[file]!)) }
        root += entry(String(save.dropLast()), mode, files.count + 2, store(folder))
    }
    var cluster = 0
    for i in stride(from: 0, to: root.count, by: 1_024) {
        put((41 + cluster) * 1_024, Array(root[i..<min(root.count, i + 1_024)]))
        let at = 9 * 1_024 + cluster * 4
        cluster = (0..<3).reduce(0) { $0 | Int(data[at + $1]) << ($1 * 8) }
    }
    guard ecc else { return Data(data) }
    var raw = Data(capacity: 16_384 * 528)
    for page in 0..<16_384 {
        raw.append(contentsOf: data[(page * 512)..<(page * 512 + 512)])
        raw.append(Data(repeating: 0xEE, count: 16))
    }
    return raw
}

func save(_ folder: String, _ title: String, size: Int, seed: Int) -> [String: [UInt8]] {
    var sys = Array("PS2D".utf8) + [UInt8](repeating: 0, count: 960)
    sys.replaceSubrange(6..<8, with: le(title.utf8.count, 2))
    sys.replaceSubrange(0xC0..<0xC0 + title.utf8.count, with: Array(title.utf8))
    sys.replaceSubrange(0x104..<0x10C, with: Array("ICON.icn".utf8))
    return ["\(folder)/": [], "\(folder)/icon.sys": sys, "\(folder)/icon.icn": [1, 2, 3], "\(folder)/empty": [],
            "\(folder)/\(folder)": (0..<size).map { UInt8(truncatingIfNeeded: $0 &* 31 &+ $0 >> 8 &+ seed) }]
}

// MARK: What PS2 Mode has around these files

enum PS2Covers {
    struct Save {
        let sys: PS2IconSys?
        let icon: PS2Icon?
        let modified: Date
        let sizeKB: Int
        let isProtected, isPS1: Bool
    }
}

enum PS2MenuButton { case cross, circle }
enum PS2Menus { static func cardName(_ slot: Int) -> String { "Card \(slot)" } }
func ps2Text(_ key: String, _ arguments: CVarArg...) -> String { String(format: key, arguments: arguments) }

@MainActor
final class PS2Controller {
    enum Sound { case sideways, enter, back, error }
    var cardTask: PS2CardTask?
    var frame: Float = 0
    var sounds: [Sound] = []
    func onSound(_ sound: Sound) { sounds.append(sound) }
}

enum ARMSX2Bridge {
    nonisolated(unsafe) static var isClosed = true, backsUp = true, kept: [Data] = [], workplaces: Set<String> = []
    /// Done to what a conversion made, to see a bad one refused.
    nonisolated(unsafe) static var afterConversion: ((URL) -> Void)?

    static func areMemoryCardsClosed() -> Bool { isClosed }

    static func convertMemoryCard(atPath from: String, toPath to: String) -> Bool {
        let place = URL(fileURLWithPath: to)
        workplaces.insert(place.deletingLastPathComponent().path)
        guard convertCard(URL(fileURLWithPath: from), place) else { return false }
        afterConversion?(place)
        return true
    }

    static func backUpMemoryCard(atPath path: String) -> Bool {
        guard backsUp, PS2MemoryCard.isFormatted(URL(fileURLWithPath: path)) else { return false }
        kept.append((try? Data(contentsOf: URL(fileURLWithPath: path))) ?? Data())
        return true
    }
}

@main struct Checks {
    static let home = URL(fileURLWithPath: CommandLine.arguments[1]), cards = home.appendingPathComponent("memcards")
    static let a = save("BASLUS-20776one", "One", size: 5_000, seed: 1), b = save("BESLES-50003two", "Two", size: 70_000, seed: 2)
    static let c = save("BISLPM-65000three", "Three", size: 300_000, seed: 3)

    static func card(_ name: String, _ data: Data) -> URL {
        let url = cards.appendingPathComponent(name)
        try! data.write(to: url)
        return url
    }

    static func folderCard(_ name: String, _ contents: [String: [UInt8]]) -> URL {
        let url = cards.appendingPathComponent(name)
        try? FileManager.default.removeItem(at: url)
        precondition(convertCard(card("made.ps2", cardImage(contents)), url))
        return url
    }

    static func held(_ url: URL) -> [String: [UInt8]] { PS2MemoryCard(url)!.contents()! }

    static func reading() {
        for ecc in [true, false] {
            let url = card("read.ps2", cardImage(a.merging(b) { $1 }, ecc: ecc))
            let card = PS2MemoryCard(url)!
            precondition(PS2MemoryCard.isFormatted(url) && card.contents() == a.merging(b) { $1 })
            precondition(card.saveNames == ["BASLUS-20776one", "BESLES-50003two"] && card.contents(of: "BASLUS-20776one") == a)
            precondition(card.contents(without: "BASLUS-20776one") == b && card.contents(of: "none") == nil)
            precondition(PS2MemoryCard.saves(url).map(\.title) == ["One", "Two"])
            let one = PS2MemoryCard.save(url, "BASLUS-20776one")!
            // 5 KB of data, icon.sys, the icon, an empty file, and six entries two to a cluster.
            precondition(one.sizeKB == 5 + 1 + 1 + 3 && !one.isProtected && one.sys!.title == "One")
            // 20:08:42 in Japan.
            precondition(one.modified == ISO8601DateFormatter().date(from: "2004-11-28T11:08:42Z"))
            // The root's four entries, then the two saves.
            precondition(card.freeKB == 7_998 + 1 - 2 - 10 - (69 + 1 + 1 + 3), "\(card.freeKB!)")
        }
        precondition(PS2MemoryCard(card("empty.ps2", cardImage([:])))!.freeKB == 7_998)

        // The console's play history: one for each region's system folder, and none from any other save.
        let played = card("history.ps2", cardImage([
            "BADATA-SYSTEM/": [], "BADATA-SYSTEM/history": [1, 2], "BEDATA-SYSTEM/": [], "BEDATA-SYSTEM/history": [3],
            "BIDATA-SYSTEM/": [], "BIDATA-SYSTEM/icon.sys": [4], "BASLUS-20776/": [], "BASLUS-20776/history": [5],
        ]))
        precondition(PS2MemoryCard.histories(played) == [[1, 2], [3]], "\(PS2MemoryCard.histories(played))")
        precondition(PS2MemoryCard.save(card("flags.ps2", cardImage(a, mode: 0x942F)), "BASLUS-20776one").map { [$0.isProtected, $0.isPS1] } == [true, true])
        let blank = card("blank.ps2", Data(repeating: 0xFF, count: 8_650_752))
        precondition(!PS2MemoryCard.isFormatted(blank) && PS2MemoryCard(blank) == nil && PS2MemoryCard.saves(blank).isEmpty)

        // Cut short or damaged anywhere, a card is read in part or refused, never a crash.
        let whole = cardImage(a.merging(b) { $1 })
        func look(_ data: Data) {
            let url = card("damaged.ps2", data)
            _ = (PS2MemoryCard.saves(url), PS2MemoryCard.save(url, "BASLUS-20776one"), PS2MemoryCard(url)?.freeKB, PS2MemoryCard(url)?.contents())
        }
        for length in [0, 1, 27, 512, 528, 4_000, 9_000, 45_000, 528 * 1_024, 3_000_000, 8_650_751] { look(whole.prefix(length)) }
        var random = SystemRandomNumberGenerator()
        for _ in 0..<60 {
            var data = whole
            for _ in 0..<40 {
                // In the superblock, the FAT and the root, where it hurts.
                let at = [Int.random(in: 0x28..<0x160, using: &random), Int.random(in: 8_448..<9_600, using: &random), Int.random(in: 43_296..<44_352, using: &random)]
                data[at.randomElement()!] = UInt8.random(in: 0...255, using: &random)
            }
            look(data)
        }

        // A file said to be longer than the card, in a chain that loops, is not read round and round.
        var looped = cardImage(a, ecc: false)
        let entry = looped.range(of: Data("icon.icn".utf8))!.lowerBound - 0x40
        let cluster = (0..<4).reduce(0) { $0 | Int(looped[entry + 0x10 + $1]) << ($1 * 8) }
        looped.replaceSubrange(0x30..<0x34, with: le(1 << 22, 4))
        looped.replaceSubrange(9 * 1_024 + cluster * 4..<9 * 1_024 + cluster * 4 + 4, with: le(0x8000_0000 | cluster, 4))
        looped.replaceSubrange(entry + 4..<entry + 8, with: le(looped.count + 1, 4))
        precondition(PS2MemoryCard(card("looped.ps2", looped))!.contents() == nil)
    }

    static func changing() {
        let one = "BASLUS-20776one", two = "BESLES-50003two", three = "BISLPM-65000three"
        let both = a.merging(b) { $1 }, other = save(one, "Older", size: 2_000, seed: 9)
        // Every pairing of a file card and a folder card, on a card with a save of its own.
        for (from, to) in [(card("f1.ps2", cardImage(both)), card("t1.ps2", cardImage(c))), (card("f2.ps2", cardImage(both)), folderCard("t2.ps2", c)),
                           (folderCard("f3.ps2", both), card("t3.ps2", cardImage(c))), (folderCard("f4.ps2", both), folderCard("t4.ps2", c))] {
            ARMSX2Bridge.kept = []
            let before = try? Data(contentsOf: to)
            precondition(PS2Saves.copy(one, from: from, to: to) == .ok)
            precondition(held(to) == a.merging(c) { $1 } && held(from) == both)
            precondition(ARMSX2Bridge.kept == [before ?? Data()], "the card was not kept as it was")
            precondition(PS2Saves.has(one, on: to) && PS2Saves.copy(one, from: from, to: to) == .exists)
            precondition(PS2Saves.delete(three, from: to) == .ok && held(to) == a)
            precondition(PS2Saves.delete(three, from: to) == .failed && held(to) == a)
        }
        // Written over, the save there before leaves nothing of itself.
        for to in [card("o1.ps2", cardImage(other.merging(c) { $1 })), folderCard("o2.ps2", other.merging(c) { $1 })] {
            precondition(PS2Saves.copy(one, from: card("f1.ps2", cardImage(both)), to: to, overwriting: true) == .ok && held(to) == a.merging(c) { $1 })
        }
        let source = card("f1.ps2", cardImage(both))
        precondition(PS2Saves.copy(one, from: source, to: source, overwriting: true) == .failed && held(source) == both)
        for name in ["", ".", "..", "../x", "_pcsx2_superblock", "none"] { precondition(PS2Saves.delete(name, from: source) == .failed && held(source) == both) }
        precondition(PS2Saves.copy(one, from: card("p.ps2", cardImage(a, mode: 0x842F)), to: card("t.ps2", cardImage([:]))) == .protected)
        precondition(PS2Saves.copy(one, from: source, to: card("blank.ps2", Data(repeating: 0xFF, count: 8_650_752))) == .unformatted)
        precondition(PS2Saves.delete(one, from: card("plain.ps2", cardImage(a, ecc: false))) == .unsupported)

        // The core walks folders with no limit: a card with a folder that never ends, or one that has lost its
        // "..", is not given to it, and stays as it is.
        for (at, bytes) in [(39 * 528 + 92, [0xFF, 0xFF, 0xFF, 0x7F]), (83 * 528 + 0x40, [0x78])] as [(Int, [UInt8])] {
            var data = cardImage(a)
            data.replaceSubrange(at..<at + bytes.count, with: bytes)
            let damaged = card("endless.ps2", data), well = card("well.ps2", cardImage(b))
            precondition(PS2MemoryCard(well)!.isSound && !PS2MemoryCard(damaged)!.isSound && PS2MemoryCard(damaged)!.contents() == a)
            precondition(PS2Saves.copy(one, from: damaged, to: well) == .failed && PS2Saves.copy(two, from: well, to: damaged) == .failed)
            precondition(PS2Saves.delete(one, from: damaged) == .failed && held(well) == b)
            precondition(try! Data(contentsOf: damaged) == data)
        }

        // The core makes a path of every name: one that leaves the card's folder is not given to it either.
        for name in ["\(one)/../../Mcd001.ps2", "../../memcards/", "/"] {
            let crafted = card("crafted.ps2", cardImage(a.merging([name: []]) { $1 })), well = card("well.ps2", cardImage(b))
            precondition(PS2MemoryCard(crafted)!.saveNames.contains(one) && !PS2MemoryCard(crafted)!.isSound, name)
            precondition(PS2Saves.copy(one, from: crafted, to: well) == .failed && PS2Saves.delete(one, from: crafted) == .failed && held(well) == b)
        }

        // Names a file can't have are the core's "_" on both sides.
        var odd = a
        odd["\(one)/a:b. "] = [1, 2]
        for to in [card("odd1.ps2", cardImage(c)), folderCard("odd2.ps2", c)] {
            precondition(PS2Saves.copy(one, from: card("odd.ps2", cardImage(odd)), to: to) == .ok && held(to)["\(one)/a_b__"] == [1, 2])
        }

        // An imported save's files have the names of the card itself, GTA III's with dots at the end. They count as the
        // core's names, over the empty file the core may have left there, but not over what a game has saved since.
        for (left, newer) in [(nil, false), ([], false), ([9], true)] as [([UInt8]?, Bool)] {
            let from = folderCard("imported.ps2", a), place = from.appendingPathComponent("\(one)/1 'S.A.M.'")
            try! Data([1, 2]).write(to: URL(fileURLWithPath: place.path + "..."))
            if let left { try! Data(left).write(to: URL(fileURLWithPath: place.path + "___")) }
            for to in [card("dots1.ps2", cardImage(c)), folderCard("dots2.ps2", c)] {
                precondition(PS2Saves.copy(one, from: from, to: to) == .ok && held(to)["\(one)/1 'S.A.M.'___"] == (newer ? [9] : [1, 2]))
                precondition(held(to).count == a.count + 1 + c.count)
            }
        }

        // A card with 7,500 KB on it takes no 600 KB save.
        let full = save("BASLUS-11111full", "Full", size: 7_500 * 1_024, seed: 4), large = save("BASLUS-22222large", "Large", size: 600 * 1_024, seed: 5)
        for to in [card("full1.ps2", cardImage(full)), folderCard("full2.ps2", full)] {
            precondition(PS2Saves.copy("BASLUS-22222large", from: card("large.ps2", cardImage(large)), to: to) == .noSpace && held(to) == full)
        }

        // Whatever goes wrong, the card is as it was, to the byte, with nothing left beside it.
        let target = card("safe.ps2", cardImage(b.merging(c) { $1 })), original = try! Data(contentsOf: target)
        func refused(_ what: String, _ set: () -> Void) {
            for change in [{ PS2Saves.copy(one, from: source, to: target) }, { PS2Saves.delete(three, from: target) }] {
                set()
                precondition(change() != .ok, what)
                (ARMSX2Bridge.isClosed, ARMSX2Bridge.backsUp, ARMSX2Bridge.afterConversion) = (true, true, nil)
                precondition(try! Data(contentsOf: target) == original, what)
                precondition(!FileManager.default.fileExists(atPath: target.path + ".part"), what)
            }
        }
        func isImage(_ url: URL) -> Bool { !PS2MemoryCard.isFolder(url) }
        refused("a game is running") { ARMSX2Bridge.isClosed = false }
        refused("no backup") { ARMSX2Bridge.backsUp = false }
        refused("a game started meanwhile") { ARMSX2Bridge.afterConversion = { if isImage($0) { ARMSX2Bridge.isClosed = false } } }
        refused("the new card is cut short") { ARMSX2Bridge.afterConversion = { if isImage($0) { try! cardImage(a).prefix(4_000_000).write(to: $0) } } }
        refused("the new card has lost a save") { ARMSX2Bridge.afterConversion = { if isImage($0) { try! cardImage([:]).write(to: $0) } } }
        refused("another save came out wrong") {
            ARMSX2Bridge.afterConversion = { url in
                guard isImage(url) else { return }
                var wrong = held(url)
                wrong["BESLES-50003two/BESLES-50003two"]![69_999] ^= 1
                try! cardImage(wrong).write(to: url)
            }
        }
        refused("the folder has lost a save's file") {
            ARMSX2Bridge.afterConversion = { url in
                guard !isImage(url) else { return }
                for name in [one, two, three] { try? FileManager.default.removeItem(at: url.appendingPathComponent("\(name)/icon.sys")) }
            }
        }
        refused("the folder never came") { ARMSX2Bridge.afterConversion = { try! FileManager.default.removeItem(at: $0) } }
        // Changed by something else while the new card was made: that change stays.
        ARMSX2Bridge.afterConversion = { if isImage($0) { try! cardImage(b).write(to: target) } }
        precondition(PS2Saves.delete(three, from: target) == .failed && held(target) == b)
        ARMSX2Bridge.afterConversion = nil
        // A folder card that can't be backed up or is in use is not touched.
        let folder = folderCard("safe2.ps2", c)
        ARMSX2Bridge.backsUp = false
        precondition(PS2Saves.copy(one, from: source, to: folder) == .failed && PS2Saves.delete(three, from: folder) == .failed && held(folder) == c)
        ARMSX2Bridge.backsUp = true
        precondition(PS2Saves.copy(two, from: source, to: folder) == .ok && held(folder) == b.merging(c) { $1 })
    }

    /// Input validation: a name on a card is data, never a place. Whatever a save or a file in it is called,
    /// nothing is written but on the card copied to.
    static func names() {
        let one = "BASLUS-20776one", outside = home.appendingPathComponent("outside")
        try! FileManager.default.createDirectory(at: outside, withIntermediateDirectories: true)
        try! Data([7]).write(to: outside.appendingPathComponent("kept"))
        /// Every file under `home`, and what is in it, but for `card`.
        func others(than card: URL) -> [String: Data] {
            var all: [String: Data] = [:]
            for path in try! FileManager.default.subpathsOfDirectory(atPath: home.path) {
                let url = home.appendingPathComponent(path)
                if url.path != card.path, !url.path.hasPrefix(card.path + "/") { all[path] = (try? Data(contentsOf: url)) ?? Data() }
            }
            return all
        }
        let long = String(repeating: "n", count: 200)
        let bad = ["..", ".", "../x", "../../outside/kept", "a/../../../outside/new", "a/b", "/", outside.path + "/new", "/tmp/ps2-name", "", long]
        for name in bad {
            // As a save beside a good one, and as a file in a save.
            let cards = [a.merging(["\(name)/": []]) { $1 }, a.merging(["\(one)/\(name)": [1, 2, 3]]) { $1 }].map { cardImage($0) }
            for (index, data) in cards.enumerated() {
                let from = card("names.ps2", data)
                for to in [card("names-to.ps2", cardImage(b)), folderCard("names-to-folder.ps2", b)] {
                    let before = others(than: to)
                    for folder in Set([name, String(name.prefix(32)), one]) {
                        let done = PS2Saves.copy(folder, from: from, to: to, overwriting: true)
                        let saves = Set(PS2MemoryCard.saveNames(to)), wanted: Set = done == .ok ? ["BESLES-50003two", folder] : ["BESLES-50003two"]
                        precondition(saves.isSuperset(of: ["BESLES-50003two"]) && wanted.isSubset(of: saves), "\(name) \(index) \(done)")
                        precondition(!["", ".", ".."].contains(folder) && !folder.contains("/") || done == .failed, "\(name) \(index) \(done)")
                    }
                    precondition(others(than: to) == before, "\(name) \(index): written outside the card")
                    precondition(held(to).filter { $0.key.hasPrefix("BESLES") } == b, "\(name) \(index)")
                }
            }
        }
        precondition(!FileManager.default.fileExists(atPath: "/tmp/ps2-name"))
        // Names a card does have still copy, to the byte.
        let good = card("names.ps2", cardImage(a.merging(c) { $1 }))
        for to in [card("names-to.ps2", cardImage(b)), folderCard("names-to-folder.ps2", b)] {
            precondition(PS2Saves.copy(one, from: good, to: to) == .ok && held(to) == a.merging(b) { $1 })
        }
    }

    static func formatting() {
        let blank = card("new.ps2", Data(repeating: 0xFF, count: 8_650_752))
        let backups = home.appendingPathComponent("memcard-backups")
        precondition(PS2Saves.format(blank) == .ok && held(blank).isEmpty && PS2MemoryCard(blank)!.freeKB == 7_998)
        precondition(!FileManager.default.fileExists(atPath: backups.path), "a card never written to was kept")
        precondition(PS2Saves.copy("BASLUS-20776one", from: card("f1.ps2", cardImage(a)), to: blank) == .ok && held(blank) == a)
        // A formatted card is never formatted.
        precondition(PS2Saves.format(blank) == .ok && held(blank) == a)
        // One that lost its superblock is kept as it was.
        var lost = cardImage(a)
        lost.replaceSubrange(0..<64, with: Data(count: 64))
        precondition(PS2Saves.format(card("lost.ps2", lost)) == .ok && held(cards.appendingPathComponent("lost.ps2")).isEmpty)
        let kept = backups.appendingPathComponent("lost.ps2")
        precondition(try! Data(contentsOf: kept.appendingPathComponent(FileManager.default.contentsOfDirectory(atPath: kept.path)[0])) == lost)
        precondition(PS2Saves.format(card("small.ps2", Data(count: 131_072))) == .unsupported)

        let folder = cards.appendingPathComponent("newfolder.ps2"), block = folder.appendingPathComponent("_pcsx2_superblock")
        try! FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        try! Data().write(to: block)
        precondition(PS2Saves.format(folder) == .ok && PS2MemoryCard.isFormatted(folder) && PS2MemoryCard(folder)!.freeKB == 7_998)
        precondition(try! Data(contentsOf: block).count == 8_192)
        precondition(PS2Saves.copy("BASLUS-20776one", from: card("f1.ps2", cardImage(a)), to: folder) == .ok && held(folder) == a)
        try! Data().write(to: block)
        precondition(PS2Saves.format(folder) == .unsupported && held(folder) == a)
    }

    @MainActor static func asking() async {
        let source = card("ask1.ps2", cardImage(a.merging(b) { $1 })), target = card("ask2.ps2", cardImage(c))
        let controller = PS2Controller()
        var ends: [PS2Saves.Result?] = []
        func ask(_ kind: PS2CardTask.Kind, _ folder: String? = "BASLUS-20776one") -> PS2CardTask {
            let task = PS2CardTask(kind, controller: controller, card: (1, source), folder: folder, target: kind == .copy ? (2, target) : nil) { ends.append($0) }
            (controller.cardTask, controller.sounds) = (task, [])
            return task
        }
        /// Fields pass until it is over; the count of them.
        func wait(_ task: PS2CardTask, _ line: String) async -> Float {
            let start = controller.frame
            while task.footLine == line {
                try? await Task.sleep(for: .milliseconds(2))
                controller.frame += 1
                precondition(controller.frame - start < 20_000)
            }
            return controller.frame - start
        }

        // Where, then Are you sure? on Yes, then the change, at the BIOS's pace.
        var task = ask(.copy)
        precondition(task.isChoosingTarget && task.targetName == "Card 2" && task.footLine == "Select destination for copying to.")
        task.move(controller, 1)
        precondition(task.isYes && controller.sounds.isEmpty)
        task.confirm(controller)
        precondition(task.isAsking && task.isYes && task.footLine == nil && task.hints.count == 2)
        task.move(controller, 1)
        task.move(controller, 1)
        precondition(!task.isYes && controller.sounds == [.enter, .sideways])
        task.move(controller, -1)
        task.confirm(controller)
        precondition(!task.isAsking && task.hints.isEmpty && task.copyShown == 0.55)
        // Nothing answers while it runs.
        task.back(controller)
        task.confirm(controller)
        precondition(controller.cardTask === task)
        // 110 fields, and 40 more as the copy's icon stands up.
        let fields = await wait(task, "Copying... Do not remove memory cards.")
        precondition(fields >= 150 && task.footLine == "Copy completed." && task.copyShown == 1 && task.hints.map(\.label) == ["Back"])
        task.back(controller)
        precondition(controller.cardTask == nil && ends == [.ok] && controller.sounds.last == .back && PS2Saves.has("BASLUS-20776one", on: target))

        // There already: asked again, from No.
        task = ask(.copy)
        task.confirm(controller)
        task.confirm(controller)
        precondition(task.isAsking && !task.isYes && task.footLine == "Do you wish to overwrite previous data?")
        task.confirm(controller)
        precondition(controller.cardTask == nil && ends == [.ok, nil])

        // Delete starts on No, and its icon shrinks away.
        task = ask(.delete)
        precondition(task.isAsking && !task.isYes && task.iconLeft == 1)
        task.move(controller, -1)
        task.confirm(controller)
        controller.frame += 63
        precondition(task.iconLeft == 0.5)
        _ = await wait(task, "Deleting... Do not remove memory card.")
        precondition(task.footLine == "Delete completed." && task.iconLeft == 0 && held(source) == b)
        task.back(controller)

        // What went wrong is said, and the icon is back.
        ARMSX2Bridge.isClosed = false
        task = ask(.delete, "BESLES-50003two")
        task.move(controller, -1)
        task.confirm(controller)
        _ = await wait(task, "Deleting... Do not remove memory card.")
        ARMSX2Bridge.isClosed = true
        precondition(task.footLine == "The memory card could not be changed. It is as it was." && task.iconLeft == 1 && controller.sounds.last == .error)
        task.back(controller)
        precondition(ends == [.ok, nil, .ok, .failed] && held(source) == b)
    }

    static func main() async {
        try! FileManager.default.createDirectory(at: cards, withIntermediateDirectories: true)
        reading()
        changing()
        names()
        formatting()
        await asking()
        precondition(!ARMSX2Bridge.workplaces.isEmpty && !ARMSX2Bridge.workplaces.contains { FileManager.default.fileExists(atPath: $0) }, "work left behind")
        print("OK")
    }
}
"""


class TestPS2ModeSaves(unittest.TestCase):
    def test_saves(self):
        names = ("PS2Bios.swift", "PS2Icon.swift", "PS2MemoryCard.swift", "PS2Saves.swift", "PS2CardTask.swift")
        with tempfile.TemporaryDirectory() as folder:
            checks, conversion = Path(folder) / "Checks.swift", Path(folder) / "Conversion.swift"
            checks.write_text(CHECKS, encoding="utf-8")
            conversion.write_text(CONVERSION, encoding="utf-8")
            binary, home = Path(folder) / "checks", Path(folder) / "home"
            built = subprocess.run(["xcrun", "swiftc", "-D", "ARMSX2_PS2_MODE", "-O", "-assert-config", "Debug", "-swift-version", "6", "-parse-as-library", "-o", str(binary),
                                    *(str(SWIFT / "PS2Mode" / name) for name in names), str(checks), str(conversion)],
                                   capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            ran = subprocess.run([str(binary), str(home)], capture_output=True, text=True)
            self.assertEqual((ran.returncode, ran.stdout.strip()), (0, "OK"), ran.stderr[:2000])

    def test_the_real_conversion_marks_the_card_as_changed(self):
        """Saves can move in it. With the old mark a state from before kept the game's old table of the card."""
        convert = block(bridge_text(), "+ (BOOL)convertMemoryCardAtPath:")
        self.assertLess(convert.index("memcpy(data.data() + 0x210, &mark"), convert.index("WriteBinaryFile("))

    def test_a_blank_card_can_be_replaced(self):
        """The core backs up formatted cards only, so Replace always failed on one that was never used."""
        self.assertIn("PS2Saves.keep(old.file)", block(read(SWIFT / "PS2Mode/PS2Cards.swift"), "private func replace("))


if __name__ == "__main__":
    unittest.main()
