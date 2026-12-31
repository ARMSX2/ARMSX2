// PS2IconRenderer.swift — save icons in 3D, as the PS2's Browser shows them
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import simd
import UIKit

/// Draws save icons and the BIOS's own (its discs, its "?") in their icon.sys lights, morphing and
/// turning while chosen, against the depth buffer of what is bound. The icons' places in the frame are
/// worked out off the main thread, so one shows a moment after it is first asked for.
@MainActor
final class PS2IconRenderer {
    /// A cell's height to its width.
    nonisolated static let cellHeight: Float = 400 / 288
    private static let kept = 64

    private final class Shown {
        let texture: PS2Renderer.Image?
        var model: PS2IconModel?
        /// Seconds it has turned, the caller's time it was drawn last, and which draw that was.
        var clock: Float = 0, seen: Float = 0, used = 0
        var corners: [PS2IconModel.Corner] = [], cornersAt: Float = -1

        init(_ texture: PS2Renderer.Image?) { self.texture = texture }
    }

    private let gl: PS2Renderer
    private var icons: [String: Shown] = [:]
    private var draws = 0

    init(_ gl: PS2Renderer) { self.gl = gl }

    /// An icon in a cell about `centre`, `size` frame pixels wide and `cellHeight` times that tall. It
    /// stands near the cell's bottom edge.
    /// `time` is any clock in seconds that runs on while the icon is drawn: it moves by it while
    /// `turns`, and holds where it is otherwise. One that `lies` is seen as the Browser sees its cards
    /// and discs, from further above, in perspective and in the middle of its cell.
    func draw(_ icon: PS2Icon, key: String, sys: PS2IconSys?, at centre: SIMD2<Float>, size: Float,
              time: Float, turns: Bool, alpha: Float, lies: Bool = false) {
        let shown = shown(icon, key, sys, lies)
        // A clock begun again, or a while out of sight, is no turning.
        if turns, !UIAccessibility.isReduceMotionEnabled { shown.clock += min(max(time - shown.seen, 0), 0.1) }
        shown.seen = time
        guard let model = shown.model, alpha > 0 else { return }
        if shown.cornersAt != shown.clock {
            shown.corners = model.corners(after: shown.clock)
            shown.cornersAt = shown.clock
        }
        // What was drawn before lies behind: the depth starts empty again in this cell.
        let half = SIMD2(size, size * Self.cellHeight) / 2, none = SIMD4<Float>(0, 0, 0, 128)
        for (x, y) in [(-1, -1), (1, -1), (-1, 1), (1, -1), (-1, 1), (1, 1)] as [(Float, Float)] {
            gl.vertex(centre + half * [x, y], .zero, none, z: 0)
        }
        gl.flush(nil, .add, depth: .always)
        if alpha < 1 {
            // Only its nearest faces show through: their depth first, then they alone a hair nearer.
            for corner in shown.corners { gl.vertex(centre + corner.p * size, .zero, none, z: corner.z) }
            gl.flush(nil, .add, depth: .nearer)
        }
        // Untextured, the GS's colours run to 255.
        let full: Float = shown.texture == nil ? 255 : 128
        for corner in shown.corners {
            gl.vertex(centre + corner.p * size, corner.uv, SIMD4(corner.light * full, 128 * min(alpha, 1)),
                      z: alpha < 1 ? corner.z + 0.0005 : corner.z)
        }
        gl.flush(shown.texture, alpha < 1 ? .alpha : .opaque, depth: .nearer)
    }

    private func shown(_ icon: PS2Icon, _ key: String, _ sys: PS2IconSys?, _ lies: Bool) -> Shown {
        draws += 1
        if let shown = icons[key] {
            shown.used = draws
            return shown
        }
        if icons.count >= Self.kept, let oldest = icons.min(by: { $0.value.used < $1.value.used }) { icons[oldest.key] = nil }
        let shown = Shown(gl.image(icon.texture, repeats: true))
        shown.used = draws
        icons[key] = shown
        Task {
            shown.model = await Task.detached(priority: .userInitiated) { PS2IconModel(icon, sys, lies: lies) }.value
        }
        return shown
    }
}

/// An icon's geometry: where it stands in its cell, the pose it rests in, and its corners at a moment.
///
/// Icon space is x right, y down, z into the screen, the eye on the -z side and looking down on it. It
/// turns about its own upright axis and is framed by the most room it takes over a full turn and all
/// its shapes, so it never changes size. The lights' directions point the way the light goes.
private struct PS2IconModel: Sendable {
    /// One corner: in cell widths from the cell's middle, its depth (0...1, nearer is greater), and the
    /// light on it (1 = full).
    struct Corner {
        var p: SIMD2<Float>, z: Float, uv: SIMD2<Float>, light: SIMD3<Float>
    }

    /// Half a turn every three seconds.
    private static let turn: Float = .pi / 3
    /// A save's own ambient light is often so dim that its unlit sides would not show.
    private static let leastAmbient = SIMD3<Float>(repeating: 0.45)

    private let icon: PS2Icon
    private let ambient: SIMD3<Float>
    /// Toward each light, and its colour.
    private let lights: [(way: SIMD3<Float>, colour: SIMD3<Float>)]
    /// Without an icon.sys, one soft light from the eye.
    private let litByEye: Bool
    private let pitch: Float
    /// The eye's distance in its own units; none draws it without perspective.
    private let eye: Float?
    /// The middle of its footprint (x, z), cell widths to its unit, the height that lands at `row`, and
    /// how far any point gets from the axis.
    private let axis: SIMD2<Float>, scale, height, row, reach: Float
    private var yaw: Float = 0, moment: Float = 0

    private var isAnimated: Bool { icon.shapes.count > 1 && !icon.frames.isEmpty && icon.frameLength > 1 }
    private var length: Float { Float(max(icon.frameLength, 1)) }

    init(_ icon: PS2Icon, _ sys: PS2IconSys?, lies: Bool) {
        self.icon = icon
        (pitch, eye) = lies ? (0.8004, 20.4) : (0.3, nil)
        ambient = simd_max(sys?.ambient ?? [0.55, 0.55, 0.55], Self.leastAmbient)
        lights = sys.map { sys in
            zip(sys.lightDirections, sys.lightColours).compactMap { way, colour in
                simd_length(way) > 1e-6 ? (-simd_normalize(way), colour) : nil
            }
        } ?? []
        litByEye = sys == nil

        let points = icon.shapes.joined()
        let low = points.reduce(SIMD3(repeating: .infinity), simd_min), high = points.reduce(SIMD3(repeating: -.infinity), simd_max)
        axis = [(low.x + high.x) / 2, (low.z + high.z) / 2]
        var radius: Float = 1e-3, top = Float.infinity, bottom = -Float.infinity
        for point in points {
            // A point swings from in front of the axis to behind it, which from above is up and down.
            let out = simd_length(SIMD2(point.x, point.z) - axis), swing = out * sin(pitch), y = point.y * cos(pitch)
            radius = max(radius, out)
            (top, bottom) = (min(top, y - swing), max(bottom, y + swing))
        }
        let fill: Float = lies ? 0.9 : 0.82, cell = PS2IconRenderer.cellHeight
        scale = min(fill / (2 * radius), cell * fill / max(bottom - top, 1e-3))
        (height, row) = lies ? ((top + bottom) / 2, 0) : (bottom, cell * (0.5 - 0.03))
        reach = radius + max(abs(low.y), abs(high.y)) + 1e-3
        if !lies { (yaw, moment) = rest() }
    }

    /// The corners after `seconds` of turning, at the console's 60 frames a second.
    func corners(after seconds: Float) -> [Corner] {
        let moment = isAnimated ? (moment + seconds * 60 * icon.speed).truncatingRemainder(dividingBy: length) : moment
        return corners(yaw: yaw + seconds * Self.turn, moment: moment)
    }

    private func corners(yaw: Float, moment: Float) -> [Corner] {
        let points = blend(moment)
        let (c, s, cp, sp) = (cos(yaw), sin(yaw), cos(pitch), sin(pitch))
        func turned(_ v: SIMD3<Float>) -> SIMD3<Float> { [v.x * c + v.z * s, v.y, v.z * c - v.x * s] }
        var out: [Corner] = []
        out.reserveCapacity(points.count)
        func corner(_ i: Int) -> Corner {
            let p = turned(points[i] - SIMD3(axis.x, 0, axis.y))
            // Further back is higher up.
            let near = -(p.y * sp + p.z * cp)
            let grown = eye.map { $0 / max($0 - near, 0.001) } ?? 1
            return Corner(p: SIMD2(p.x, p.y * cp - p.z * sp - height) * scale * grown + SIMD2(0, row),
                          z: min(max(0.5 + near / (2 * reach), 0.001), 0.999), uv: icon.uvs[i], light: .zero)
        }
        for i in stride(from: 0, to: points.count - 2, by: 3) {
            var three = [corner(i), corner(i + 1), corner(i + 2)]
            let (a, b, d) = (three[0].p, three[1].p, three[2].p)
            // Clockwise on the screen is a back face, which the console does not draw.
            guard (b.y - d.y) * (a.x - d.x) + (d.x - b.x) * (a.y - d.y) < 0 else { continue }
            for k in 0..<3 {
                let normal = turned(icon.normals[i + k]), length = simd_length(normal)
                let n = normal / (length > 1e-6 ? length : 1)
                var light = ambient
                for l in lights { light += l.colour * max(simd_dot(n, l.way), 0) }
                if litByEye { light += max(-n.z, 0) * 0.5 }
                three[k].light = light * icon.colours[i + k]
            }
            out += three
        }
        return out
    }

    /// The shapes mixed by their weights at `moment`; one that says nothing usable holds its first.
    private func blend(_ moment: Float) -> [SIMD3<Float>] {
        guard icon.shapes.count > 1, !icon.frames.isEmpty else { return icon.shapes[0] }
        var weights = [Float](repeating: 0, count: icon.shapes.count)
        for frame in icon.frames where weights.indices.contains(frame.shape) { weights[frame.shape] += Self.weight(frame, moment) }
        let total = weights.reduce(0, +)
        guard total.isFinite, total > 1e-6 else { return icon.shapes[0] }
        var out = [SIMD3<Float>](repeating: .zero, count: icon.shapes[0].count)
        for (shape, weight) in zip(icon.shapes, weights) where weight != 0 {
            for i in out.indices { out[i] += shape[i] * (weight / total) }
        }
        return out
    }

    private static func weight(_ frame: PS2Icon.Frame, _ moment: Float) -> Float {
        guard let first = frame.keys.first, let last = frame.keys.last else { return 0 }
        guard moment > first.time else { return first.weight }
        guard let next = frame.keys.firstIndex(where: { moment <= $0.time }) else { return last.weight }
        let a = frame.keys[next - 1], b = frame.keys[next]
        return a.weight + (b.weight - a.weight) * (b.time > a.time ? (moment - a.time) / (b.time - a.time) : 1)
    }

    // MARK: The pose it rests in

    /// The front, a little turned, at the animation's first moment; only when that shows under 60% of
    /// what the best view does, another moment, and then another side (an emblem edge-on is a sliver).
    private func rest() -> (yaw: Float, moment: Float) {
        let first = min(Float(icon.playOffset), length)
        let moments = isAnimated ? [first, length * 0.25, length * 0.5, length * 0.75] : [first]
        let yaws: [Float] = [-0.35, 0.35, 1.22, 1.92, 2.79, 3.49, 4.36, 5.06]
        let views = yaws.enumerated().flatMap { index, yaw in
            moments.map { moment in
                let (area, light) = seen(corners(yaw: yaw, moment: moment))
                return (yaw: yaw, moment: moment, isFront: index < 2, area: area, worth: area * (0.7 + 0.3 * light))
            }
        }
        let most = (views.map(\.area).max() ?? 0) * 0.6
        func best(_ these: [(yaw: Float, moment: Float, isFront: Bool, area: Float, worth: Float)])
            -> (yaw: Float, moment: Float, isFront: Bool, area: Float, worth: Float)? {
            // The first of equals, as they are listed best first.
            these.reduce(nil) { best, next in best.map { next.worth > $0.worth ? next : $0 } ?? next }
        }
        let front = views.filter(\.isFront)
        let pick = [best(front.filter { $0.moment == first }), best(front)].compactMap { $0 }.first { $0.area >= most } ?? best(views)
        return pick.map { ($0.yaw, $0.moment) } ?? (0, first)
    }

    /// How many pixels it covers in a cell 36 across, and how bright they are (0...1).
    private func seen(_ corners: [Corner]) -> (area: Float, light: Float) {
        let w = 36, h = 50, size = SIMD2(Float(w), Float(h))
        var depth = [Float](repeating: 0, count: w * h), luma = depth
        for i in stride(from: 0, to: corners.count - 2, by: 3) {
            let (a, b, c) = (corners[i], corners[i + 1], corners[i + 2])
            let (pa, pb, pc) = (a.p * size.x + size / 2, b.p * size.x + size / 2, c.p * size.x + size / 2)
            let twice = (pb.y - pc.y) * (pa.x - pc.x) + (pc.x - pb.x) * (pa.y - pc.y)
            let low = simd_clamp(simd_min(pa, simd_min(pb, pc)), .zero, size), high = simd_clamp(simd_max(pa, simd_max(pb, pc)), .zero, size)
            guard twice.isFinite, twice != 0 else { continue }
            for y in Int(low.y)..<max(min(Int(high.y) + 1, h), Int(low.y)) {
                for x in Int(low.x)..<max(min(Int(high.x) + 1, w), Int(low.x)) {
                    let d = SIMD2(Float(x), Float(y)) + 0.5 - pc
                    let wa = ((pb.y - pc.y) * d.x + (pc.x - pb.x) * d.y) / twice
                    let wb = ((pc.y - pa.y) * d.x + (pa.x - pc.x) * d.y) / twice
                    let wc = 1 - wa - wb, z = wa * a.z + wb * b.z + wc * c.z
                    guard wa >= 0, wb >= 0, wc >= 0, z > depth[y * w + x] else { continue }
                    depth[y * w + x] = z
                    let light = (a.light * wa + b.light * wb + c.light * wc) * texel(a.uv * wa + b.uv * wb + c.uv * wc)
                    luma[y * w + x] = simd_dot(simd_clamp(light, .zero, .one), [0.299, 0.587, 0.114])
                }
            }
        }
        let area = Float(depth.count { $0 > 0 })
        return (area, area > 0 ? luma.reduce(0, +) / area : 0)
    }

    private func texel(_ uv: SIMD2<Float>) -> SIMD3<Float> {
        guard let texture = icon.texture else { return .one }
        let o = ((Int(uv.y * 128) & 127) * 128 + (Int(uv.x * 128) & 127)) * 4
        return SIMD3(Float(texture.rgba[o]), Float(texture.rgba[o + 1]), Float(texture.rgba[o + 2])) / 255
    }
}
#endif
