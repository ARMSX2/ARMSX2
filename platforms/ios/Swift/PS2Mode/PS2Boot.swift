// PS2Boot.swift — the PS2's startup: fog, towers, lights and glass cubes
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation
import simd

/// The startup rebuilt from the BIOS's own draws (GS dumps of the real BIOS): a camera flying forward
/// and rolling through six fog planes, past five glass cubes and four drifting lights.
@MainActor
final class PS2Boot {
    private let gl: PS2Renderer
    private let fog: [PS2Renderer.Image?]
    private let stone, glow: PS2Renderer.Image?
    private let masks: [PS2Renderer.Image?]
    private let towers: PS2Towers?

    init(_ gl: PS2Renderer, _ bios: PS2Bios, history: [PS2History.Entry?]) {
        self.gl = gl
        fog = ["TEXOFOG4", "TEXOFOG2", "TEXOFOG1"].map { gl.image(bios.texture($0), repeats: true) }
        stone = gl.image(bios.texture("TEXOREF"), repeats: true)
        glow = gl.image(bios.textureGSAlpha("TEXOCRBL"))
        masks = ["TEXOBLP", "TEXOBLPR"].map { gl.image(bios.alphaMask($0), repeats: true) }
        towers = PS2Towers(gl, bios, history)
    }

    /// Draws frame `f` into `target`, with `copy` for the glass to look through.
    func draw(_ f: Float, into target: PS2Renderer.Target, copy: PS2Renderer.Target) {
        // The boot camera, as the real BIOS's cubes place it: how far it has flown into the scene (in
        // half a cube's edge) and how far it has rolled, both steady from frame 78 and rushing from 300.
        let d = f - 78, rush = max(0, (f - 300) / PS2Scene.fields)
        let travel = 0.010414 * d + 7.2e-6 * d * d + 5 * rush * rush
        let angle = (0.05652 * d + 20.7 * rush * rush) * .pi / 180
        // The towers stand under the fog, drawn first as the BIOS draws them.
        towers?.draw(travel: travel, roll: Self.rotation(angle), with: gl)
        fogPlanes(f / PS2Scene.fields, roll: Self.rotation(angle - 4.56 * .pi / 180))
        lights(f)
        for cube in Self.cubes {
            draw(cube, d, travel: travel, roll: Self.rotation(angle), into: target, copy: copy)
        }
    }

    private static func rotation(_ angle: Float) -> simd_float2x2 {
        simd_float2x2([cos(angle), sin(angle)], [-sin(angle), cos(angle)])
    }

    /// Six fog planes, evenly spaced in depth, each a grid of TEXOFOG cells (32 texels a cell) whose
    /// texture drifts sideways, faster on the nearer planes. A vertex's colour falls off from the
    /// planes' shared centre as (1 - (r / 3.2 cells)^2)^2; the planes are added at FIX 20.
    private func fogPlanes(_ t: Float, roll: simd_float2x2) {
        let s = t - 1.3, r = max(0, t - 5)
        let travel = 3.7876e-4 * s + 1.6517e-5 * s * s + 2.408e-3 * r * r + 2.6751e-4 * r * r * r
        for (plane, drift) in Self.fogDrift.enumerated() {
            let z = 0.01907 - 0.000818 * Float(plane) - travel
            guard z > 1e-4 else { continue }
            // The console's pixels are not square: one is this much shorter than it is wide.
            let cell = SIMD2<Float>(1, 0.926) / z
            let centre = SIMD2(320, 224) + roll * SIMD2(-0.986, -0.477) / z
            let reach = 3.2 * cell.x
            let offset = (drift.from + drift.speed * s) / 64
            let rows = Int((reach / cell.y).rounded(.up))
            func lit(_ x: Int, _ y: Int) -> Float {
                let p = SIMD2(Float(x), Float(y)) * cell
                let fall = max(0, 1 - simd_length_squared(p) / (reach * reach))
                return fall * fall
            }
            for y in -rows..<rows {
                for x in -rows..<rows {
                    let corners = [(x, y), (x + 1, y), (x, y + 1), (x + 1, y + 1)]
                    guard corners.contains(where: { lit($0.0, $0.1) > 0 }) else { continue }
                    for (cx, cy) in Self.strip.map({ corners[$0] }) {
                        gl.vertex(centre + roll * (SIMD2(Float(cx), Float(cy)) * cell),
                                  [Float(cx) * 0.5 + offset, Float(cy) * 0.5 + 0.5],
                                  SIMD4(SIMD3(19, 30, 76) * lit(cx, cy), 128))
                    }
                }
            }
            gl.flush(fog[plane % 3], .addFixed, fix: 20)
        }
    }

    /// The four drifting lights: each a soft glow of its colour round a small white one, both laid four
    /// times along its last four frames, newest brightest, over a trail of its places every 8 frames
    /// back, fading over 15 points. The BIOS draws the trails antialiased (the GS blends those by their
    /// coverage), so they lay their light over the fog.
    private func lights(_ f: Float) {
        guard f >= 54 else { return }
        for light in Self.lights {
            var last = light.at(f)
            for point in 1..<max(1, min(15, 1 + Int((f - 54) / 8))) {
                let next = light.at(f - 8 * Float(point))
                gl.line([last.x, last.y], [next.x, next.y],
                        SIMD4(light.colour * (1 - Float(point - 1) / 16), 128), SIMD4(light.colour * (1 - Float(point) / 16), 128))
                last = next
            }
        }
        gl.flush(nil, .addCover)
        for light in Self.lights {
            for (layer, alpha) in [(4, 2), (9, 4), (14, 7), (19, 9)].enumerated() {
                let p = light.at(f - Float(3 - layer)), centre = SIMD2(p.x, p.y)
                let half = SIMD2(0.5, 0.4565) * p.z
                gl.sprite(centre - half, centre + half, SIMD4(light.colour, Float(alpha.0)))
                gl.sprite(centre - half * 0.312, centre + half * 0.312, [128, 128, 128, Float(alpha.1)])
            }
        }
        gl.flush(glow, .addGS)
    }

    /// One glass cube, fixed in the scene and spinning on its own axis, drawn pass for pass as the BIOS
    /// draws it: the frame copied; the far faces into the copy looking through to the frame (bent along
    /// each face's normal), then the TEXOREF reflection twice, each time through an alpha mask; the near
    /// faces into the frame looking through the copy, with the reflection the same way, a little brighter.
    private func draw(_ cube: Cube, _ d: Float, travel: Float, roll: simd_float2x2,
                      into target: PS2Renderer.Target, copy: PS2Renderer.Target) {
        guard cube.centre.z - travel >= 2.5 else { return }
        let camera = simd_float3x3(SIMD3(roll.columns.0, 0), SIMD3(roll.columns.1, 0), [0, 0, 1])
        let turn = camera * Self.rotation(cube.spin * d) * Self.rotation(cube.pose)
        let centre = camera * cube.centre - [0, 0, travel]
        // Corner bits: 4 = +x, 2 = +y, 1 = +z.
        let corners = (0..<8).map { bits in
            centre + turn * SIMD3(bits & 4 != 0 ? 1 : -1, bits & 2 != 0 ? 1 : -1, bits & 1 != 0 ? 1 : -1)
        }
        guard corners.allSatisfy({ $0.z >= 1 }) else { return }
        let faces = Self.faceCorners.enumerated().map { index, bits in
            let axis = [turn.columns.0, turn.columns.1, turn.columns.2][index / 2]
            let normal = index & 1 == 0 ? -axis : axis
            return Face(corners: bits.map { corners[$0] }, normal: normal, centre: centre + normal)
        }
        gl.bind(copy.texture)
        gl.fill(SIMD4(repeating: 128))
        gl.flush(target.image, .opaque)
        glass(faces.filter { !$0.isNear }, through: target, near: false)
        gl.bind(target.texture)
        glass(faces.filter(\.isNear), through: copy, near: true)
    }

    private func glass(_ faces: [Face], through behind: PS2Renderer.Target, near: Bool) {
        for face in faces {
            // Tinted by how square it faces the eye.
            let edge = face.edge
            let tint: SIMD4<Float> = near ? SIMD4(repeating: 128)
                : [min(128, 106 + 15 * edge), min(128, 106 + 15 * edge), min(128, 121 + 15 * edge), 128]
            let bend = (near ? SIMD2<Float>(-405, -295.7) : SIMD2(-369, -263.4)) * SIMD2(face.normal.x, face.normal.y) / face.centre.z
            for k in Self.strip {
                let p = PS2Scene.project(face.corners[k])
                gl.vertex(p, gl.targetUV(p + bend), tint)
            }
        }
        gl.flush(behind.image, .opaque)
        for mask in masks {
            // The mask: the face's alpha, the whole texture across it.
            for face in faces {
                for k in Self.strip {
                    gl.vertex(PS2Scene.project(face.corners[k]), [Float(k & 1), Float(k >> 1)], SIMD4(repeating: 128))
                }
            }
            gl.flush(mask, .mask)
            // The reflection through it, looked up by the face's normal and the eye's ray, faint,
            // brighter toward the edge.
            for face in faces {
                let light: SIMD2<Float> = near ? [11 + 6 * face.edge, 12 + 7 * face.edge] : [7 + 4 * face.edge, 8 + 5 * face.edge]
                for k in Self.strip {
                    let ray = simd_normalize(face.corners[k])
                    let uv: SIMD2<Float> = near
                        ? [63.98 + 64.2 * face.normal.y + 85.1 * ray.y, 64.02 + 66.19 * face.normal.x + 84.61 * ray.x]
                        : [64.09 - 32.75 * face.normal.y + 77.82 * ray.y, 63.87 - 33.53 * face.normal.x + 76.36 * ray.x]
                    gl.vertex(PS2Scene.project(face.corners[k]), uv / 128, [light.x, light.x, light.y, 128])
                }
            }
            gl.flush(stone, .addDestination)
        }
    }

    /// The rotation by a vector, its length the angle.
    private static func rotation(_ vector: SIMD3<Float>) -> simd_float3x3 {
        let angle = simd_length(vector)
        return angle < 1e-9 ? matrix_identity_float3x3 : simd_float3x3(simd_quatf(angle: angle, axis: vector / angle))
    }

    private struct Face {
        let corners: [SIMD3<Float>]
        let normal, centre: SIMD3<Float>
        var isNear: Bool { simd_dot(normal, centre) < 0 }
        /// 0 for a face square to the eye, 1 for one seen edge on.
        var edge: Float {
            let turned = 1 - abs(simd_dot(normal, simd_normalize(centre)))
            return turned * turned
        }
    }

    /// Half an edge is 1: the centre in the scene (the camera's space at frame 78), the rotation vector
    /// of its pose then, and its spin a frame.
    private struct Cube {
        let centre, pose, spin: SIMD3<Float>
    }

    private struct Light {
        let colour: SIMD3<Float>
        /// Its place and glow width (x, y, width in frame pixels) every 12 frames from frame 78.
        let path: [SIMD3<Float>]

        /// Between the measured places a Catmull-Rom curve; before the first and after the last it runs
        /// on in a straight line, off the screen as the BIOS's do into the fade.
        func at(_ f: Float) -> SIMD3<Float> {
            let s = (f - 78) / 12, last = path.count - 1
            if s < 0 { return path[0] + (path[1] - path[0]) * s }
            if s >= Float(last) { return path[last] + (path[last] - path[last - 1]) * (s - Float(last)) }
            let i = Int(s), u = s - Float(i)
            let a = path[max(0, i - 1)], b = path[i], c = path[i + 1], e = path[min(last, i + 2)]
            let linear = (c - a) * u
            let square = (2 * a - 5 * b + 4 * c - e) * (u * u)
            let cubic = (3 * b - a - 3 * c + e) * (u * u * u)
            return 0.5 * (2 * b + linear + square + cubic)
        }
    }

    /// A quad's corners (a 2 x 2 grid) as two triangles.
    private static let strip = [0, 1, 2, 1, 2, 3]
    /// Each cube face's corners as a 2 x 2 grid, faces -x, +x, -y, +y, -z, +z.
    private static let faceCorners = [[0, 1, 2, 3], [4, 5, 6, 7], [0, 1, 4, 5], [2, 3, 6, 7], [0, 2, 4, 6], [1, 3, 5, 7]]
    /// Each fog plane's texture, in texels: where it starts and how fast it drifts.
    private static let fogDrift: [(from: Float, speed: Float)] = [
        (30.79, -2.685), (29.75, -4.987), (28.89, -6.905), (28.2, -8.439), (27.68, -9.59), (27.33, -10.357),
    ]

    private static let cubes = [
        Cube(centre: [7.1975, 0.3382, 26.8407], pose: [-2.37568, 1.96386, 0.60242], spin: [-0.0022071, -0.0032583, -0.0000283]),
        Cube(centre: [-1.9691, -2.0050, 21.3078], pose: [-0.02263, 0.99514, 0.40956], spin: [-0.0038305, 0.0020518, 0.0002993]),
        Cube(centre: [6.1240, -5.8833, 20.6767], pose: [1.13730, 0.40922, 0.79349], spin: [0.0054725, -0.0010235, 0.0014431]),
        Cube(centre: [-8.0944, -4.0565, 19.7912], pose: [-2.29832, 1.55080, 0.54820], spin: [0.0043531, -0.0007983, 0.0033700]),
        Cube(centre: [-5.8945, 4.9788, 18.8256], pose: [-0.20151, -0.00232, 1.45309], spin: [0.0027578, 0.0029349, 0.0033439]),
    ]

    /// Measured on the real BIOS.
    private static let lights = [
        Light(colour: [16, 64, 0], path: [
            [181.5, 279.62, 29.38], [168.44, 280.56, 29.62], [157.53, 280.94, 29.81], [149.12, 280.56, 30], [143.56, 279.69, 30],
            [141, 278.25, 30], [141.59, 276.38, 29.81], [145.28, 274.25, 29.56], [152.09, 271.81, 29.31], [161.75, 269.31, 29.62],
            [174.03, 266.75, 29.81], [188.66, 264.31, 29.94], [205.12, 262, 30], [223.16, 260, 29.94], [242.28, 258.31, 29.94],
            [262.06, 256.94, 29.88], [282.19, 255.88, 29.75], [302.31, 255.19, 29.62], [322.09, 254.94, 29.56], [341.19, 255.19, 29.62],
            [359.47, 257.5, 30.94], [377.62, 263.5, 33.62], [396.06, 275.38, 37.75], [414.94, 296.06, 43.75], [433.78, 330.62, 52.44],
            [451.59, 389.94, 65.56], [464.19, 457.69, 83.38],
        ]),
        Light(colour: [64, 16, 32], path: [
            [416.47, 203.12, 21.94], [409.69, 201.5, 22.12], [401.28, 199.81, 22.31], [391.25, 197.94, 22.5], [379.66, 195.81, 22.81],
            [366.53, 193.31, 23.19], [351.91, 190.5, 23.56], [336, 187.25, 24], [318.84, 183.56, 24.56], [300.66, 179.38, 25.69],
            [281.72, 174.75, 26.81], [262.31, 169.69, 28], [242.81, 164.19, 29.25], [223.69, 158.38, 30.5], [205.34, 152.31, 31.81],
            [188.41, 146.06, 33.06], [173.38, 139.94, 34.38], [160.84, 134.06, 35.56], [151.31, 128.69, 36.75], [144.84, 122.81, 38.06],
            [140.31, 110.56, 41.12], [138.06, 90.06, 46.5], [139.06, 58.94, 55], [145.41, 12.38, 68.31],
        ]),
        Light(colour: [64, 0, 0], path: [
            [322.25, 176.62, 24.88], [339.06, 179.62, 24.25], [354.84, 183.06, 23.56], [369.38, 187, 23], [382.44, 191.25, 22.5],
            [393.94, 195.81, 22], [403.78, 200.75, 21.56], [411.84, 205.81, 21.19], [418.06, 211.06, 21], [422.44, 216.44, 21.25],
            [424.91, 221.88, 21.56], [425.44, 227.44, 22], [423.97, 232.88, 22.44], [420.5, 238.38, 23], [415.03, 243.81, 23.69],
            [407.5, 249.06, 24.38], [397.84, 254.12, 25.19], [386.12, 259, 26.12], [372.31, 263.62, 27.25], [356.31, 268.31, 28.62],
            [337.03, 274, 31.44], [312.62, 279.62, 36], [280.09, 283.5, 43.19], [234.12, 282.44, 54.5], [162.44, 269.69, 73.88],
            [23.72, 224.62, 114.94],
        ]),
        Light(colour: [32, 16, 64], path: [
            [217.94, 323.94, 29.88], [209.53, 326.25, 30.06], [204.28, 327.31, 30.19], [202.47, 327, 30.06], [204.22, 325.5, 29.81],
            [209.47, 322.81, 29.44], [217.97, 319.25, 28.94], [229.31, 314.81, 28.25], [242.94, 310, 27.62], [258.31, 304.81, 27.5],
            [274.78, 299.5, 27.31], [291.84, 294.12, 27.06], [308.97, 288.88, 26.81], [325.72, 283.81, 26.56], [341.72, 278.94, 26.31],
            [356.62, 274.38, 26.12], [370.25, 270, 26], [382.44, 265.75, 25.88], [393.06, 261.62, 25.88], [402.06, 258, 26.12],
            [410.22, 257.06, 27.44], [418.09, 259.5, 30.06], [426.16, 265.94, 34.06], [434.94, 277.19, 40], [445.56, 295.38, 48.62],
            [460.97, 325.38, 62.31], [491.56, 383.31, 87.88],
        ]),
    ]
}
#endif
