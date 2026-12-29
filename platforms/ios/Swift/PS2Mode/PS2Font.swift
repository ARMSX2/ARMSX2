// PS2Font.swift — the PS2 menu's letters, drawn from the BIOS's own sheet
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
/// FNTASCII's 32x40 cells, each glyph cut from half a texel left of its ink to a texel and a half
/// right of it and drawn 1:1, the next starting 3 pixels before the last one ends; a space is 13.
/// Characters the sheet lacks show as '?'.
struct PS2Font {
    private let cells: [(from: Float, to: Float)]
    private let sheet: SIMD2<Float>

    init(_ sheet: PS2Texture) {
        self.sheet = [Float(sheet.width), Float(sheet.height)]
        cells = (0..<96).map { cell in
            let x0 = cell % 8 * 32, y0 = cell / 8 * 40
            let inked = (0..<32).filter { x in
                (0..<40).contains { y in sheet.rgba[((y0 + y) * sheet.width + x0 + x) * 4 + 3] > 0 }
            }
            guard let first = inked.first, let last = inked.last else { return (Float(x0) + 0.5, Float(x0) + 12.5) }
            return (Float(x0 + first) - 0.5, Float(x0 + last) + 1.5)
        }
    }

    private func cell(_ character: Character) -> Int {
        let index = Int(character.asciiValue ?? 0) - 0x20
        return (0..<95).contains(index) ? index : 31
    }

    private func width(_ cell: Int) -> Float { cells[cell].to - cells[cell].from + 1 }

    func width(_ text: String, scale: Float = 1) -> Float {
        text.reduce(3 * scale) { $0 + (width(cell($1)) - 3) * scale }
    }

    /// Queues `text` from its top left; the caller flushes with the sheet.
    @MainActor
    func draw(_ text: String, at origin: SIMD2<Float>, _ colour: SIMD4<Float>, scale: Float = 1, spacing: Float = 0,
              with gl: PS2Renderer) {
        var x = origin.x
        for character in text {
            let index = cell(character), w = width(index) * scale, row = Float(index / 8) * 40
            gl.sprite([x, origin.y], [x + w, origin.y + 40 * scale], uv: SIMD2(cells[index].from, row + 0.5) / sheet,
                      SIMD2(cells[index].to, row + 39.5) / sheet, colour)
            x += w - 3 * scale + spacing
        }
    }
}
#endif
