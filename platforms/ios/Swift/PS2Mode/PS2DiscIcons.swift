// PS2DiscIcons.swift — a game's save icon from its own disc, for a game with no save yet
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation
import zlib

/// The icon is nearly always in the main executable (named in SYSTEM.CNF) or a small file of its own,
/// else an entry of the game's data archive: those start on a sector and are listed in a table near the
/// front or back of the archive or in a small index file beside it, so only the first bytes of each
/// entry are read. Every candidate is confirmed by parsing it whole, and the network settings' icon of
/// online games' discs is never taken. The biggest found at a step wins.
struct PS2DiscIcons {
    private struct File {
        let path: String
        let lba, size: Int
        /// Holds a volume whose own files are listed beside it.
        var isVolume = false
        var name: String { String(path.split(separator: "\\").last ?? "") }
        var base: Substring { name.lastIndex(of: ".").map { name[..<$0] } ?? name[...] }
        var ext: String { name.lastIndex(of: ".").map { String(name[name.index(after: $0)...]) } ?? "" }
    }

    /// Streams never hold an icon, and they are most of a disc.
    private static let media: Set = [
        "PSS", "PSM", "M2V", "MPG", "SFD", "BIK", "STR", "IPU", "PMF", "VAG", "VGS", "VPK", "ADS", "SS2",
        "MIB", "XA", "WAV", "ADX", "AT3", "MUS", "VB", "IRX", "BGM", "SND", "SEQ", "HD", "BD", "SQ",
    ]
    private static let sector = 2_048, headSize = 256 << 10, tailSize = 128 << 10, mostProbes = 20_000

    /// The disc's data bytes from an offset; fewer where it ends.
    private let read: (_ offset: Int, _ count: Int) -> [UInt8]
    private let serial: String?
    private var best: (bytes: [UInt8], score: Int)?

    /// The icon's bytes, empty when the disc shows none; nil when it can't be read.
    static func find(_ disc: URL, serial: String?) -> [UInt8]? {
        // A .gz is read from its start for each look, which would take minutes.
        guard disc.pathExtension.lowercased() != "gz" else { return nil }
        // A plain image is quickest straight from its file.
        if disc.pathExtension.lowercased() == "iso", let handle = try? FileHandle(forReadingFrom: disc) {
            defer { try? handle.close() }
            let found = find(serial) { offset, count in
                guard (try? handle.seek(toOffset: UInt64(offset))) != nil, let data = try? handle.read(upToCount: count) else { return [] }
                return [UInt8](data)
            }
            if let found { return found }
        }
        guard let reader = ARMSX2DiscReader(path: disc.path) else { return nil }
        return find(serial) { offset, count in
            let first = offset / sector, last = (offset + count - 1) / sector
            return [UInt8](reader.read(sectors: last - first + 1, from: first).dropFirst(offset % sector).prefix(count))
        }
    }

    private static func find(_ serial: String?, _ read: @escaping (Int, Int) -> [UInt8]) -> [UInt8]? {
        var search = PS2DiscIcons(serial) { offset, count in offset >= 0 && count > 0 ? read(offset, count) : [] }
        return search.find() ?? (search.files().isEmpty ? nil : [])
    }

    private init(_ serial: String?, read: @escaping (Int, Int) -> [UInt8]) { (self.serial, self.read) = (serial, read) }

    private func read(_ file: File, _ offset: Int, _ count: Int) -> [UInt8] {
        read(file.lba * Self.sector + offset, min(count, file.size - offset))
    }

    private mutating func find() -> [UInt8]? {
        let files = files()
        let boot = bootFile(files)
        if let boot, boot.size <= 48 << 20 { scan(boot) }
        for file in files where file.path != boot?.path && (20...(2 << 20)).contains(file.size) && Self.isIconName(file.name) {
            collect(read(file, 0, file.size))
        }
        if let best { return best.bytes }

        // Archives: their heads and tails, then every entry their tables list.
        let archives = files.filter { $0.path != boot?.path && !$0.isVolume && $0.size >= 64 << 10 && !Self.media.contains($0.ext) }
            .sorted { $0.size > $1.size }.prefix(40)
        var tables: [(File, [Int])] = []
        for file in archives {
            let head = read(file, 0, Self.headSize)
            collect(head)
            tables.append((file, Self.entries(head, file.size)))
            if file.size > Self.headSize + Self.tailSize {
                tables.append((file, Self.entries(read(file, file.size - Self.tailSize, Self.tailSize), file.size)))
            }
            for index in files where index.path != file.path && index.base == file.base
                && (16...(1 << 20)).contains(index.size) && !Self.media.contains(index.ext) {
                tables.append((file, Self.entries(read(index, 0, index.size), file.size)))
            }
        }
        if let best { return best.bytes }

        var probes = 0
        for (file, offsets) in tables {
            for offset in offsets {
                guard probes < Self.mostProbes else { return best?.bytes }
                probes += 1
                let head = read(file, offset, 20)
                guard Self.isIconHeader(head, 0) else { continue }
                let length = 20 + PS2Bios.u32(head, 16) * (PS2Bios.u32(head, 4) * 8 + 16) + 96 << 10
                collect(read(file, offset, length), upTo: 4)
            }
            if let best { return best.bytes }
        }
        return nil
    }

    // MARK: The disc's files

    private func files() -> [File] {
        var out: [File] = [], seen: Set<Int> = []
        volume(0, "", &out, &seen)
        // A CVM (CRI's ROFS) is a 6 KB header, then a volume whose sectors count from there.
        let header = 0x1800
        for (i, file) in out.enumerated() where file.size >= header + 17 * Self.sector && (file.ext == "CVM" || file.size >= 16 << 20) {
            guard read(file, 0, 4) == Array("CVMH".utf8) else { continue }
            out[i].isVolume = volume(file.lba + header / Self.sector, file.path, &out, &seen)
        }
        return out
    }

    /// Adds the files of the ISO volume that starts at the disc's sector `base`.
    @discardableResult
    private func volume(_ base: Int, _ prefix: String, _ out: inout [File], _ seen: inout Set<Int>) -> Bool {
        let volume = read((base + 16) * Self.sector, Self.sector)
        guard volume.count == Self.sector, volume[0] == 1, Array(volume[1..<6]) == Array("CD001".utf8) else { return false }
        walk(base, PS2Bios.u32(volume, 158), PS2Bios.u32(volume, 166), prefix, 0, &out, &seen)
        return true
    }

    private func walk(
        _ base: Int, _ lba: Int, _ length: Int, _ prefix: String, _ depth: Int, _ out: inout [File], _ seen: inout Set<Int>
    ) {
        guard depth <= 8, out.count < 50_000, seen.insert(base + lba).inserted else { return }
        let data = read((base + lba) * Self.sector, min(max(length, 1), 256 * Self.sector))
        var o = 0
        while o < data.count {
            let record = Int(data[o])
            if record == 0 {
                // Records never cross a sector: the rest of this one is padding.
                o = (o / Self.sector + 1) * Self.sector
                continue
            }
            guard record >= 34, o + record <= data.count else { break }
            defer { o += record }
            let raw = data[(o + 33)..<min(o + 33 + Int(data[o + 32]), o + record)]
            if raw.count == 1, let only = raw.first, only < 2 { continue }
            let name = String(decoding: raw, as: UTF8.self).split(separator: ";").first.map { $0.uppercased() } ?? ""
            let start = PS2Bios.u32(data, o + 2), size = PS2Bios.u32(data, o + 10)
            if data[o + 25] & 2 != 0 {
                walk(base, start, size, "\(prefix)\\\(name)", depth + 1, &out, &seen)
            } else {
                out.append(File(path: "\(prefix)\\\(name)", lba: base + start, size: size))
            }
        }
    }

    /// The executable SYSTEM.CNF boots ("BOOT2 = cdrom0:\SLUS_203.12;1").
    private func bootFile(_ files: [File]) -> File? {
        guard let cnf = files.first(where: { $0.path == "\\SYSTEM.CNF" }),
              let match = String(decoding: read(cnf, 0, 4_096), as: UTF8.self).uppercased().firstMatch(of: /BOOT2\s*=\s*CDROM0:([^;\s]+)/)
        else { return nil }
        let path = match.1.replacing("/", with: "\\")
        return files.first { $0.path == (path.hasPrefix("\\") ? path : "\\" + path) }
    }

    private static func isIconName(_ name: String) -> Bool {
        name.hasSuffix(".ICO") || name.hasSuffix(".ICN") || name.contains("ICON") || (name.hasSuffix(".SYS") && name != "SYSTEM.CNF")
    }

    // MARK: Icons in bytes

    /// A window at a time, overlapping by more than the largest icon, so none is cut in two.
    private mutating func scan(_ file: File) {
        let window = 8 << 20, overlap = 2 << 20
        var offset = 0
        while offset < file.size {
            let bytes = read(file, offset, window), isLast = offset + window >= file.size
            guard !bytes.isEmpty else { return }
            collect(bytes, upTo: isLast ? bytes.count : bytes.count - overlap)
            if isLast { return }
            offset += window - overlap
        }
    }

    private mutating func collect(_ b: [UInt8], upTo end: Int? = nil) {
        var o = 0
        let end = min(end ?? b.count, b.count - 19)
        while o < end {
            guard Self.isIconHeader(b, o), let length = Self.iconLength(b, o) else {
                o += 4
                continue
            }
            let bytes = Array(b[o..<(o + length)])
            let verdict = Self.verdict(bytes, serial)
            // One known as the game's own beats any other found with it.
            let score = PS2Bios.u32(b, o + 16) * (1 + PS2Bios.u32(b, o + 4)) + (verdict == .own ? 1 << 40 : 0)
            if verdict != .otherGame, score > best?.score ?? 0, !Self.isNetworkIcon(bytes), PS2Icon(bytes) != nil { best = (bytes, score) }
            o += (length + 3) & ~3
        }
    }

    private static func verdict(_ icon: [UInt8], _ serial: String?) -> PS2IconShapes.Verdict {
        serial.flatMap { PS2IconShapes.bundled?.judge(icon, for: $0) } ?? .unknown
    }

    private static func isNetworkIcon(_ b: [UInt8]) -> Bool {
        b.count == 33_688 && crc32(0, b, uInt(b.count)) == 0x2c6b_ee19
    }

    private static func isIconHeader(_ b: [UInt8], _ o: Int) -> Bool {
        guard o + 20 <= b.count, b[o + 2] == 1, b[o] == 0, b[o + 1] == 0, b[o + 3] == 0 else { return false }
        return (1...16).contains(PS2Bios.u32(b, o + 4)) && PS2Bios.u32(b, o + 8) <= 0xFF
            && (3...30_000).contains(PS2Bios.u32(b, o + 16)) && PS2Bios.u32(b, o + 16) % 3 == 0
    }

    /// The length of the icon at `o` by its own tables; nil when they do not add up.
    private static func iconLength(_ b: [UInt8], _ o: Int) -> Int? {
        var p = o + 20 + PS2Bios.u32(b, o + 16) * (PS2Bios.u32(b, o + 4) * 8 + 16)
        guard p + 20 <= b.count, PS2Bios.u32(b, p) == 1, PS2Bios.u32(b, p + 4) <= 100_000 else { return nil }
        let frames = PS2Bios.u32(b, p + 16)
        guard frames <= 64 else { return nil }
        p += 20
        for _ in 0..<frames {
            guard p + 8 <= b.count, PS2Bios.u32(b, p) <= 64, PS2Bios.u32(b, p + 4) <= 2_000 else { return nil }
            p += 8 + PS2Bios.u32(b, p + 4) * 8
        }
        if PS2Bios.u32(b, o + 8) & 8 != 0 {
            guard p + 4 <= b.count, (1...0x10000).contains(PS2Bios.u32(b, p)) else { return nil }
            p += 4 + PS2Bios.u32(b, p)
        } else {
            p += 128 * 128 * 2
        }
        return p <= b.count ? p - o : nil
    }

    /// Where entries of a file of `size` bytes may start, by any table of offsets in `b`: runs of at least
    /// eight 32-bit values at a fixed stride that climb and stay inside the file, in bytes (then each a
    /// whole sector) or in sectors. What is not really a table only costs a few wasted looks.
    private static func entries(_ b: [UInt8], _ size: Int) -> [Int] {
        let words = (0..<(b.count / 4)).map { PS2Bios.u32(b, $0 * 4) }
        var out: [Int] = [], seen: Set<Int> = []
        for unit in [1, sector] {
            for stride in [2, 3, 4, 5, 6, 8, 16] {
                for phase in 0..<stride {
                    var run: [Int] = []
                    func flush() {
                        // Sectors climbing one by one are a plain count, not a table.
                        guard run.count >= 8, unit == 1 || zip(run, run.dropFirst()).contains(where: { $1 - $0 != 1 }) else { return }
                        for value in run where seen.insert(value * unit).inserted { out.append(value * unit) }
                    }
                    for k in Swift.stride(from: phase, to: words.count, by: stride) {
                        let value = words[k], isInside = value * unit < size && (unit != 1 || value % sector == 0)
                        if !isInside || value <= run.last ?? -1 {
                            flush()
                            run.removeAll(keepingCapacity: true)
                        }
                        if isInside { run.append(value) }
                    }
                    flush()
                    if out.count > mostProbes * 4 { return out }
                }
            }
        }
        return out
    }
}

/// The icons found on discs, kept in the app's caches: a disc is searched once.
extension PS2DiscIcons {
    /// Where a disc's icon is kept; an empty file says it was searched for nothing.
    static func file(for game: URL) -> URL? {
        guard let size = (try? game.resourceValues(forKeys: [.fileSizeKey]))?.fileSize, size > 0 else { return nil }
        return URL.cachesDirectory.appendingPathComponent("ps2-disc-icons/\(game.lastPathComponent)-\(size).icn")
    }

    static func cached(_ game: URL, serial: String?) -> PS2Icon? {
        let file = Self.file(for: game)
        // One kept before the search could tell may be another game's: that disc is searched again.
        if let known = file.flatMap({ try? Data(contentsOf: $0) }).map({ [UInt8]($0) }), verdict(known, serial) != .otherGame {
            return PS2Icon(known)
        }
        let isPlaylist = game.pathExtension.lowercased() == "m3u"
        guard let disc = isPlaylist ? M3uPlaylist.discs(atPath: game.path).first.map({ URL(fileURLWithPath: $0) }) : game else { return nil }
        let found = find(disc, serial: serial)
        if let file, let found {
            try? FileManager.default.createDirectory(at: file.deletingLastPathComponent(), withIntermediateDirectories: true)
            try? Data(found).write(to: file, options: .atomic)
        }
        ps2ModeLog("disc icon: \(game.lastPathComponent): \(found.map { "\($0.count) bytes" } ?? "none")")
        return found.flatMap { PS2Icon($0) }
    }
}
#endif
