// PS2Icon.swift — a save icon from a memory card, and its icon.sys
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation
import simd

/// A PS2 save icon (.ico / .icn): a triangle list with morph-target animation and a 128x128 texture.
///
/// Little-endian: magic 0x00010000, shape count, texture type, a float, vertex count; per vertex one
/// xyzw position a shape (s16, 1/4096 units), a normal (s16 xyzw), a uv (s16, 1/4096) and an RGBA
/// colour (0x80 = full); then the animation and the texture. y points down: the icon stands on y = 0.
struct PS2Icon {
    struct Frame {
        let shape: Int
        /// When, in frames, and how much of the shape shows then.
        let keys: [(time: Float, weight: Float)]
    }

    /// Positions for each shape.
    let shapes: [[SIMD3<Float>]]
    let normals: [SIMD3<Float>]
    let uvs: [SIMD2<Float>]
    /// 1 = full, up to 2.
    let colours: [SIMD3<Float>]
    let frameLength: Int
    let speed: Float
    let playOffset: Int
    let frames: [Frame]
    /// Nil when the icon carries none.
    let texture: PS2Texture?

    /// Nil for anything that is not an icon.
    init?(_ b: [UInt8]) {
        let count = PS2Bios.u32(b, 16), shapeCount = PS2Bios.u32(b, 4)
        guard b.count >= 20, PS2Bios.u32(b, 0) == 0x10000, (1...64).contains(shapeCount), (3...60_000).contains(count),
              20 + count * (shapeCount * 8 + 16) <= b.count else { return nil }
        func s16(_ o: Int) -> Float { Float(Int16(truncatingIfNeeded: PS2Bios.u16(b, o))) / 4096 }
        func point(_ o: Int) -> SIMD3<Float> { [s16(o), s16(o + 2), s16(o + 4)] }
        let stride = shapeCount * 8 + 16, vertices = 0..<(count - count % 3)
        shapes = (0..<shapeCount).map { shape in vertices.map { point(20 + $0 * stride + shape * 8) } }
        normals = vertices.map { point(20 + $0 * stride + shapeCount * 8) }
        uvs = vertices.map { [s16(20 + $0 * stride + shapeCount * 8 + 8), s16(20 + $0 * stride + shapeCount * 8 + 10)] }
        colours = vertices.map { vertex in
            let o = 20 + vertex * stride + shapeCount * 8 + 12
            return SIMD3(Float(b[o]), Float(b[o + 1]), Float(b[o + 2])) / 128
        }

        // An icon with no usable animation still draws: it holds its first shape.
        var o = 20 + count * stride
        var length = 0, speed: Float = 1, offset = 0, frames: [Frame] = []
        if o + 20 <= b.count, PS2Bios.u32(b, o) == 1 {
            (length, speed, offset) = (PS2Bios.u32(b, o + 4), PS2Bios.f32(b, o + 8), PS2Bios.u32(b, o + 12))
            let frameCount = min(PS2Bios.u32(b, o + 16), 1_024)
            o += 20
            for _ in 0..<frameCount {
                let keys = PS2Bios.u32(b, o + 4)
                guard o + 8 <= b.count, keys <= 4_096, o + 8 + keys * 8 <= b.count else { break }
                frames.append(Frame(shape: PS2Bios.u32(b, o), keys: (0..<keys).map {
                    (PS2Bios.f32(b, o + 8 + $0 * 8), PS2Bios.f32(b, o + 12 + $0 * 8))
                }))
                o += 8 + keys * 8
            }
        }
        (frameLength, self.speed, playOffset, self.frames) = (length, speed.isFinite && speed > 0 ? speed : 1, offset, frames)
        texture = Self.texture(b, at: o, packed: PS2Bios.u32(b, 8) & 8 != 0)
    }

    /// The texture as the GS widens its 5-bit colours: shifted up three.
    var gsTexture: PS2Texture? {
        texture.map { from in
            PS2Texture(width: from.width, height: from.height, rgba: from.rgba.enumerated().map { index, value in
                index % 4 == 3 ? 255 : UInt8((Float(value) * 31 / 255).rounded()) << 3
            })
        }
    }

    /// 128x128 texels of 5 bits a colour, raw or run-length coded. A code with its top bit set has
    /// (0x10000 - code) pixels after it; any other repeats the one pixel after it that many times. A
    /// zero is padding with no pixel (Namco's encoder puts one after every run).
    private static func texture(_ b: [UInt8], at start: Int, packed: Bool) -> PS2Texture? {
        let count = 128 * 128
        var rgba = [UInt8](repeating: 0, count: count * 4), i = 0, o = start
        func put(_ pixel: Int) {
            for c in 0..<3 { rgba[i * 4 + c] = UInt8((pixel >> (c * 5) & 31) * 255 / 31) }
            rgba[i * 4 + 3] = 255
            i += 1
        }
        if packed {
            guard o + 4 <= b.count else { return nil }
            let end = min(b.count, o + 4 + PS2Bios.u32(b, o))
            o += 4
            while i < count, o + 2 <= end {
                let code = PS2Bios.u16(b, o)
                o += 2
                if code & 0x8000 != 0 {
                    for _ in code..<0x10000 where i < count && o + 2 <= end {
                        put(PS2Bios.u16(b, o))
                        o += 2
                    }
                } else if code > 0, o + 2 <= end {
                    for _ in 0..<min(code, count - i) { put(PS2Bios.u16(b, o)) }
                    o += 2
                }
            }
            guard i > 0 else { return nil }
            while i < count { put(0) }
        } else {
            guard o + count * 2 <= b.count else { return nil }
            while i < count { put(PS2Bios.u16(b, o + i * 2)) }
        }
        return PS2Texture(width: 128, height: 128, rgba: rgba)
    }
}

/// How the PS2's Browser shows a save: its title, lights and icon file.
struct PS2IconSys {
    /// The title's lines as the save splits them, in ordinary letters.
    let titleLines: [String]
    let lightDirections, lightColours: [SIMD3<Float>]
    let ambient: SIMD3<Float>
    let iconNormal: String
    /// The picture behind the icon: its corners' colours (0...255; upper left, upper right, lower left,
    /// lower right), and how far they cover what they lie on.
    let background: [SIMD3<Float>]
    let backgroundAlpha: Float

    var title: String { titleLines.joined(separator: " ") }

    /// The background as a page stands on it: over the console's dark blue, 128 being full.
    var backdrop: [SIMD3<Float>] {
        zip(background, [SIMD3<Float>(26, 42, 74), [26, 42, 74], [10, 15, 30], [10, 15, 30]]).map { over, under in
            under + (simd_min(over * 255 / 128, SIMD3(repeating: 255)) - under) * backgroundAlpha
        }
    }

    /// The backdrop as one light for a room, as bright as the console's own; nil when it is all but black.
    var light: SIMD3<Float>? {
        let mean = backdrop.reduce(.zero, +) / 4, top = mean.max()
        return top < 8 ? nil : mean / top
    }

    /// Nil for anything that is not an icon.sys.
    init?(_ b: [UInt8]) {
        guard b.count >= 964, b.starts(with: "PS2D".utf8) else { return nil }
        func vector(_ o: Int) -> SIMD3<Float> { [PS2Bios.f32(b, o), PS2Bios.f32(b, o + 4), PS2Bios.f32(b, o + 8)] }
        func text(_ o: Int, _ length: Int) -> ArraySlice<UInt8> { b[o..<(o + length)].prefix { $0 != 0 } }
        lightDirections = (0..<3).map { vector(0x50 + $0 * 16) }
        lightColours = (0..<3).map { vector(0x80 + $0 * 16) }
        ambient = vector(0xB0)
        background = (0..<4).map { corner in
            let o = 0x10 + corner * 16
            return SIMD3(Float(PS2Bios.u32(b, o)), Float(PS2Bios.u32(b, o + 4)), Float(PS2Bios.u32(b, o + 8))).clamped(lowerBound: .zero, upperBound: SIMD3(repeating: 255))
        }
        backgroundAlpha = Float(min(PS2Bios.u32(b, 0x0C), 128)) / 128
        iconNormal = String(decoding: text(0x104, 64), as: UTF8.self)
        // Shift-JIS, usually in full-width letters; the u16 at 6 is where the second line starts. Some
        // games leave junk after the zero that ends it.
        let title = text(0xC0, 68), second = min(PS2Bios.u16(b, 6), title.count)
        titleLines = [title.prefix(second), title.dropFirst(second)].compactMap { line in
            let letters = String(data: Data(line), encoding: .shiftJIS)?.precomposedStringWithCompatibilityMapping ?? ""
            let words = letters.split(whereSeparator: \.isWhitespace).joined(separator: " ")
            return words.isEmpty ? nil : words
        }
    }
}
#endif
