// PS2Room.swift — the stage behind the PS2 main menu
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation
import simd

/// The main menu's stage as the BIOS draws it: the orbs on black, the black that clears as they come
/// up (or the veil with its soft round window), then five softening passes.
@MainActor
final class PS2Room {
    private let gl: PS2Renderer
    let frame: PS2Renderer.Target
    /// The softening passes' buffers, at the console's own size whatever the scene's scale: the frame
    /// as one field, and the smaller buffer (the BIOS's 320 x 150), so they blur as far as the BIOS's.
    private let field, small: PS2Renderer.Target
    /// The small buffer's rows: the BIOS's 150 to a 448-row frame, as many more to a taller one.
    private let smallRows: Float

    init?(_ gl: PS2Renderer) {
        self.gl = gl
        smallRows = (150 * gl.height / 448).rounded()
        guard let frame = gl.target(width: Int(gl.width * gl.scale), height: Int(gl.fieldHeight * gl.scale)),
              let field = gl.target(width: Int(gl.width), height: Int(gl.fieldHeight)),
              let small = gl.target(width: Int(gl.width / 2), height: Int(smallRows)) else { return nil }
        (self.frame, self.field, self.small) = (frame, field, small)
    }

    /// Draws the stage into `frame`: darkened by `black` (0...128) all over, or at 0 by the veil.
    func draw(black: Float, orbs: () -> Void) {
        gl.bind(frame.texture, clear: true)
        orbs()
        if black > 0 {
            gl.fill([0, 0, 0, black])
            gl.flush(nil, .dim)
        } else {
            veil()
        }
        soften()
    }

    /// Black over the whole frame but for a round window about the orbs' ring, clear inside 74 pixels
    /// of (266, 224) and at `alpha` from 111 on (both 16-sided).
    func veil(_ alpha: Float = 128) {
        func point(_ radius: Float, _ k: Int) -> SIMD2<Float> {
            let angle = Float(k % 16) * .pi / 8
            return [266 + radius * cos(angle), 224 + radius * sin(angle)]
        }
        let clear = SIMD4<Float>.zero, full = SIMD4<Float>(0, 0, 0, alpha)
        for k in 0..<16 {
            for (from, to, c) in [(Float(74), Float(111), clear), (111, 2_000, full)] {
                let a = point(from, k), b = point(from, k + 1), d = point(to, k), e = point(to, k + 1)
                gl.vertex(a, .zero, c); gl.vertex(b, .zero, c); gl.vertex(d, .zero, full)
                gl.vertex(b, .zero, c); gl.vertex(d, .zero, full); gl.vertex(e, .zero, full)
            }
        }
        gl.flush(nil, .dim)
    }

    /// Five passes through the 320 x 150 buffer and back, each 2 x 1 smaller than the last (the BIOS's
    /// own sizes). The GS samples a pixel at its top-left corner and Metal at its centre, so each
    /// pass's coordinates move back half a pixel's worth to read the same texels, and each keeps whole
    /// steps: ten cuts eat the faint edge of the orbs' glow, which rounding kept as a pale haze.
    ///
    /// The frame, drawn sharper at the scene's scale, is first brought down to one field: four
    /// bilinear taps a quarter each, so a line a console pixel wide keeps its weight.
    func soften() {
        let origin = SIMD2(gl.left, gl.top), size = SIMD2(gl.width, gl.height)
        let fieldSize = SIMD2(gl.width, gl.fieldHeight), smallSize = SIMD2(gl.width / 2, smallRows)
        let white = SIMD4<Float>(repeating: 128)
        gl.bind(field.texture, clear: true)
        let tap = max(0, (gl.scale - 2) / (2 * gl.scale))
        for k in 0..<4 {
            let offset = SIMD2(k & 1 == 0 ? -tap : tap, k & 2 == 0 ? -tap : tap)
            gl.sprite(origin, origin + size, uv: offset / fieldSize, (fieldSize + offset) / fieldSize, white)
            gl.flush(frame.image, .addFixed, fix: 32)
        }
        for pass in 0..<5 {
            let used = smallSize - 0.75 - SIMD2(2, 1) * Float(pass)
            gl.bind(small.texture, clear: pass == 0)
            let source = fieldSize - SIMD2(0, 1)
            var shift = source / used / 2
            gl.sprite(origin, origin + used * size / smallSize, uv: (0.5 - shift) / fieldSize,
                      (source + 0.5 - shift) / fieldSize, white)
            gl.flush(field.image, .opaque, whole: true)
            // Back into the field, and from the last pass into the frame, whose pixels are that much smaller.
            let last = pass == 4
            gl.bind(last ? frame.texture : field.texture)
            shift = used / source / 2 / (last ? gl.scale : 1)
            gl.sprite(origin, origin + size - SIMD2(0, 2), uv: (0.5 - shift) / smallSize,
                      (used + 0.5 - shift) / smallSize, white)
            gl.flush(small.image, .opaque, whole: true)
        }
    }
}
#endif
