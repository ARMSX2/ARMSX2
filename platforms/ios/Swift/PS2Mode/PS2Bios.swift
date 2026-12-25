// PS2Bios.swift — the PS2 menu's own resources, read from the user's BIOS
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation

/// What PS2 Mode reads, plays and draws, for checking it in the simulator.
func ps2ModeLog(_ message: @autoclosure () -> String) {
#if targetEnvironment(simulator)
    NSLog("[PS2Mode] %@", message())
#endif
}

/// An RGBA8888 image, rows top to bottom.
struct PS2Texture: Sendable {
    let width: Int
    let height: Int
    let rgba: [UInt8]
}

/// The boot and menu textures, the system font, the sound banks and sequences. Nothing of Sony's
/// ships in the app; everything comes from the BIOS the user supplies.
///
/// The ROM carries a file table (ROMDIR) found by its "RESET" entry: 16-byte entries
/// {char name[10], u16 extinfo, u32 size}, the files following each other 16-byte aligned from
/// offset 0. FNTIMAGE, SNDIMAGE, TEXIMAGE and ICOIMAGE are file tables of their own, and their
/// entries are packed with the menu's LZ scheme (`unpack`).
final class PS2Bios: Sendable {
    private let rom: [UInt8]
    private let archives: [String: [String: Range<Int>]]

    /// Nil if the file is not a PS2 BIOS this can read.
    init?(url: URL) {
        guard let size = try? url.resourceValues(forKeys: [.fileSizeKey]).fileSize,
              size <= 64 << 20, let data = try? Data(contentsOf: url) else { return nil }
        let rom = [UInt8](data)
        let top = Self.directory(rom, 0..<rom.count)
        guard top["OSDSYS"] != nil, top["TEXIMAGE"] != nil, top["SNDIMAGE"] != nil else { return nil }
        self.rom = rom
        archives = ["TEXIMAGE", "FNTIMAGE", "SNDIMAGE", "ICOIMAGE"].reduce(into: [:]) { tables, name in
            if let range = top[name] { tables[name] = Self.directory(rom, range) }
        }
    }

    /// A packed entry of one of the archives, unpacked; nil if absent or not readable. A file laid
    /// out otherwise than expected is a missing picture, never a crash.
    func resource(_ archive: String, _ name: String) -> [UInt8]? {
        let data = archives[archive]?[name].flatMap { Self.unpack(rom, $0) }
        ps2ModeLog("BIOS \(archive)/\(name): \(data.map { "\($0.count) bytes" } ?? "not found")")
        return data
    }

    /// A boot or menu texture (TEXO*, TEXB*, TEXC*). Alpha is the console's 0...128 range doubled;
    /// textures without alpha are opaque.
    func texture(_ name: String) -> PS2Texture? {
        guard let d = resource("TEXIMAGE", name) else { return nil }
        let header = d.count >= 24 && Self.u32(d, 0) == 0x10
        if header, Self.u32(d, 4) == 2 {
            // PSMCT16 (ABGR1555) after a 24-byte header that gives the size.
            let w = Self.u16(d, 16), h = Self.u16(d, 18)
            guard 24 + w * h * 2 <= d.count else { return nil }
            func expand5(_ v: Int) -> UInt8 { UInt8((v << 3) | (v >> 2)) }
            return Self.image(w, h) { i in
                let p = Self.u16(d, 24 + i * 2)
                return (expand5(p & 31), expand5((p >> 5) & 31), expand5((p >> 10) & 31), 255)
            }
        }
        // RGBA32 after the header. The header's size is the GS buffer's; the image is 64 wide.
        if header, Self.u32(d, 4) == 4 { return Self.rgba32(d, 24, (d.count - 24) / 256) }
        func rgb24(_ w: Int, _ h: Int) -> PS2Texture? {
            guard d.count >= w * h * 3 else { return nil }
            return Self.image(w, h) { (d[$0 * 3], d[$0 * 3 + 1], d[$0 * 3 + 2], 255) }
        }
        func gray8(_ w: Int, _ h: Int) -> PS2Texture? {
            guard d.count >= w * h else { return nil }
            return Self.image(w, h) { (d[$0], d[$0], d[$0], d[$0]) }
        }
        if name == "TEXCKABE" { return rgb24(64, 64) }
        if name.hasPrefix("TEXCKLG") { return rgb24(368, 125) }
        if name == "TEXCKLFN" { return rgb24(135, 97) }
        if name == "TEXCKLFP" { return rgb24(137, 117) }
        if name.hasPrefix("TEXOPNG") {
            guard d.count >= 512 * 128 / 2 else { return nil }
            return Self.image(512, 128) { i in
                let v = (i & 1 == 0 ? d[i >> 1] & 15 : d[i >> 1] >> 4) * 17
                return (v, v, v, v)
            }
        }
        if name == "TEXOSCE" { return gray8(512, 64) }
        if d.count == 16384 { return Self.rgba32(d, 0, 64) }
        if d.count == 4096 || d.count == 8192 { return gray8(64, d.count / 64) }
        return nil
    }

    /// A 32-bit texture with its alpha as stored (0...255): the orbs' glow and heart (TEXOCRBL,
    /// TEXOCRLE). The GS sees half of it (`PS2Renderer.Blend.addGS`); read as stored, the glows
    /// come out twice as bright as the BIOS's.
    func textureGSAlpha(_ name: String) -> PS2Texture? {
        guard let d = resource("TEXIMAGE", name) else { return nil }
        let offset: Int
        if d.count >= 24, Self.u32(d, 0) == 0x10, Self.u32(d, 4) == 4 {
            offset = 24
        } else if d.count == 16384 {
            offset = 0
        } else {
            return texture(name)
        }
        let h = offset == 24 ? (d.count - 24) / 256 : 64
        return PS2Texture(width: 64, height: h, rgba: Array(d[offset..<(offset + 64 * h * 4)]))
    }

    /// An 8-bit texture as an alpha mask: black, each texel's value its alpha on the console's scale
    /// (128 = 1.0), as the boot's cube faces lay TEXOBLP and TEXOBLPR over their reflections.
    func alphaMask(_ name: String) -> PS2Texture? {
        guard let d = resource("TEXIMAGE", name), d.count == 4096 || d.count == 8192 else { return nil }
        return Self.image(64, d.count / 64) { (0, 0, 0, d[$0]) }
    }

    /// The ASCII sheet (FNTASCII): 4-bit, 256 wide, 32x40 cells, eight per row, characters
    /// 0x20...0x7F in order. Each letter is a white fill (8...15) inside a solid outline (4) with a
    /// soft outer edge (1...3), so it comes out white on a black outline, the fill tinted by the
    /// vertex colour.
    func asciiFont() -> PS2Texture? {
        font4("FNTASCII", 256).flatMap { $0.height >= 12 * 40 ? $0 : nil }
    }

    /// The symbols beside the letters (FNTEXOSD), shaded alike: 512 wide, the same cells, sixteen per row.
    func osdSymbols() -> PS2Texture? { font4("FNTEXOSD", 512) }

    private func font4(_ name: String, _ width: Int) -> PS2Texture? {
        guard let d = resource("FNTIMAGE", name), d.count * 2 >= width else { return nil }
        return Self.image(width, d.count * 2 / width) { i in
            let v = Int(i & 1 == 0 ? d[i >> 1] & 15 : d[i >> 1] >> 4)
            let lum = UInt8(v <= 4 ? 0 : (v - 4) * 255 / 11)
            return (lum, lum, lum, UInt8(v >= 4 ? 255 : v * 64))
        }
    }

    private static func rgba32(_ d: [UInt8], _ offset: Int, _ h: Int) -> PS2Texture {
        image(64, h) { i in
            let o = offset + i * 4
            return (d[o], d[o + 1], d[o + 2], UInt8(min(255, Int(d[o + 3]) * 2)))
        }
    }

    private static func image(
        _ w: Int, _ h: Int, _ texel: (Int) -> (UInt8, UInt8, UInt8, UInt8)
    ) -> PS2Texture {
        var out = [UInt8](repeating: 0, count: w * h * 4)
        for i in 0..<(w * h) {
            (out[i * 4], out[i * 4 + 1], out[i * 4 + 2], out[i * 4 + 3]) = texel(i)
        }
        return PS2Texture(width: w, height: h, rgba: out)
    }

    /// The menu's LZ scheme, as OSDSYS unpacks it: u32 LE unpacked size, then groups. Each group
    /// starts with a 4-byte big-endian flag word whose top 30 bits flag the next 30 items, highest
    /// bit first (0 = a literal byte, 1 = a 2-byte big-endian token), and whose low 2 bits k set the
    /// token split: distance = (token & (0x3FFF >> k)) + 1, length = (token >> (14 - k)) + 3, copied
    /// byte by byte (overlap allowed). Nil for data that is not packed so.
    static func unpack(_ src: [UInt8], _ range: Range<Int>) -> [UInt8]? {
        guard range.count >= 4, range.upperBound <= src.count else { return nil }
        let size = u32(src, range.lowerBound), end = range.upperBound
        guard size <= 64 << 20 else { return nil }
        var out = [UInt8]()
        out.reserveCapacity(size)
        var p = range.lowerBound + 4
        while out.count < size, p + 4 <= end {
            let flags = u16be(src, p) << 16 | u16be(src, p + 2)
            p += 4
            let k = flags & 3
            for i in 0..<30 where out.count < size {
                if (flags >> (31 - i)) & 1 == 0 {
                    // Never past the entry: a short one ends here, and is refused below.
                    guard p < end else { return nil }
                    out.append(src[p])
                    p += 1
                } else {
                    guard p + 2 <= end else { return nil }
                    let token = u16be(src, p)
                    p += 2
                    let distance = (token & (0x3FFF >> k)) + 1
                    guard distance <= out.count else { return nil }
                    for _ in 0..<min((token >> (14 - k)) + 3, size - out.count) {
                        out.append(out[out.count - distance])
                    }
                }
            }
        }
        return out.count == size ? out : nil
    }

    /// A ROMDIR file table inside `range` of `data`: name to byte range.
    static func directory(_ data: [UInt8], _ range: Range<Int>) -> [String: Range<Int>] {
        let reset = Array("RESET\0".utf8)
        guard var pos = stride(from: range.lowerBound, to: range.upperBound - 15, by: 16).first(where: {
            data[$0] == reset[0] && data[$0..<($0 + 6)].elementsEqual(reset)
        }) else { return [:] }
        var out: [String: Range<Int>] = [:]
        var offset = range.lowerBound
        while pos + 16 <= range.upperBound, data[pos] != 0 {
            let name = String(decoding: data[pos..<(pos + 10)].prefix { $0 != 0 }, as: UTF8.self)
            let size = u32(data, pos + 12)
            // A size past 2 GB is no table of this ROM's: read no further.
            guard size <= Int(Int32.max) else { break }
            if name != "-", offset + size <= range.upperBound { out[name] = offset..<(offset + size) }
            offset += (size + 15) & ~15
            pos += 16
        }
        return out
    }

    /// Little-endian reads; past the end they read 0, so a damaged bank or sequence never traps.
    static func u8(_ d: [UInt8], _ o: Int) -> Int { o < d.count ? Int(d[o]) : 0 }
    static func u16(_ d: [UInt8], _ o: Int) -> Int { u8(d, o) | u8(d, o + 1) << 8 }
    static func u32(_ d: [UInt8], _ o: Int) -> Int { u16(d, o) | u16(d, o + 2) << 16 }
    static func f32(_ d: [UInt8], _ o: Int) -> Float { Float(bitPattern: UInt32(u32(d, o))) }
    private static func u16be(_ d: [UInt8], _ o: Int) -> Int { Int(d[o]) << 8 | Int(d[o + 1]) }
}
#endif
