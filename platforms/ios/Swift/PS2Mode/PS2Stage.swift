// PS2Stage.swift — the room behind System Configuration: the tunnel, the clock's rods and the cubes
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation
import simd

/// System Configuration's room as the BIOS draws it, pass for pass: a tunnel of TEXCKABE whose radius
/// swells in a travelling wave; a clock of twelve glass rods round a hub, the hour's rod set apart and
/// cut where the minutes fall, the wheel turning about it once a minute; the menu's orbs at the hub;
/// the rods' glow; the main menu's softening; then five glass cubes, sharp, one per item of the list.
///
/// Everything sits in the console's camera space (`PS2Scene.project`). Time is the BIOS's frame counter.
/// Made for the frame and scale the renderer has, and made again when they change.
@MainActor
final class PS2Stage {
    /// A flat face of the glass, its corners in order round it and its outward normal.
    private struct Face {
        let corners: [SIMD3<Float>]
        let normal: SIMD3<Float>

        /// Half way between opposite corners, from the eye.
        private var centre: SIMD3<Float> { (corners[0] + corners[2]) / 2 }
        var isNear: Bool { simd_dot(normal, centre) < 0 }
        /// The cosine between the normal and the line from the eye.
        private var cosine: Float { abs(simd_dot(normal, centre)) / simd_length(centre) }

        /// The glass's colour: `base` rising to white toward the edge, Schlick's (1 - cos)^5.
        func glass(_ base: SIMD3<Float>) -> SIMD4<Float> {
            SIMD4(simd_min(base + 4_000 * pow(1 - cosine, 5), SIMD3(repeating: 255)), 128)
        }

        /// The light a cube's far face adds inside the glass.
        func light(_ colour: SIMD3<Float>) -> SIMD4<Float> { SIMD4(colour * pow(1 - cosine, 2), 128) }
    }

    private struct Rod {
        let faces: [Face]
        let colours: [SIMD3<Float>]
    }

    private let gl: PS2Renderer
    private let room: PS2Room
    /// The untinted room the glass looks through, and the scratch buffer.
    private let copy, scratch: PS2Renderer.Target
    private let wall, bump, inverse, flow, sheen: PS2Renderer.Image?

    /// The frame last drawn, and what eases from one to the next: the hour rod's direction and the
    /// wheel's turn about it (radians), and how blue each cube is.
    private var drawnAt = -Float.infinity
    private var hourAngle: Float = 0, turn: Float = 0
    private var blue = [Float](repeating: 0, count: 5)

    /// The finished picture.
    var frame: PS2Renderer.Target { room.frame }

    init?(_ gl: PS2Renderer, _ bios: PS2Bios) {
        guard let room = PS2Room(gl),
              let copy = gl.target(width: room.frame.texture.width, height: room.frame.texture.height),
              let scratch = gl.target(width: room.frame.texture.width, height: room.frame.texture.height) else { return nil }
        (self.gl, self.room, self.copy, self.scratch) = (gl, room, copy, scratch)
        func image(_ name: String) -> PS2Renderer.Image? { gl.image(bios.texture(name), repeats: true) }
        (wall, bump, inverse) = (image("TEXCKABE"), image("TEXCBUMP"), image("TEXCBINV"))
        (flow, sheen) = (image("TEXCFLOW"), image("TEXCREFA"))
    }

    /// The frame Reduce Motion holds.
    private static let stillFrame: Float = 900

    /// How far the list's words have come up, `entered` fields after System Configuration opened.
    static func textShown(_ entered: Float) -> Float { min(max((entered - 80) / 10, 0), 1) }

    /// Draws the room into `frame` at `f`, the BIOS fields since PS2 Mode began, its clock showing `date`.
    ///
    /// `entered` is the fields since System Configuration opened, counted down from 89 on the way out: the
    /// menu's darkened tunnel brightens over 0-40, its veil clears over 0-80 and the cubes grow over 40-80.
    /// Below 0 the menu is back: no rods, and its tunnel fades to black by -30.
    ///
    /// `focus` is the item of the list's `count` the cursor is on; a list longer than the five cubes
    /// lights them in turn. `orbs` draws the menu's orbs into the frame, then into the copy.
    func draw(_ f: Float, isStill: Bool, entered: Float, focus: Int, count: Int, date: Date, orbs: (_ intoCopy: Bool) -> Void) {
        let time = Calendar.current.dateComponents([.hour, .minute, .second, .nanosecond], from: date)
        // Held still, the clock moves once a minute.
        let second = isStill ? 0 : Float(time.second ?? 0) + Float(time.nanosecond ?? 0) / 1e9
        let hour = (time.hour ?? 0) % 12, minutes = (Float(time.minute ?? 0) + second / 60) / 60
        ease(to: f, hour: hour, second: second, lit: max(focus, 0) % 5)
        let f = isStill ? Self.stillFrame : f

        gl.bind(frame.texture, clear: true, alpha: 0)
        let dark = min(max(-entered / 30, 0), 1)
        if dark < 1 { tunnel(f, lift: min(-40 * (1 - max(entered, 0) / 40), 0) - 60 * dark * dark * (3 - 2 * dark)) }
        // The untinted tunnel kept for the glass to look through; the frame itself tinted violet.
        for target in [copy, scratch] {
            gl.bind(target.texture)
            gl.fill(SIMD4(repeating: 128))
            gl.flush(frame.image, .opaque, solid: true)
        }
        gl.bind(frame.texture)
        gl.fill([55, 40, 60, 128])
        gl.flush(copy.image, .opaque, whole: true)
        if entered >= 0 {
            glow(rods(f, hour: hour, minutes: minutes, orbs: orbs), f)
        } else {
            draw(orbs)
        }
        gl.bind(frame.texture)
        if entered < 80 { room.veil(128 * min(1 - entered / 80, 1)) }
        room.soften()
        let size = min(max((entered - 40) / (isStill ? 1 : 40), 0), 1)
        if size > 0 { cubes(f, min(count, 5), size) }
    }

    /// The hands ease toward the time a tenth of the way a frame, as the BIOS's do: a degree behind as
    /// they run, and a quick swing when the time jumps. The cube's blue follows the cursor.
    private func ease(to f: Float, hour: Int, second: Float, lit: Int) {
        let fields = f - drawnAt
        drawnAt = f
        let isFresh = !(0...600).contains(fields)
        let step = isFresh ? 1 : 1 - pow(0.9, fields), blueStep = isFresh ? 1 : min(fields / (0.08 * PS2Scene.fields), 1)
        func eased(_ from: Float, _ to: Float) -> Float {
            from + (to - from).remainder(dividingBy: 2 * .pi) * step
        }
        hourAngle = eased(hourAngle, Float(hour) * .pi / 6)
        turn = eased(turn, -second * .pi / 30)
        for slot in blue.indices { blue[slot] += ((slot == lit ? 1 : 0) - blue[slot]) * blueStep }
    }

    private func draw(_ orbs: (_ intoCopy: Bool) -> Void) {
        gl.bind(frame.texture)
        orbs(false)
        gl.bind(copy.texture)
        orbs(true)
    }

    // MARK: The tunnel

    /// The rings' brightness and their cyan, near to far, as the console shades them. Its own run from
    /// the fourth; three nearer ones carry the walls out to the edges of a wider screen.
    private static let rings: [(light: Float, cyan: Float)] = [
        (214, 22), (200, 20), (186, 18), (172, 16), (157, 14), (143, 12), (129, 10), (121, 10), (114, 9), (100, 6),
        (93, 5), (85.03, 5), (78, 4), (78, 4), (71, 3), (64, 2), (64, 2), (57, 1), (57, 1),
        (50, 0), (50, 0), (50, 0), (50, 0), (50, 0), (50, 0), (50, 0), (50, 0), (50, 0), (50, 0),
    ]

    /// The tunnel's walls, `lift` added to their colours, closed by a point two rings past the last.
    private func tunnel(_ f: Float, lift: Float) {
        let down = SIMD3<Float>(-0.00012, 0.99952, -0.0309), right = SIMD3<Float>(0.9895, 0.00459, 0.14448)
        let scroll = 188.2 + 0.07683 * (f - 1_000)
        func corner(_ index: Int, _ j: Int) {
            let ring = index - 9, isEnd = index == Self.rings.count, angle = Float(j) * .pi / 8
            let radius = isEnd ? 0 : 6_000 + 300 * cos(2 * .pi * (Float(ring) + 0.019532 * (f - 900)) / 12.8 + 2.5906)
            let p = SIMD3<Float>(-1817.463, 381.322, 12465.931) + SIMD3(-180.7, 38.15, 1236.3) * Float(isEnd ? ring + 1 : ring)
                + radius * (cos(angle) * down + sin(angle) * right)
            let shade = isEnd ? (40, 0) : Self.rings[index]
            let light = isEnd ? 40 : (shade.0 + 10 * cos(angle)).rounded(.down)
            let red = max(0, light + lift), other = max(0, light + shade.1 + lift)
            gl.vertex(PS2Scene.project(p), [24 * Float(j), scroll + 12 * Float(ring)] / 64, [red, other, other, 64], depth: p.z)
        }
        for k in Self.rings.indices {
            for j in 0..<16 {
                corner(k, j); corner(k, j + 1); corner(k + 1, j)
                corner(k, j + 1); corner(k + 1, j); corner(k + 1, j + 1)
            }
        }
        gl.flush(wall, .opaque, whole: true)
    }

    // MARK: The glass

    private static let spread: [SIMD2<Float>] = [[0, 0], [1, 0], [1, 1], [0, 1]]

    /// A face as two triangles; `uv` gives each corner's place in the texture from its number and its
    /// place in the frame.
    private func draw(_ face: Face, _ c: SIMD4<Float>, uv: (Int, SIMD2<Float>) -> SIMD2<Float> = { _, _ in .zero }) {
        for k in [0, 1, 3, 1, 2, 3] {
            let p = PS2Scene.project(face.corners[k])
            gl.vertex(p, uv(k, p), c)
        }
    }

    /// TEXCBUMP (or `image`) spread across each face, moved by `shift` texels.
    private func emboss(_ faces: [Face], _ image: PS2Renderer.Image?, _ blend: PS2Renderer.Blend, shift: Float, level: Float = 8) {
        for face in faces { draw(face, [level, level, level, 128]) { k, _ in Self.spread[k] + shift / 64 } }
        gl.flush(image, blend)
    }

    // MARK: The clock's rods

    private static let hub = SIMD3<Float>(-10.44, -0.012, 102.985)

    /// The rods, face-on along the tunnel's axis with 12 up, the hour's the axle the wheel turns on. Each
    /// is drawn back to front, the orbs between those behind the hub and those before it. Returns
    /// each drawn rod's near faces for the glow.
    private func rods(_ f: Float, hour: Int, minutes: Float, orbs: (_ intoCopy: Bool) -> Void) -> [[Face]] {
        let up = SIMD3<Float>(-0.00441, -0.99954, 0.0302), right = SIMD3<Float>(0.98952, 0.00001, 0.14463)
        let about = simd_quatf(angle: turn, axis: simd_normalize(cos(hourAngle) * up + sin(hourAngle) * right))
        let wheel = simd_float3x3(about.act(up), about.act(right), about.act([-0.14456, 0.03052, 0.98904]))
        let roll = (40.184 + 0.40148 * (f - 900)) * .pi / 180
        // The minutes still to come are light blue, those gone half way to the other rods' colour.
        let regular = Self.ambient(f), ahead = SIMD3<Float>(166, 216, 254), split = 46 - 26 * minutes
        let order = (0..<12).map { k in
            (k: k, z: (wheel * SIMD3(cos(Float(k) * .pi / 6), sin(Float(k) * .pi / 6), 0)).z)
        }.sorted { ($1.z, $0.k) < ($0.z, $1.k) }
        var near: [[Face]] = [], orbsDrawn = false
        for (k, z) in order {
            if !orbsDrawn, z < 0 {
                draw(orbs)
                orbsDrawn = true
            }
            let rod: Rod
            if k == hour {
                let inner = Self.prism(k, 20, split, roll, wheel, bevel: false), outer = Self.prism(k, split, 46, roll, wheel, bevel: true)
                rod = Rod(faces: inner + outer, colours: inner.map { _ in ahead } + outer.map { _ in (regular + ahead) / 2 })
            } else {
                let faces = Self.prism(k, 20, 46, roll, wheel, bevel: true)
                rod = Rod(faces: faces, colours: faces.map { _ in regular })
            }
            near.append(draw(rod))
        }
        if !orbsDrawn { draw(orbs) }
        return near
    }

    /// A hexagonal glass prism along spoke `k` from `from` to `to`, circumradius 2.6, rolled by `roll`;
    /// bevelled, its outer end narrows to a 2.34 hexagon over 0.4 of every 26 of its length.
    private static func prism(_ k: Int, _ from: Float, _ to: Float, _ roll: Float, _ wheel: simd_float3x3, bevel: Bool) -> [Face] {
        let angle = Float(k) * .pi / 6
        let spoke = wheel * SIMD3(cos(angle), sin(angle), 0), side = wheel * SIMD3(-sin(angle), cos(angle), 0)
        func ring(_ along: Float, _ radius: Float) -> [SIMD3<Float>] {
            (0...6).map { j in
                let a = roll + Float(j) * .pi / 3
                return hub + spoke * along + radius * (cos(a) * side + sin(a) * wheel.columns.2)
            }
        }
        func face(_ a: SIMD3<Float>, _ b: SIMD3<Float>, _ c: SIMD3<Float>, _ d: SIMD3<Float>) -> Face {
            let normal = simd_cross(d - a, b - a)
            return Face(corners: [a, b, c, d], normal: normal / max(simd_length(normal), 1e-9))
        }
        let start = ring(from, 2.6), end = ring(to, 2.6), tip = bevel ? ring(to + 0.4 * (to - from) / 26, 2.34) : end
        var faces: [Face] = []
        for j in 0..<6 {
            faces.append(face(start[j], end[j], end[j + 1], start[j + 1]))
            if bevel { faces.append(face(end[j], tip[j], tip[j + 1], end[j + 1])) }
        }
        for j in [0, 3] {
            faces.append(face(tip[j + 3], tip[j + 2], tip[j + 1], tip[j]))
            faces.append(face(start[j], start[j + 1], start[j + 2], start[j + 3]))
        }
        return faces
    }

    /// The regular rods' colour, which goes round every 1320 frames, a step of `cycle` every 30.
    private static func ambient(_ f: Float) -> SIMD3<Float> {
        let rest = (f - 780).truncatingRemainder(dividingBy: 1_320), p = (rest < 0 ? rest + 1_320 : rest) / 30
        let i = Int(p) % cycle.count
        return simd_mix(cycle[i], cycle[(i + 1) % cycle.count], SIMD3(repeating: p - p.rounded(.down)))
    }

    private static let cycle: [SIMD3<Float>] = [
        [68, 47, 102], [66, 49, 100], [62, 53, 96], [59, 56, 96], [56, 59, 96], [52, 63, 96], [49, 66, 96], [46, 69, 96],
        [45, 72, 97], [48, 73, 100], [51, 73, 103], [51, 73, 107], [51, 73, 110], [51, 74, 112], [51, 78, 113], [51, 81, 113],
        [51, 84, 113], [51, 88, 113], [51, 91, 113], [51, 94, 113], [51, 98, 113], [51, 101, 113], [51, 104, 113], [51, 108, 113],
        [51, 111, 113], [49, 109, 111], [45, 105, 107], [45, 102, 104], [45, 99, 102], [45, 95, 102], [45, 92, 102], [45, 89, 102],
        [45, 85, 102], [47, 83, 102], [50, 80, 102], [54, 76, 102], [57, 73, 102], [60, 70, 102], [64, 66, 102], [67, 63, 102],
        [68, 60, 102], [68, 56, 102], [68, 53, 102], [68, 50, 102],
    ]

    /// A rod's passes: its far faces bent through the copy and embossed in the scratch, then its near
    /// faces through that, onto the frame and, twice as bright, into the copy. Returns the near faces.
    private func draw(_ rod: Rod) -> [Face] {
        func refracted(_ face: Face, _ c: SIMD4<Float>) {
            draw(face, c) { [gl] k, p in
                gl.targetUV(p - SIMD2(1_150 * face.normal.x, 1_040 * face.normal.y) / face.corners[k].z)
            }
        }
        let far = rod.faces.filter { !$0.isNear }, near = rod.faces.filter(\.isNear)
        gl.bind(scratch.texture)
        for (face, colour) in zip(rod.faces, rod.colours) where !face.isNear { refracted(face, face.glass(colour)) }
        gl.flush(copy.image, .opaque)
        emboss(far, bump, .subtract, shift: 0)
        emboss(far, bump, .add, shift: -0.512)
        gl.bind(frame.texture)
        for (face, colour) in zip(rod.faces, rod.colours) where face.isNear { refracted(face, face.glass(colour)) }
        gl.flush(scratch.image, .opaque)
        gl.bind(copy.texture)
        for face in near { refracted(face, [255, 255, 255, 128]) }
        gl.flush(scratch.image, .opaque)
        return near
    }

    /// The rods' glow, twice: each rod's outline filled from TEXCFLOW less TEXCBINV (then TEXCBUMP) in
    /// a cleared scratch, which is then added to the frame at alpha 30.
    private func glow(_ rods: [[Face]], _ f: Float) {
        for (image, shift) in [(inverse, Float(0)), (bump, -0.512)] {
            gl.bind(scratch.texture, clear: true)
            for (n, faces) in rods.enumerated() {
                let at = SIMD2(43.7 + 5.3 * Float(n) + 0.3 * f, 9.8) / 64
                for face in faces { draw(face, [60, 60, 60, 128]) { _, _ in at } }
                gl.flush(flow, .opaque)
                emboss(faces, image, .subtract, shift: shift, level: 40)
            }
            gl.bind(frame.texture)
            gl.fill([128, 128, 128, 30])
            gl.flush(scratch.image, .add)
        }
    }

    // MARK: The cubes

    /// The cubes' places at depth 100, half an edge, and each face's corners (bit 2 = x, bit 1 = y,
    /// bit 0 = z), faces -x, +x, -y, +y, -z, +z.
    private static let places: [SIMD3<Float>] = [
        [-24.203, -24.201, 100], [-47.345, -11.583, 100], [-22.64, -0.55, 100], [-45.77, 12.6, 100], [-23.675, 24.156, 100],
    ]
    private static let half: Float = 5.557
    private static let sides = [[0, 1, 3, 2], [4, 6, 7, 5], [0, 4, 5, 1], [2, 3, 7, 6], [0, 2, 6, 4], [1, 5, 7, 3]]

    /// A cube's faces, turned by Rx(a) Ry(a) Rz(a) with a = (30 (f - 425) + 7000 slot) / 65536 of a turn.
    private static func cube(_ slot: Int, _ f: Float, _ size: Float) -> [Face] {
        let a = (30 * (f - 425) + 7_000 * Float(slot)) / 65_536 * 2 * .pi, c = cos(a), s = sin(a)
        let turned = simd_float3x3([c * c, s * s * c + c * s, -c * s * c + s * s],
                                   [-c * s, -s * s * s + c * c, c * s * s + s * c], [s, -s * c, c * c])
        return sides.enumerated().map { index, side in
            Face(corners: side.map { bits in
                places[slot] + turned * (SIMD3(bits & 4 != 0 ? 1 : -1, bits & 2 != 0 ? 1 : -1, bits & 1 != 0 ? 1 : -1) * half * size)
            }, normal: turned[index / 2] * (index & 1 == 0 ? -1 : 1))
        }
    }

    /// The glass cubes: each worked out in the copy, then all laid onto the frame with their sheen.
    private func cubes(_ f: Float, _ count: Int, _ size: Float) {
        var near: [Face] = []
        for slot in 0..<max(count, 0) {
            let faces = Self.cube(slot, f, size)
            draw(cube: faces, 100 + SIMD3(-100, 50, 100) * blue[slot])
            near += faces.filter(\.isNear)
        }
        // TEXCREFA over the near faces where they mirror it, then alpha alone over them: what the copy is laid on by.
        gl.bind(scratch.texture, clear: true, alpha: 0)
        for face in near {
            draw(face, [120, 120, 120, 128]) { k, _ in
                let mirrored = simd_reflect(simd_normalize(face.corners[k]), face.normal)
                return SIMD2(0.5, 0.25) * (1 + SIMD2(mirrored.x, mirrored.y))
            }
        }
        gl.flush(sheen, .opaque)
        for face in near { draw(face, [0, 0, 0, 128]) }
        gl.flush(nil, .add)
        gl.bind(copy.texture)
        gl.fill(SIMD4(repeating: 128))
        gl.flush(scratch.image, .add)
        gl.bind(frame.texture)
        gl.fill(SIMD4(repeating: 128))
        gl.flush(copy.image, .alpha)
    }

    /// One cube: the far faces in the scratch, bent through the frame and embossed; their light in the
    /// copy, whose left half is added to the scratch; the near faces through that, in the copy.
    private func draw(cube faces: [Face], _ colour: SIMD3<Float>) {
        func refracted(_ face: Face) {
            draw(face, face.glass(colour)) { [gl] _, p in
                gl.targetUV(p - SIMD2(22.5 * face.normal.x - 6.1, 22.4 * face.normal.y))
            }
        }
        let far = faces.filter { !$0.isNear }, near = faces.filter(\.isNear)
        gl.bind(scratch.texture)
        far.forEach(refracted)
        gl.flush(frame.image, .opaque, solid: true)
        emboss(far, bump, .subtract, shift: 0.64)
        emboss(far, bump, .add, shift: 0)
        gl.bind(copy.texture)
        for face in far { draw(face, face.light(colour)) }
        gl.flush(nil, .opaque)
        gl.bind(scratch.texture)
        gl.sprite([gl.left, gl.top], [320, gl.top + gl.height], uv: .zero, [gl.targetUV([320, 0]).x, 1], SIMD4(repeating: 128))
        gl.flush(copy.image, .add)
        gl.bind(copy.texture)
        near.forEach(refracted)
        gl.flush(scratch.image, .opaque)
        emboss(near, bump, .add, shift: 0.64)
        emboss(near, bump, .subtract, shift: 0)
    }
}
#endif
