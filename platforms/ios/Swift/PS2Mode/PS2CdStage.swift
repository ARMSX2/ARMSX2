// PS2CdStage.swift — the CD Player's rooms and cubes
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import CoreGraphics
import simd
import UIKit

/// The CD Player as the BIOS draws it. Its camera: frame x = 320 + 990 X / Z, frame y = 224 + 942 Y / Z.
///
/// Each track is a cube 11.37 across, turned so an edge faces the eye (its upper face under the number,
/// its lit front face turned down toward the eye). The tracks stand in rows of one to five, as many as
/// the CD needs, up to four rows in sight: each lower and nearer than the one behind it, the whole grid
/// further off the more rows it has. All places, colours and lights are measured off the BIOS's frames.
@MainActor
final class PS2CdStage {
    nonisolated static let rowsShown = 4
    /// Frames the list and the player take to change over.
    nonisolated static let switchFrames: Float = 30
    private nonisolated static let half: Float = 5.685, playerHalf: Float = 5.17
    private nonisolated static let playerCentre = SIMD3<Float>(-18, 1.42, 112.17)
    private nonisolated static let tilt: Float = 44.78 * .pi / 180
    /// The back row's height and depth for one to four rows.
    private nonisolated static let backRow: [SIMD2<Float>] = [[-1.90, 164.67], [-10.86, 213.12], [-19.33, 261.57], [-28.07, 309.99]]

    private let gl: PS2Renderer
    private let texture: PS2Renderer.Image?
    private var cover: (picture: CGImage, image: PS2Renderer.Image?)?

    init(_ gl: PS2Renderer, _ bios: PS2Bios) {
        self.gl = gl
        texture = gl.image(bios.resource("ICOIMAGE", "ICOBCDDA").flatMap { PS2Icon($0) }?.gsTexture)
    }

    // MARK: Where things stand

    nonisolated static func columns(_ tracks: Int) -> Int {
        switch tracks {
        case ...1: 1
        case ...4: 2
        case ...8: 3
        case ...15: 4
        default: 5
        }
    }

    nonisolated static func project(_ p: SIMD3<Float>) -> SIMD2<Float> { [320 + 990 * p.x / p.z, 224 + 942 * p.y / p.z] }

    /// Track `index`'s cube with row `top` the first in sight.
    nonisolated static func centre(_ index: Int, top: Int, of tracks: Int) -> SIMD3<Float> {
        let columns = columns(tracks), rows = min(max((tracks + columns - 1) / columns, 1), rowsShown), row = Float(index / columns - top)
        return [(Float(index % columns) - Float(columns - 1) / 2) * 24.83, backRow[rows - 1].x + row * 17.43, backRow[rows - 1].y - row * 16.88]
    }

    /// The middle of its upper face, under its number, or of its lit one.
    nonisolated static func face(_ index: Int, top: Int, of tracks: Int, isUpper: Bool) -> SIMD3<Float> {
        let (s, c) = (sin(tilt), cos(tilt))
        return centre(index, top: top, of: tracks) + (isUpper ? [0, -c, -s] : [0, s, -c]) * half
    }

    /// The number on a face `z` away, in sixteenths of the letters' height.
    nonisolated static func numberScale(_ z: Float) -> Float { ((0.2107 + 126.8 / z) * 16).rounded() / 16 }

    /// A track's colour, a wheel of 36: each of red, green and blue rises over 15 tracks, falls over 15
    /// and rests for 6, a third of the wheel apart.
    nonisolated static func colour(_ track: Int) -> SIMD3<Float> {
        func wheel(_ peak: Int) -> Float {
            let away = ((track - peak) % 36 + 36) % 36
            return switch away {
            case 0: 183
            case ...14: (56 + 128 * Float(15 - away) / 15).rounded(.down)
            case ...21: 56
            default: (55 + 128 * Float(away - 21) / 15).rounded(.down)
            }
        }
        return [wheel(26), wheel(14), wheel(2)]
    }

    // MARK: Drawing

    /// The rooms and the cubes. `player` is how far the player has come in (0...1), `turned` how many
    /// frames its cube has.
    func draw(_ room: PS2CardStage, tracks: Int, top: Int, playing: Int, player: Float, isComing: Bool, turned: Float, picture: CGImage?) {
        if player < 1 { room.room() }
        if player > 0 {
            // Its own room, grey from 44 at the top to 128 at the bottom, over the list's.
            let from = SIMD2(gl.left, gl.top), to = from + SIMD2(gl.width, gl.height)
            func shade(_ y: Float) -> SIMD4<Float> { SIMD4(SIMD3(repeating: 44 + 84 * y / 448) * room.light, 128 * player) }
            for (x, y) in [(from.x, from.y), (to.x, from.y), (from.x, to.y), (to.x, from.y), (from.x, to.y), (to.x, to.y)] {
                gl.vertex([x, y], .zero, shade(y))
            }
            gl.flush(nil, .alpha)
        }
        if cover?.picture !== picture {
            cover = picture.map { ($0, gl.image(PS2Texture($0), mipmapped: true)) }
        }
        // With Album Covers the cubes wear the CD's picture, in its own colours under the BIOS's light.
        let worn = cover?.image, image = worn ?? texture
        guard image != nil else { return }
        if player < 1, tracks > 0 {
            let columns = Self.columns(tracks), first = top * columns
            let pose = simd_float3x3(SIMD3(1, 0, 0), SIMD3(0, cos(Self.tilt), sin(Self.tilt)), SIMD3(0, -sin(Self.tilt), cos(Self.tilt)))
            for index in first..<min(tracks, first + columns * Self.rowsShown) {
                cube(Self.centre(index, top: top, of: tracks), pose, worn == nil ? Self.colour(index) : SIMD3(repeating: 128),
                     Self.half, 128 * (1 - player), isCover: worn != nil)
            }
            gl.flush(image, player > 0 ? .alpha : .opaque, depth: .nearer)
        }
        // It comes from the distance along its own line of sight, its size growing evenly.
        let near: Float = UIAccessibility.isReduceMotionEnabled ? (isComing ? 1 : 0)
            : isComing ? min((player * Self.switchFrames + 1.5) / 31.5, 1) : player
        if player > 0, near > 0.01 {
            // Going back it stands square, from the press on.
            let a = isComing ? turned * 2 * .pi / 2048 : 0, c = cos(a), s = sin(a)
            // About all three of its axes at once, a 2048th of a turn a frame each.
            let x = simd_float3x3(SIMD3(1, 0, 0), SIMD3(0, c, -s), SIMD3(0, s, c))
            let y = simd_float3x3(SIMD3(c, 0, s), SIMD3(0, 1, 0), SIMD3(-s, 0, c))
            let z = simd_float3x3(SIMD3(c, s, 0), SIMD3(-s, c, 0), SIMD3(0, 0, 1))
            cube(Self.playerCentre / near, x * y * z, worn == nil ? Self.colour(playing) : SIMD3(repeating: 128), Self.playerHalf, 128, isCover: worn != nil)
            gl.flush(image, .opaque, depth: .nearer)
        }
    }

    /// The faces of a cube that face the eye, each as the BIOS lays one: nine points, eight triangles
    /// about the middle, each point's colour `base` less the light baked into it.
    private func cube(_ centre: SIMD3<Float>, _ pose: simd_float3x3, _ base: SIMD3<Float>, _ half: Float, _ alpha: Float, isCover: Bool) {
        let corners = (0..<8).map { bits in
            centre + pose * (SIMD3(bits & 1 != 0 ? 1 : -1, bits & 2 != 0 ? 1 : -1, bits & 4 != 0 ? 1 : -1) * half)
        }
        for (index, face) in Self.faces.enumerated() {
            let q = face.corners.map { corners[$0] }
            guard simd_dot(pose * face.normal, q[0] + q[2]) < 0 else { continue }
            func point(_ i: Int) -> SIMD3<Float> {
                let u = Float(i % 3) / 2, v = Float(i / 3) / 2
                return simd_mix(simd_mix(q[0], q[1], SIMD3(repeating: u)), simd_mix(q[3], q[2], SIMD3(repeating: u)), SIMD3(repeating: v))
            }
            // The whole texture, held off its edge as the BIOS's; a cover turned round where it would
            // read mirrored.
            let edge: Float = isCover ? 0 : index == 0 ? 1.5 / 128 : 1.0 / 128, steps = [edge, 0.5, 1 - edge]
            func vertex(_ i: Int) {
                let p = point(i), u = steps[i % 3]
                gl.vertex(Self.project(p), [isCover && face.isTurned ? 1 - u : u, steps[i / 3]],
                          SIMD4(simd_clamp(base + face.light[i], .zero, SIMD3(repeating: 255)), alpha), depth: p.z, z: min(max(1 - p.z / 1024, 0), 1))
            }
            for i in 0..<8 {
                vertex(Self.rim[i])
                vertex(Self.rim[(i + 1) % 8])
                vertex(4)
            }
        }
    }

    /// A grid's rim, round the middle.
    private static let rim = [0, 1, 2, 5, 8, 7, 6, 3]

    /// Front, top, bottom, left, right, back. The corners by their bits (1 = +x, 2 = +y, 4 = +z), the
    /// texture's u from the first to the second and v from the first to the fourth; the light at each
    /// point, taken off the track's colour.
    private static let faces: [(corners: [Int], normal: SIMD3<Float>, isTurned: Bool, light: [Float])] = [
        ([0, 1, 3, 2], [0, 0, -1], false, [-4, -12, -23, 0, -7, -23, -4, -11, -23]),
        ([0, 1, 5, 4], [0, -1, 0], true, [-31, -35, -44, -35, -42, -52, -44, -52, -56]),
        ([2, 3, 7, 6], [0, 1, 0], false, [-36, -39, -43, -39, -41, -46, -43, -46, -49]),
        ([4, 0, 2, 6], [-1, 0, 0], false, [-23, -12, -4, -23, -7, 0, -23, -11, -4]),
        ([5, 1, 3, 7], [1, 0, 0], true, [Float](repeating: -56, count: 9)),
        ([5, 4, 6, 7], [0, 0, 1], false, [Float](repeating: -56, count: 9)),
    ]
}
#endif
