// PS2MemoryCard.swift — the saves on a PS2 memory card, read only
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation

/// A card image (.ps2, of any size, with or without the 16 bytes of ECC after each 512-byte page) or a
/// PCSX2 folder card. A card that is unformatted, cut short or damaged gives what it can, or nothing.
/// Reads the disk: never on the main thread, but for `isFormatted` and `saveNames`.
struct PS2MemoryCard {
    struct Listing: Sendable {
        let folder, title: String
        let modified: Date
    }

    /// A card's own file system: a superblock, a FAT reached through an indirect one, and directories of
    /// 512-byte entries, all in clusters.
    private struct Image {
        let data: Data
        let stride, pagesPerCluster, clusters, firstAllocatable, allocatable, root: Int
        let indirectFAT: [Int]

        var clusterSize: Int { PS2MemoryCard.page * pagesPerCluster }
        private var entriesPerCluster: Int { clusterSize / 4 }

        init?(_ url: URL) {
            guard let data = try? Data(contentsOf: url, options: .mappedIfSafe), data.count >= PS2MemoryCard.page else { return nil }
            let block = [UInt8](data.prefix(PS2MemoryCard.page))
            guard block.starts(with: PS2MemoryCard.magic), PS2Bios.u16(block, 0x28) == PS2MemoryCard.page else { return nil }
            // With ECC a page takes 528 bytes; told by the size, as PCSX2 does.
            if data.count % 528 == 0, data.count / 528 >= 1_024 {
                stride = 528
            } else if data.count % PS2MemoryCard.page == 0 {
                stride = PS2MemoryCard.page
            } else {
                return nil
            }
            self.data = data
            (pagesPerCluster, clusters) = (PS2Bios.u16(block, 0x2A), PS2Bios.u32(block, 0x30))
            (firstAllocatable, allocatable, root) = (PS2Bios.u32(block, 0x34), PS2Bios.u32(block, 0x38), PS2Bios.u32(block, 0x3C))
            indirectFAT = (0..<32).map { PS2Bios.u32(block, 0x50 + $0 * 4) }
            guard (1...16).contains(pagesPerCluster), (1...(1 << 22)).contains(clusters) else { return nil }
        }

        /// Nil past the card's end, or the file's.
        private func offset(_ cluster: Int, _ byte: Int, _ count: Int) -> Int? {
            guard (0..<clusters).contains(cluster) else { return nil }
            let at = (cluster * pagesPerCluster + byte / PS2MemoryCard.page) * stride + byte % PS2MemoryCard.page
            return at + count <= data.count ? at : nil
        }

        private func word(_ cluster: Int, _ index: Int) -> Int? {
            guard let at = offset(cluster, index * 4, 4) else { return nil }
            return (0..<4).reduce(0) { $0 | Int(data[at + $1]) << ($1 * 8) }
        }

        func fat(_ cluster: Int) -> Int? {
            let table = cluster / entriesPerCluster
            guard cluster >= 0, indirectFAT.indices.contains(table / entriesPerCluster),
                  let at = word(indirectFAT[table / entriesPerCluster], table % entriesPerCluster) else { return nil }
            return word(at, cluster % entriesPerCluster)
        }

        /// The first `length` bytes of the chain from `start`, whole or not at all; a chain that loops ends.
        func read(_ start: Int, _ length: Int) -> [UInt8]? {
            guard (0...min(clusters * clusterSize, data.count)).contains(length) else { return nil }
            var out = [UInt8](), cluster = start
            out.reserveCapacity(length)
            while out.count < length {
                for byte in Swift.stride(from: 0, to: min(clusterSize, length - out.count), by: PS2MemoryCard.page) {
                    let count = min(PS2MemoryCard.page, length - out.count)
                    guard let at = offset(cluster + firstAllocatable, byte, count) else { return nil }
                    out.append(contentsOf: data[at..<at + count])
                }
                guard out.count < length else { break }
                // The top bit marks a cluster in use; all ones ends the chain.
                guard let next = fat(cluster), next & 0x8000_0000 != 0, next != 0xFFFF_FFFF else { return nil }
                cluster = next & 0x7FFF_FFFF
            }
            return out
        }

        /// Whether the chain from `start` is `length` bytes long and ends there.
        func ends(_ start: Int, _ length: Int) -> Bool {
            var cluster = start
            for _ in 1..<max((length + clusterSize - 1) / clusterSize, 1) {
                guard let next = fat(cluster), next & 0x8000_0000 != 0 else { return false }
                cluster = next & 0x7FFF_FFFF
            }
            return fat(cluster) == 0xFFFF_FFFF
        }
    }

    private struct Entry {
        enum Place {
            case cluster(Int), file(URL)
        }

        var name: String
        let isFolder: Bool
        let mode, length: Int
        let modified: Date
        let place: Place
    }

    private static let magic = Array("Sony PS2 Memory Card Format ".utf8), page = 512
    /// What an 8 MB card has for saves, in 1 KB clusters, and what the BIOS leaves out when it counts
    /// them: it shows 7,998 KB on a card it has just formatted, where 8,134 are free.
    private static let allocatableKB = 8_135, uncountedKB = 136
    /// The core's own files in a folder card; no part of any save.
    static let ownPrefix = "_pcsx2"

    private let image: Image?
    private let top: [Entry]

    /// Nil when there is no card to read there.
    init?(_ url: URL) {
        if Self.isFolder(url) {
            (image, top) = (nil, Self.files(in: url))
        } else if let image = Image(url), let first = Self.entries(image, image.root, 1)?.first,
                  let entries = Self.entries(image, image.root, first.length) {
            (self.image, top) = (image, Self.used(entries))
        } else {
            return nil
        }
    }

    static func isFolder(_ url: URL) -> Bool {
        var isFolder: ObjCBool = false
        return FileManager.default.fileExists(atPath: url.path, isDirectory: &isFolder) && isFolder.boolValue
    }

    /// A card the console has formatted: its superblock starts with the format's name.
    static func isFormatted(_ url: URL) -> Bool {
        let block = isFolder(url) ? url.appendingPathComponent("_pcsx2_superblock") : url
        guard let file = try? FileHandle(forReadingFrom: block) else { return false }
        defer { try? file.close() }
        return (try? file.read(upToCount: magic.count)).flatMap { $0 }.map { $0.elementsEqual(magic) } ?? false
    }

    /// The console's play histories on the card: one in each region's system folder.
    static func histories(_ url: URL) -> [[UInt8]] {
        guard let card = PS2MemoryCard(url) else { return [] }
        return card.top.filter { $0.isFolder && $0.name.wholeMatch(of: /B[A-Z]DATA-SYSTEM/) != nil }.compactMap { folder in
            card.children(of: folder).flatMap { named("history", $0) }.flatMap(card.read)
        }
    }

    static func saveNames(_ url: URL) -> [String] { PS2MemoryCard(url)?.saveNames ?? [] }

    /// The card's saves, newest first. One with no icon of its own is left out: the BIOS's "Your System
    /// Configuration" names one that lives in the console, and would be a blank page.
    static func saves(_ url: URL) -> [Listing] {
        guard let card = PS2MemoryCard(url) else { return [] }
        return card.top.compactMap { save -> Listing? in
            guard save.isFolder, let files = card.children(of: save), let sys = card.sys(files),
                  Self.named(sys.iconNormal, files) != nil else { return nil }
            return Listing(folder: save.name, title: sys.title.isEmpty ? save.name : sys.title, modified: card.modified(save, files))
        }.sorted { $0.modified > $1.modified }
    }

    /// A save's icon and what the Browser's Information shows of it.
    static func save(_ url: URL, _ folder: String) -> PS2Covers.Save? {
        guard let card = PS2MemoryCard(url), let save = card.top.first(where: { $0.isFolder && $0.name == folder }),
              let files = card.children(of: save) else { return nil }
        let sys = card.sys(files)
        return PS2Covers.Save(
            sys: sys, icon: sys.flatMap { named($0.iconNormal, files) }.flatMap(card.read).flatMap { PS2Icon($0) },
            modified: card.modified(save, files),
            // As the card counts it: whole 1 KB clusters, its folder's entries two to a cluster.
            sizeKB: files.reduce((save.length + 1) / 2) { $0 + card.clusters($1) },
            isProtected: save.mode & 0x0008 != 0, isPS1: save.mode & 0x1000 != 0)
    }

    var saveNames: [String] { top.filter(\.isFolder).map(\.name) }

    /// The space left for saves as the BIOS shows it; nil when the card's table can't be read.
    var freeKB: Int? {
        guard let image else { return max(Self.allocatableKB - usedKB - Self.uncountedKB, 0) }
        guard (1...image.clusters).contains(image.allocatable) else { return nil }
        var free = 0
        for cluster in 0..<image.allocatable {
            guard let entry = image.fat(cluster) else { return nil }
            if entry & 0x8000_0000 == 0 { free += 1 }
        }
        let room = free * image.clusterSize / 1_024
        // The console's own size of card.
        return image.allocatable == Self.allocatableKB ? max(room - Self.uncountedKB, 0) : room
    }

    /// What everything on the card takes, in 1 KB clusters.
    var usedKB: Int { top.reduce((top.count + 3) / 2) { $0 + clusters($1) } }

    func usedKB(by folder: String) -> Int { top.first { $0.isFolder && $0.name == folder }.map(clusters) ?? 0 }

    /// Every folder ("NAME/") and file ("NAME/icon.sys") on the card, or of one save, with what it holds,
    /// to tell whether two cards hold the same. Nil when any of it can't be read.
    func contents(of folder: String? = nil, without: String? = nil) -> [String: [UInt8]]? {
        var out: [String: [UInt8]] = [:], left = 10_000
        func add(_ entries: [Entry], _ path: String) -> Bool {
            entries.allSatisfy { entry in
                left -= 1
                let key = path + entry.name + (entry.isFolder ? "/" : "")
                // A damaged card may have a folder in itself, or a name twice.
                guard left > 0, key.utf8.count < 256, out[key] == nil else { return false }
                if entry.isFolder {
                    out[key] = []
                    return children(of: entry).map { add($0, key) } ?? false
                }
                out[key] = read(entry)
                return out[key] != nil
            }
        }
        let chosen = top.filter { folder == nil ? $0.name != without : $0.name == folder && $0.isFolder }
        return add(chosen, "") && (folder == nil || !chosen.isEmpty) ? out : nil
    }

    /// Whether the core can be given the card: it follows every folder in it to the end of its chain,
    /// with no limit and no check of its own.
    var isSound: Bool {
        guard let image else { return true }
        func isSound(_ cluster: Int, _ count: Int) -> Bool {
            guard image.ends(cluster, count * 512), let all = Self.entries(image, cluster, count), all.prefix(2).map(\.name) == [".", ".."] else { return false }
            return Self.used(all).allSatisfy { entry in
                // It joins the names into paths: "../" in one would leave the card's folder.
                guard !entry.name.isEmpty, !entry.name.contains("/") else { return false }
                guard entry.isFolder, case .cluster(let cluster) = entry.place else { return true }
                return isSound(cluster, entry.length)
            }
        }
        // Read whole first: that ends at a folder that is in itself.
        guard contents() != nil, let first = Self.entries(image, image.root, 1)?.first else { return false }
        return isSound(image.root, first.length)
    }

    // MARK: Reading

    private func children(of entry: Entry) -> [Entry]? {
        switch entry.place {
        case .file(let url): Self.files(in: url)
        case .cluster(let cluster): image.flatMap { Self.entries($0, cluster, entry.length) }.map(Self.used)
        }
    }

    private func read(_ entry: Entry) -> [UInt8]? {
        switch entry.place {
        case .file(let url): (try? Data(contentsOf: url)).map { [UInt8]($0) }
        case .cluster(let cluster): image?.read(cluster, entry.length)
        }
    }

    /// A folder inside a save of an image counts as its entries alone: damaged, it may be in itself.
    private func clusters(_ entry: Entry) -> Int {
        guard entry.isFolder else { return (entry.length + 1_023) / 1_024 }
        guard case .file(let url) = entry.place else { return (entry.length + 1) / 2 }
        return Self.files(in: url).reduce((entry.length + 1) / 2) { $0 + clusters($1) }
    }

    private func sys(_ files: [Entry]) -> PS2IconSys? {
        Self.named("icon.sys", files).flatMap(read).flatMap { PS2IconSys($0) }
    }

    /// A folder card's save is as new as its newest file.
    private func modified(_ save: Entry, _ files: [Entry]) -> Date {
        image == nil ? files.filter { !$0.isFolder }.map(\.modified).max() ?? save.modified : save.modified
    }

    /// By its exact name, then in any case: icon.sys names its icons by hand, and not every game got it right.
    private static func named(_ name: String, _ files: [Entry]) -> Entry? {
        let files = files.filter { !$0.isFolder }, name = cleaned(name)
        return files.first { $0.name == name } ?? files.first { $0.name.caseInsensitiveCompare(name) == .orderedSame }
    }

    /// What is in use of a directory, past its "." and "..", named as in a folder card.
    private static func used(_ entries: [Entry]) -> [Entry] {
        entries.dropFirst(2).filter { $0.mode & 0x8000 != 0 && $0.mode & 0x0030 != 0 }.map { entry in
            var entry = entry
            entry.name = cleaned(entry.name)
            return entry
        }
    }

    /// A name as the core gives it to a file: what Windows takes in none, and dots and spaces at its end,
    /// become "_". The core keeps the card's own name beside the file.
    private static func cleaned(_ name: String) -> String {
        let name = name.map { "\\%:|\"<>".contains($0) ? "_" : $0 }
        let end = name.reversed().prefix { $0 == " " || $0 == "." }.count
        return String(name.dropLast(end)) + String(repeating: "_", count: end)
    }

    private static func entries(_ image: Image, _ cluster: Int, _ count: Int) -> [Entry]? {
        guard (1...4_096).contains(count), let raw = image.read(cluster, count * 512) else { return nil }
        var calendar = Calendar(identifier: .gregorian)
        calendar.timeZone = TimeZone(identifier: "Asia/Tokyo") ?? .gmt
        return (0..<count).map { index in
            let o = index * 512, mode = PS2Bios.u16(raw, o)
            // Byte by byte, so no two names become one.
            let name = String(decoding: raw[(o + 0x40)..<(o + 0x60)].prefix { $0 != 0 }.map { UInt16($0) }, as: UTF16.self)
            // Seconds first, then the minute, hour, day, month and a 16-bit year, in Japan's time.
            let time = DateComponents(year: PS2Bios.u16(raw, o + 0x1E), month: Int(raw[o + 0x1D]), day: Int(raw[o + 0x1C]),
                                      hour: Int(raw[o + 0x1B]), minute: Int(raw[o + 0x1A]), second: Int(raw[o + 0x19]))
            return Entry(name: name, isFolder: mode & 0x0020 != 0, mode: mode, length: PS2Bios.u32(raw, o + 4),
                         modified: calendar.date(from: time) ?? .distantPast, place: .cluster(PS2Bios.u32(raw, o + 0x10)))
        }
    }

    private static func files(in folder: URL) -> [Entry] {
        let names = (try? FileManager.default.contentsOfDirectory(atPath: folder.path)) ?? []
        // The core opens every file by its cleaned name. An import gives a file the card's own, and the core renames it
        // when a game starts, unless that game has saved the file since.
        var chosen: [String: String] = [:]
        for name in names.sorted() where !name.hasPrefix(ownPrefix) {
            let url = folder.appendingPathComponent(name), clean = isFolder(url) ? name : cleaned(name)
            let isEmpty = (try? FileManager.default.attributesOfItem(atPath: folder.appendingPathComponent(clean).path))?[.size] as? Int ?? 0 == 0
            if chosen[clean] == nil || (name == clean) != isEmpty { chosen[clean] = name }
        }
        return chosen.sorted { $0.key < $1.key }.map { name, onDisk in
            let url = folder.appendingPathComponent(onDisk), isFolder = isFolder(url)
            let facts = try? FileManager.default.attributesOfItem(atPath: url.path)
            // The core keeps a folder's own entry, its attributes first, beside its files when it is not a plain one.
            let own = isFolder ? (try? Data(contentsOf: url.appendingPathComponent("_pcsx2_meta_directory"))).map { [UInt8]($0.prefix(2)) } : nil
            let count = isFolder ? ((try? FileManager.default.contentsOfDirectory(atPath: url.path)) ?? []).filter { !$0.hasPrefix(ownPrefix) }.count : 0
            return Entry(name: name, isFolder: isFolder, mode: own.map { $0.count == 2 ? PS2Bios.u16($0, 0) : 0x8427 } ?? 0x8427,
                         length: isFolder ? count + 2 : (facts?[.size] as? Int) ?? 0,
                         modified: facts?[.modificationDate] as? Date ?? .distantPast, place: .file(url))
        }
    }
}
#endif
