// PS2Towers.swift — the startup's towers, one for every game played
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation
import simd

/// One tower for every game the console has started, standing on a grid under the boot's cubes and
/// growing with each start, as the BIOS builds them from the play history (PS2History).
///
/// Each of the history's 21 places owns six cells of a 14 x 9 grid. A game's first tower stands in its
/// first cell, and every tenth start from the 14th sets another of its six going. A new game's block
/// hangs over its cell, a step lower with each start, stands on the ground from the fourth and then
/// rises a step a start to its full height at the 13th. Square towers of TEXOWAL0 panels, the top lit
/// and the sides from half as bright at the top to black at the ground, in the cubes' scene and camera.
@MainActor
struct PS2Towers {
    private struct Tower {
        let centre: SIMD2<Float>
        /// The depths of its top and of its foot.
        let top, base: Float
        /// Its top's light (GS scale).
        let light: Float
    }

    private struct Corner {
        var p: SIMD3<Float>
        var uv: SIMD2<Float>
        var light: Float

        func mixed(_ other: Corner, _ t: Float) -> Corner {
            Corner(p: simd_mix(p, other.p, SIMD3(repeating: t)), uv: simd_mix(uv, other.uv, SIMD2(repeating: t)),
                   light: light + (other.light - light) * t)
        }
    }

    private let wall: PS2Renderer.Image
    private let towers: [Tower]

    init?(_ gl: PS2Renderer, _ bios: PS2Bios, _ history: [PS2History.Entry?]) {
        guard history.contains(where: { $0 != nil }),
              let wall = gl.image(bios.texture("TEXOWAL0"), mipmapped: true) else { return nil }
        self.wall = wall
        var towers: [Tower] = []
        for (place, entry) in history.enumerated() {
            guard let entry else { continue }
            for bit in 0..<6 where bit == entry.growing || entry.towers >> bit & 1 != 0 {
                // How far down a new game's block has come (1 on the ground) and how tall a tower
                // stands, by its count.
                var landed: Float = 1, tall: Float = 1
                if bit == entry.growing {
                    let step = entry.count < 14 ? entry.count : (entry.count - 14) % 10 + 4
                    landed = min(1, 0.2 * Float(step + 1))
                    tall = min(1, 0.1 * Float(max(1, step - 3)))
                }
                let index = (place * 6 + bit) * 2
                let cell = SIMD2(Self.cells[index], Self.cells[index + 1])
                let moved = Self.moved[cell] ?? .zero
                // The cell's place on the OSD's grid, and where the BIOS's frames put it in the scene.
                let x = 4 * (-13.7428 + 1.3 * Float(cell.x) + moved.x + 4.8)
                let y = 4 * (11.7512 - 1.3 * Float(cell.y) - 6.5)
                let length = max(3, 30 * tall)
                // A new game's block hangs 15 (1 - landed) of the OSD's units over where it will stand.
                let top = Self.unit * (6 * (-2.5366 + moved.y) + 30 - length - 15 * (1 - landed)) + 43.10285
                // Its light: a share of full brightness for each cell, as tall as the tower is.
                let hash = UInt32(cell.x * 73 + cell.y * 151 + 37) &* 0x9E37_79B1
                let share = Float(hash >> 8) / 16_777_216
                towers.append(Tower(
                    centre: Self.u * x + Self.v * y + [-0.008115, -0.080311],
                    top: top, base: top + Self.unit * length,
                    light: landed < 1 ? 64 * share + 24 : 255 * share * tall + 4
                ))
            }
        }
        // Far tops first: nearer towers paint over them.
        self.towers = towers.sorted { $0.top > $1.top }
    }

    /// Draws the towers into the bound target, seen by the cubes' camera: flown `travel` into the scene
    /// and rolled by `roll`.
    func draw(travel: Float, roll: simd_float2x2, with gl: PS2Renderer) {
        // Half a tower's side, along the grid's own axes.
        let u = simd_normalize(Self.u) * 1.1128, v = simd_normalize(Self.v) * 1.1128
        for tower in towers where tower.base - travel >= Self.near {
            func corner(_ across: Float, _ down: Float, _ depth: Float, _ uv: SIMD2<Float>, _ light: Float) -> Corner {
                Corner(p: SIMD3(roll * (tower.centre + u * across + v * down), depth - travel), uv: uv, light: light)
            }
            // The whole texture down each face: texels 17 to 273 of 256, held at the edge.
            let low: Float = 17 / 256, high: Float = 273 / 256
            for (a, b) in [(SIMD2<Float>(-1, 1), SIMD2<Float>(-1, -1)), ([1, -1], [1, 1]), ([-1, -1], [1, -1]), ([1, 1], [-1, 1])] {
                let middle = (a + b) / 2
                let normal = u * middle.x + v * middle.y
                guard simd_dot(normal, tower.centre + normal) < 0 else { continue }
                let side = tower.light * 0.55
                draw([corner(a.x, a.y, tower.top, [low, low], side), corner(b.x, b.y, tower.top, [low, high], side),
                      corner(b.x, b.y, tower.base, [high, high], 0), corner(a.x, a.y, tower.base, [high, low], 0)], with: gl)
            }
            draw([corner(-1, -1, tower.top, [low, low], tower.light), corner(1, -1, tower.top, [high, low], tower.light),
                  corner(1, 1, tower.top, [high, high], tower.light), corner(-1, 1, tower.top, [low, high], tower.light)], with: gl)
        }
        gl.flush(wall, .opaque)
    }

    /// One face, cut at the near plane and laid as a fan.
    private func draw(_ face: [Corner], with gl: PS2Renderer) {
        var cut: [Corner] = []
        for (k, corner) in face.enumerated() {
            let next = face[(k + 1) % face.count]
            if corner.p.z >= Self.near { cut.append(corner) }
            if (corner.p.z >= Self.near) != (next.p.z >= Self.near) {
                cut.append(corner.mixed(next, (Self.near - corner.p.z) / (next.p.z - corner.p.z)))
            }
        }
        guard cut.count >= 3 else { return }
        for k in 1..<(cut.count - 1) {
            for corner in [cut[0], cut[k], cut[k + 1]] {
                gl.vertex(PS2Scene.project(corner.p), corner.uv, SIMD4(SIMD3(repeating: corner.light), 128), depth: corner.p.z)
            }
        }
    }

    private static let near: Float = 0.5
    /// The OSD's units to the cubes', and its grid's axes in the scene, as the BIOS's frames put them.
    private static let unit: Float = 0.5714
    private static let u = SIMD2<Float>(0.568885, -0.053833), v = SIMD2<Float>(0.053103, 0.553534)

    /// Each of the history's 21 places' six cells (column, row), from the OSD.
    private static let cells = [
        0, 0, 0, 1, 0, 2, 0, 3, 1, 0, 1, 1, 1, 2, 2, 0, 2, 1, 2, 2, 3, 0, 4, 0,
        4, 1, 5, 0, 5, 1, 6, 0, 6, 1, 6, 2, 7, 0, 7, 1, 8, 0, 8, 1, 8, 2, 8, 3,
        9, 0, 9, 1, 10, 0, 10, 1, 10, 2, 11, 0, 12, 0, 12, 1, 13, 0, 13, 1, 13, 2, 13, 3,
        1, 3, 2, 3, 3, 1, 3, 2, 3, 3, 4, 2, 5, 2, 5, 3, 5, 4, 6, 3, 7, 2, 7, 3,
        9, 2, 9, 3, 9, 5, 10, 3, 10, 4, 10, 5, 11, 1, 11, 2, 11, 3, 11, 4, 12, 2, 12, 3,
        0, 4, 1, 4, 2, 4, 2, 5, 2, 6, 3, 4, 3, 5, 3, 6, 4, 3, 4, 4, 4, 5, 4, 6,
        5, 5, 5, 6, 6, 4, 6, 5, 7, 4, 7, 5, 8, 4, 8, 5, 8, 6, 9, 4, 9, 6, 9, 7,
        12, 4, 13, 4, 13, 5, 13, 6, 13, 7, 13, 8, 0, 5, 0, 6, 1, 5, 1, 6, 1, 7, 2, 7,
        0, 7, 0, 8, 1, 8, 2, 8, 3, 7, 3, 8, 4, 7, 4, 8, 5, 7, 5, 8, 6, 6, 6, 7,
        6, 8, 7, 6, 7, 7, 7, 8, 8, 7, 8, 8, 9, 8, 10, 6, 10, 7, 10, 8, 11, 7, 11, 8,
        11, 5, 11, 6, 12, 5, 12, 6, 12, 7, 12, 8,
    ]

    /// The cells the OSD stands off its even grid: across, and in depth.
    private static let moved: [SIMD2<Int>: SIMD2<Float>] = [
        [0, 3]: [0.6, 0], [0, 4]: [0, -4.0147], [1, 3]: [0.3, 1.604], [2, 2]: [0, -0.7052],
        [2, 4]: [0, -0.6411], [3, 3]: [0, -0.8335], [3, 4]: [0, -1.4749], [3, 8]: [0, -0.7052],
        [4, 3]: [0, -2.8684], [4, 4]: [0, -1.9121], [4, 6]: [0, -1.0259], [5, 3]: [0, -2.8727],
        [5, 4]: [0, -1.2825], [5, 6]: [0, -1.0259], [6, 3]: [0, -0.8335], [6, 4]: [0, -1.9121],
        [6, 5]: [0, -1.2825], [6, 6]: [0, 2.5061], [7, 4]: [0, -1.2825], [7, 7]: [0, -1.9881],
        [8, 2]: [0, -2.5013], [8, 3]: [0, -2.0522], [8, 4]: [0, -1.0259], [8, 5]: [0, -2.0396],
        [8, 6]: [0, -0.3166], [8, 7]: [0, 1.918], [9, 4]: [0, -0.8284], [9, 5]: [0, -0.3429],
        [10, 2]: [0, 3.2718], [10, 5]: [0, -0.3184], [10, 6]: [0, -1.73], [11, 3]: [0, -0.5096],
        [11, 4]: [0, -1.0834], [11, 5]: [0, -0.3184], [12, 5]: [0, -0.6371],
    ]
}
#endif
