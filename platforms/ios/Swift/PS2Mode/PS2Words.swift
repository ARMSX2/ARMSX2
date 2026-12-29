// PS2Words.swift — text in any language, in the BIOS's letters where it has them
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import CoreText
import Foundation
import Metal
import simd

/// Text drawn with the BIOS's sheet, ® and a memory card's small "(PS2)" with its symbols. What they
/// lack (any other letter beyond ASCII) is set by the system in bold, light inside a dark outline and
/// sized to the sheet's letters. A line read from right to left is set whole, so its letters join.
@MainActor
final class PS2Words {
    enum Align { case left, centre, right }

    private enum Face { case bios, symbol, system }

    private struct Run {
        let text: String
        let face: Face
    }

    private struct Picture {
        let image: PS2Renderer.Image
        let size: SIMD2<Float>
    }

    /// The system letters' size for a 40-row cell, where their baseline sits in it, and the texels a
    /// frame pixel gets.
    private static let pointSize: CGFloat = 26, baseline: CGFloat = 29, sharpness: CGFloat = 2, margin: CGFloat = 3
    private static let kept = 160

    private let gl: PS2Renderer
    private let font: PS2Font
    private let letters: PS2Renderer.Image
    private var pictures: [String: Picture] = [:], order: [String] = []
    private var widths: [String: Float] = [:]
    /// A long page asks for the same lines every frame.
    private var wrapped: [Wrap: [String]] = [:]

    private let symbols: PS2Renderer.Image?
    private let symbolSize: SIMD2<Float>
    /// Each symbol's ink on their sheet: from, to and the top of its row.
    private var boxes: [String: (from: Float, to: Float, top: Float)] = [:]
    private static let mark = "(PS2)"

    private struct Wrap: Hashable { let text: String, scale: Float, room: Float }

    init(_ gl: PS2Renderer, _ font: PS2Font, _ letters: PS2Renderer.Image, _ sheet: PS2Texture?) {
        (self.gl, self.font, self.letters) = (gl, font, letters)
        symbols = gl.image(sheet)
        symbolSize = [Float(sheet?.width ?? 1), Float(sheet?.height ?? 1)]
        // ® in the fifth cell, the memory card's mark over the first two of the next row.
        for (text, cell, cells, row) in [("®", 4, 1, 0), (Self.mark, 0, 2, 1)] {
            guard let sheet, symbols != nil else { break }
            let ink = (cell * 32..<(cell + cells) * 32).filter { x in
                (row * 40..<row * 40 + 40).contains { y in x < sheet.width && y < sheet.height && sheet.rgba[(y * sheet.width + x) * 4 + 3] > 0 }
            }
            if let first = ink.first, let last = ink.last { boxes[text] = (Float(first) - 0.5, Float(last) + 1.5, Float(row * 40)) }
        }
    }

    func width(_ text: String, scale: Float = 1) -> Float {
        if let known = widths[text] { return known * scale }
        let runs = runs(text), width = runs.indices.reduce(Float(0)) { $0 + advance(runs, $1) }
        if widths.count > 2_000 { widths.removeAll() }
        widths[text] = width
        return width * scale
    }

    private func width(_ run: Run) -> Float {
        switch run.face {
        case .bios: font.width(run.text)
        // As a letter's: a little less than its ink, so they stand close.
        case .symbol: boxes[run.text].map { $0.to - $0.from - 2 } ?? 0
        case .system: Self.width(run.text)
        }
    }

    /// How far on the next run starts: a symbol stands as close to a letter as another letter would.
    private func advance(_ runs: [Run], _ index: Int) -> Float {
        let closes = runs[index].face == .bios && runs.indices.contains(index + 1) && runs[index + 1].face == .symbol
        return width(runs[index]) - (closes ? 3 : 0)
    }

    var hasSymbols: Bool { symbols != nil }

    /// A part of the symbols' sheet, a frame pixel for each of its own.
    func symbol(from: SIMD2<Float>, to: SIMD2<Float>, at origin: SIMD2<Float>, _ colour: SIMD4<Float>, scale: Float = 1) {
        guard let symbols else { return }
        gl.sprite(origin, origin + (to - from) * scale, uv: from / symbolSize, to / symbolSize, colour)
        gl.flush(symbols, .alpha)
    }

    /// Draws `text` from the top of its 40-row cell, in order over what is there.
    func draw(_ text: String, at origin: SIMD2<Float>, _ colour: SIMD4<Float>, scale: Float = 1, align: Align = .left) {
        var x = origin.x
        switch align {
        case .left: break
        case .centre: x -= width(text, scale: scale) / 2
        case .right: x -= width(text, scale: scale)
        }
        let runs = runs(text)
        for (index, run) in runs.enumerated() {
            switch run.face {
            case .bios:
                font.draw(run.text, at: [x, origin.y], colour, scale: scale, with: gl)
                gl.flush(letters, .alpha)
            case .symbol:
                if let box = boxes[run.text] {
                    symbol(from: [box.from, box.top], to: [box.to, box.top + 40], at: [x, origin.y], colour, scale: scale)
                }
            case .system:
                if let picture = picture(run.text) {
                    let from = SIMD2(x - Float(Self.margin) * scale, origin.y)
                    gl.sprite(from, from + picture.size * scale, colour)
                    gl.flush(picture.image, .alpha)
                }
            }
            x += advance(runs, index) * scale
        }
    }

    /// `text` in lines no wider than `room`, broken at spaces, or anywhere in a script without them.
    func wrap(_ text: String, scale: Float, room: Float) -> [String] {
        let key = Wrap(text: text, scale: scale, room: room)
        if let known = wrapped[key] { return known }
        if wrapped.count > 1_000 { wrapped.removeAll() }
        let lines = broken(text, scale: scale, room: room)
        wrapped[key] = lines
        return lines
    }

    private func broken(_ text: String, scale: Float, room: Float) -> [String] {
        text.components(separatedBy: "\n").flatMap { paragraph -> [String] in
            var lines: [String] = [], line = ""
            for piece in Self.pieces(paragraph) {
                let next = line + piece
                if width(next.trimmingCharacters(in: .whitespaces), scale: scale) <= room {
                    line = next
                    continue
                }
                if !line.isEmpty { lines.append(line.trimmingCharacters(in: .whitespaces)) }
                line = piece
                while width(line, scale: scale) > room, line.count > 1 {
                    var head = line
                    while width(head, scale: scale) > room, head.count > 1 { head.removeLast() }
                    lines.append(head)
                    line = String(line.dropFirst(head.count))
                }
            }
            return lines + [line.trimmingCharacters(in: .whitespaces)]
        }
    }

    /// Where a line may break: after a space, and either side of an East Asian letter.
    private static func pieces(_ text: String) -> [String] {
        var out: [String] = [], word = ""
        for character in text {
            let isWide = character.unicodeScalars.first.map { (0x2E80...0x9FFF).contains($0.value) || (0xF900...0xFFEF).contains($0.value) } ?? false
            if isWide {
                if !word.isEmpty { out.append(word) }
                word = ""
                out.append(String(character))
                continue
            }
            word.append(character)
            if character == " " {
                out.append(word)
                word = ""
            }
        }
        return word.isEmpty ? out : out + [word]
    }

    // MARK: The system's letters

    private func runs(_ text: String) -> [Run] {
        // As the console names a card: "Memory Card (PS2)/1".
        let cut = boxes[Self.mark] == nil ? nil : text.range(of: Self.mark + "/")
        if cut == nil, text.utf8.allSatisfy({ $0 < 0x80 }) { return [Run(text: text, face: .bios)] }
        if text.unicodeScalars.contains(where: { (0x590...0x8FF).contains($0.value) || (0xFB1D...0xFDFF).contains($0.value) || (0xFE70...0xFEFC).contains($0.value) }) {
            return [Run(text: text, face: .system)]
        }
        if let cut { return runs(String(text[..<cut.lowerBound])) + [Run(text: Self.mark, face: .symbol)] + runs("/" + text[cut.upperBound...]) }
        var out: [Run] = []
        for character in text {
            let face: Face = character.isASCII ? .bios : boxes[String(character)] != nil ? .symbol : .system
            // A space beside system letters belongs with them.
            if let last = out.last, last.face != .symbol, last.face == face || (character == " " && last.face == .system) {
                out[out.count - 1] = Run(text: last.text + String(character), face: last.face)
            } else {
                out.append(Run(text: String(character), face: face))
            }
        }
        return out
    }

    private static let face = CTFontCreateUIFontForLanguage(.emphasizedSystem, pointSize, nil)!
    private static let white = CGColor(gray: 1, alpha: 1)

    private static func line(_ text: String, _ colour: CGColor, stroke: CGFloat = 0) -> CTLine {
        CTLineCreateWithAttributedString(NSAttributedString(string: text, attributes: [
            NSAttributedString.Key(kCTFontAttributeName as String): face,
            NSAttributedString.Key(kCTForegroundColorAttributeName as String): colour,
            NSAttributedString.Key(kCTStrokeColorAttributeName as String): colour,
            NSAttributedString.Key(kCTStrokeWidthAttributeName as String): stroke,
        ]))
    }

    private static func width(_ text: String) -> Float {
        Float(CTLineGetTypographicBounds(line(text, white), nil, nil, nil))
    }

    private func picture(_ text: String) -> Picture? {
        if let known = pictures[text] { return known }
        let size = CGSize(width: min(CGFloat(Self.width(text)) + 2 * Self.margin, 2_000), height: 40)
        let width = Int((size.width * Self.sharpness).rounded(.up)), height = Int(size.height * Self.sharpness)
        var rgba = [UInt8](repeating: 0, count: width * height * 4)
        let drawn = rgba.withUnsafeMutableBytes { bytes -> Bool in
            guard let context = CGContext(data: bytes.baseAddress, width: width, height: height, bitsPerComponent: 8,
                                          bytesPerRow: width * 4, space: CGColorSpaceCreateDeviceRGB(),
                                          bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return false }
            context.scaleBy(x: Self.sharpness, y: Self.sharpness)
            context.setLineJoin(.round)
            let origin = CGPoint(x: Self.margin, y: size.height - Self.baseline)
            // The outline, 3 pixels across in the sheet's own dark grey, then the letters.
            context.textPosition = origin
            CTLineDraw(Self.line(text, CGColor(gray: 0.12, alpha: 1), stroke: 300 / Self.pointSize), context)
            context.textPosition = origin
            CTLineDraw(Self.line(text, Self.white), context)
            return true
        }
        guard drawn else { return nil }
        // Straight alpha, as the BIOS's textures have.
        for pixel in stride(from: 0, to: rgba.count, by: 4) where rgba[pixel + 3] > 0 {
            for channel in pixel..<pixel + 3 { rgba[channel] = UInt8(min(Int(rgba[channel]) * 255 / Int(rgba[pixel + 3]), 255)) }
        }
        guard let image = gl.image(PS2Texture(width: width, height: height, rgba: rgba)) else { return nil }
        if order.count >= Self.kept { pictures[order.removeFirst()] = nil }
        order.append(text)
        let made = Picture(image: image, size: [Float(width), Float(height)] / Float(Self.sharpness))
        pictures[text] = made
        return made
    }
}
#endif
