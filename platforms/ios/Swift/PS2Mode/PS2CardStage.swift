// PS2CardStage.swift — the Browser's room, its orb and its memory cards
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import simd
import UIKit

/// The Browser's room as the BIOS draws it, the orb on its chosen item, and its memory cards: the
/// BIOS's own model of one (ICOBPS2M) in 3D under the menu's camera. Flown into, the chosen card turns
/// over and grows as it comes past the eye while the camera closes in and the others slide off; back
/// out, the room shows alone a moment and then the same happens backwards.
///
/// The motion is the BIOS's own, frame by frame, measured from its draws. The light stays with the
/// card, as the BIOS's does.
///
/// Over what is bound with a depth buffer: `room`, `cards`, `haze` and `bars`, then the page's own text
/// and icons, `orb`, and `dark` last.
@MainActor
final class PS2CardStage {
    /// The Browser up from black, and down to it on the way out to the main menu.
    static let enterFrames: Float = 89, leaveFrames: Float = 98
    /// Into a card, from the press until its saves come up; and back, the room alone and then the flight.
    static let openFrames: Float = 22, closeFrames = backWait + backFly
    static let backWait: Float = 28, backFly: Float = 23

    /// What the room is lit in: white, unless the player chose a colour.
    var light = SIMD3<Float>.one

    private let gl: PS2Renderer
    private let icon: PS2Icon?
    private let texture, glow, heart: PS2Renderer.Image?
    /// Each corner's colour with the light on it.
    private let lit: [SIMD4<Float>]

    init(_ gl: PS2Renderer, _ bios: PS2Bios) {
        self.gl = gl
        icon = bios.resource("ICOIMAGE", "ICOBPS2M").flatMap { PS2Icon($0) }
        glow = gl.image(bios.texture("TEXBNAV2"))
        heart = gl.image(bios.texture("TEXBNAV1"))
        texture = gl.image(icon?.gsTexture)
        // The resting card's turn: its transform with the camera's halved depth undone, over its scale.
        let rest = Self.pose(Self.chosen, 0, mirrored: false)
        let way = SIMD3<Float>(-0.592, 0.391, -0.705)
        lit = icon.map { icon in
            zip(icon.normals, icon.colours).map { normal, colour in
                let n = (rest * SIMD4(normal, 0)) * [1, 1, 2] / 8, length = simd_length(n)
                let k = max(simd_dot(n / (length > 1e-6 ? length : 1), way), 0)
                return SIMD4((SIMD3(54, 54.7, 52.7) + SIMD3(30.6, 29.2, 42.1) * k) * colour, 128)
            }
        } ?? []
    }

    // MARK: The room

    func room() { room(lift: 0, fix: nil) }

    /// One quad, (172, 172, 172) at the top left to (42, 42, 32) at the bottom right, `lift` levels up;
    /// past the console's frame its shading runs on. `fix` (0...128) moves what is there toward it instead.
    private func room(lift: Float, fix: Float?) {
        func corner(_ p: SIMD2<Float>) {
            func shade(_ left: Float, _ right: Float) -> Float {
                min(max((left + (right - left) * p.x / 640).rounded(.towardZero), 0), 251)
            }
            func row(_ c: SIMD3<Float>) -> SIMD3<Float> { simd_clamp((c + lift) * light, .zero, SIMD3(repeating: 255)) }
            let upper = row([shade(172, 82), shade(172, 82), shade(172, 72)])
            let lower = row([shade(122, 42), shade(122, 42), shade(122, 32)])
            let colour = simd_clamp(upper + (lower - upper) * p.y / 448, .zero, SIMD3(repeating: 255))
            gl.vertex(p, .zero, SIMD4(colour, 128))
        }
        let from = SIMD2(gl.left, gl.top), to = from + SIMD2(gl.width, gl.height)
        corner(from); corner([to.x, from.y]); corner([from.x, to.y])
        corner([to.x, from.y]); corner([from.x, to.y]); corner(to)
        gl.flush(nil, fix == nil ? .opaque : .mixFixed, fix: fix?.rounded() ?? 128)
    }

    /// A page's own background over the room: a colour (0...255) for each corner of the view, upper left,
    /// upper right, lower left, lower right.
    func wash(_ corners: [SIMD3<Float>], _ alpha: Float) {
        guard alpha > 0 else { return }
        let from = SIMD2(gl.left, gl.top), to = from + SIMD2(gl.width, gl.height)
        let points = [from, SIMD2(to.x, from.y), SIMD2(from.x, to.y), to]
        for k in [0, 1, 2, 1, 2, 3] { gl.vertex(points[k], .zero, SIMD4(corners[k], 128 * alpha)) }
        gl.flush(nil, .alpha)
    }

    /// Black over everything drawn so far, as the Browser comes up and as it goes; both in frames.
    func dark(entered: Float, leaving: Float?) {
        let dark = max(1 - entered / Self.enterFrames, ((leaving ?? 0) - 8) / (Self.leaveFrames - 8))
        guard dark > 0 else { return }
        gl.fill([0, 0, 0, 128 * min(dark, 1)])
        gl.flush(nil, .alpha)
    }

    // MARK: The orb

    /// The glow across, every 6 frames after it arrives.
    private static let growth: [Float] = [2, 8, 24, 41, 56, 71, 84, 95, 105, 111]
    private var glide: (from: SIMD2<Float>, to: SIMD2<Float>, since: Float) = (.zero, .zero, 0)
    private var orbSeen = Float.infinity

    /// The frame Reduce Motion holds, with the open glow in the middle of its swing.
    private static let stillFrame: Float = 976

    /// Once open the glow breathes, a swing every 209 frames, which it grows into.
    private static func glowSize(_ frame: Float) -> Float {
        let step = max(frame / 6, 0), whole = Int(step)
        guard whole < growth.count - 1 else {
            return (137 + 23 * sin(0.03 * frame - 1)) * (1 - 0.25 * exp((54 - frame) / 45))
        }
        return growth[whole] + (growth[whole + 1] - growth[whole]) * (step - Float(whole))
    }

    /// The orb on the chosen item, `shown` frames after it came up: it opens from nothing and whitens
    /// from the menu's blue, and glides to another item in a quarter of a second. `leaving` for the main
    /// menu it slides off to the right, shrinks and turns blue again.
    func orb(at place: SIMD2<Float>, shown: Float, leaving: Float? = nil, alpha: Float = 1) {
        if shown < orbSeen { glide = (place, place, shown) }
        if place != glide.to { glide = (glided(shown), place, shown) }
        orbSeen = shown
        let isStill = UIAccessibility.isReduceMotionEnabled
        var at = isStill ? place : glided(shown)
        var size = Self.glowSize(isStill ? Self.stillFrame : shown)
        var white = min(max(shown / 30, 0), 1)
        if let leaving, !isStill {
            let s = max(leaving - 6, 0), go = 1 - (1 + s / 24) * exp(-s / 24)
            at += SIMD2(260, -18.7) * go
            size = 75 + (size - 75) * exp(-s / 36)
            white *= max(1 - s / 34, 0)
        }
        var colour = simd_mix(SIMD4<Float>(48, 98, 128, 60), SIMD4(118, 118, 118, 128), SIMD4(repeating: white))
        colour.w *= alpha
        glow(at: at, size: size, colour)
        gl.sprite(at - 2, at + 2, colour)
        gl.flush(heart, .add)
    }

    /// The orb's light alone, as the CD Player has it.
    func glow(at place: SIMD2<Float>, size: Float, _ colour: SIMD4<Float>) {
        gl.sprite(place - size / 2, place + size / 2, colour)
        gl.flush(glow, .add)
    }

    /// Where the glide has got to: 15 frames, setting off quickly and settling (a cubic Bezier curve by
    /// (0.4, 0) and (0.2, 1)).
    private func glided(_ frame: Float) -> SIMD2<Float> {
        let x = min(max((frame - glide.since) / 15, 0), 1)
        var low: Float = 0, high: Float = 1
        for _ in 0..<16 {
            let t = (low + high) / 2, left = 1 - t
            if 1.2 * t * left * left + 0.6 * t * t * left + t * t * t < x { low = t } else { high = t }
        }
        return simd_mix(glide.from, glide.to, SIMD2(repeating: high * high * (3 - 2 * high)))
    }

    // MARK: The cards

    /// How far into the flight in: 0 at rest to 22 past the eye, and down again on the way back.
    private static func progress(_ flight: (frames: Float, opening: Bool)?) -> Float {
        guard let flight else { return 0 }
        return flight.opening ? min(max(flight.frames, 0), openFrames)
            : openFrames * (1 - min(max((flight.frames - backWait) / backFly, 0), 1))
    }

    /// The cards, their centres at rest in frame pixels; `size` is 1 as the BIOS stands its two, less in
    /// a grid. `chosen` is the one flown into or out of.
    func cards(at places: [SIMD2<Float>], size: Float, chosen: Int?, flight: (frames: Float, opening: Bool)?) {
        guard let icon, let texture else { return }
        if let flight, !flight.opening, flight.frames < Self.backWait { return }
        let k = Self.progress(flight), into = k / Self.openFrames
        let mirrored = chosen.map { places.indices.contains($0) && places[$0].x > 320 } ?? false
        for (index, place) in places.enumerated() {
            var pose = Self.pose(Self.chosen, 0, mirrored: false)
            // Off the BIOS's row or smaller, it stands so at rest and eases into the BIOS's own flight.
            let scale = size + (1 - size) * into
            pose.columns.0 *= scale
            pose.columns.1 *= scale
            pose.columns.2 *= scale
            pose.columns.3.x = (place.x - 320) * 160 / 512
            pose.columns.3.y += (place.y - 240) * pose.columns.3.z / 481.4 * (1 - into)
            if k > 0 {
                let motion = index == chosen ? Self.chosen : Self.other
                pose += Self.pose(motion, k, mirrored: mirrored) - Self.pose(motion, 0, mirrored: mirrored)
            }
            draw(icon, pose)
        }
        gl.flush(texture, .opaque, depth: .nearer)
    }

    private func draw(_ icon: PS2Icon, _ pose: simd_float4x3) {
        let points = icon.shapes[0].map { pose * SIMD4($0, 1) }
        for i in stride(from: 0, to: points.count - 2, by: 3) {
            // One that reaches behind the eye is left out, as the BIOS's are as the card passes it.
            guard min(points[i].z, points[i + 1].z, points[i + 2].z) >= 2 else { continue }
            for corner in i..<(i + 3) {
                let p = points[corner]
                gl.vertex(PS2Scene.project(p), icon.uvs[corner], lit[corner], depth: p.z, z: min(max(1 - p.z / 512, 0), 1))
            }
        }
    }

    /// What lies over the cards as one comes at the eye: the room's own shading twenty levels down, a
    /// little more each frame until it is all there is, which is the room the saves come up in. `veil`
    /// (0...1) lays it over them for a dialog.
    func haze(flight: (frames: Float, opening: Bool)?, veil: Float = 0) {
        let alone = flight.map { !$0.opening && $0.frames < Self.backWait } ?? false
        let haze = min(max(alone ? 128 : (Self.progress(flight) - 7) * 6.7, veil * 128), 128)
        if haze > 0 { room(lift: -20, fix: haze) }
    }

    /// The transform at frame `k` of a motion, mirrored across the screen's middle when asked: the
    /// camera's x and the model's both turned over, so the card stays the right way round.
    private static func pose(_ motion: [[Float]], _ k: Float, mirrored: Bool) -> simd_float4x3 {
        let a = min(max(Int(k), 0), motion.count - 1), b = min(a + 1, motion.count - 1), part = k - Float(a)
        let v = zip(motion[a], motion[b]).map { $0 * (1 - part) + $1 * part }, x: Float = mirrored ? -1 : 1
        return simd_float4x3([v[0], x * v[3], x * v[6]], [x * v[1], v[4], v[7]], [x * v[2], v[5], v[8]], [x * v[9], v[10], v[11]])
    }

    /// The chosen card's transform each frame from the press (a 3 x 3 by rows, then the offset), as the
    /// BIOS's left card flies; measured to frame 19 and carried on as it was going.
    private static let chosen: [[Float]] = [
        [7.9996, 0.0001, 0.0014, -0.0001, 5.6062, -5.6908, 0.0000, 2.8518, 2.8127, -24.0069, 5.0473, 159.9998],
        [8.5744, 0.3637, 0.5160, 0.3190, 6.8030, -5.5819, -0.1782, 2.5096, 3.2781, -22.4749, 5.1261, 151.0624],
        [9.1422, 0.2989, 1.1072, 0.6288, 7.7307, -5.3399, -0.4322, 2.3672, 3.7330, -21.1013, 4.5456, 142.6610],
        [9.6622, 0.2559, 1.7728, 0.8956, 8.5978, -4.9436, -0.7383, 2.2280, 4.1665, -19.7956, 4.5591, 134.7313],
        [10.1153, 0.3774, 2.5040, 1.0703, 9.6033, -4.4325, -1.0816, 1.8612, 4.5701, -18.5307, 4.0561, 127.2097],
        [10.5578, 0.7103, 3.2753, 1.1462, 10.2760, -3.7712, -1.5271, 1.5297, 4.9161, -17.3233, 4.0506, 120.1090],
        [11.0161, 0.1478, 4.0481, 1.1283, 11.0218, -3.0293, -1.9686, 1.2408, 5.2831, -16.2711, 3.5825, 113.5270],
        [11.3795, 0.1903, 4.8922, 0.9324, 12.0659, -2.1651, -2.4105, 0.9912, 5.4921, -15.2059, 3.6282, 107.1827],
        [11.6080, 0.3884, 5.8329, 0.6336, 13.0070, -1.2710, -2.8559, 0.1817, 5.6647, -14.1927, 3.2293, 101.1575],
        [11.8052, 0.1382, 6.8204, 0.1743, 13.5454, -0.2964, -3.4022, -0.1850, 5.7736, -13.3166, 3.2174, 95.5644],
        [11.9278, -0.0028, 7.8360, -0.4819, 14.1653, 0.6972, -3.9863, -0.3788, 5.7953, -12.5083, 2.8840, 90.3297],
        [11.8400, -0.1376, 8.8885, -1.2245, 14.7544, 1.6956, -4.1568, -0.6447, 5.7503, -11.5783, 2.7833, 84.8886],
        [11.8357, -0.1448, 9.9608, -2.0796, 15.1052, 2.6023, -4.4734, -1.4977, 5.5915, -10.9239, 2.2429, 79.9362],
        [11.7447, -0.2074, 11.0634, -3.1734, 15.3734, 3.4954, -4.9526, -2.1003, 5.3730, -10.3095, 2.1296, 75.5296],
        [11.4202, 0.0084, 12.1804, -4.3197, 15.3984, 4.2738, -5.1274, -3.1148, 5.0762, -9.5639, 1.5951, 71.0842],
        [11.2406, -0.0188, 13.2922, -5.6362, 15.2597, 4.9486, -5.5256, -3.9349, 4.7049, -9.1678, 1.3777, 67.2419],
        [10.8436, 0.0255, 14.4082, -7.1459, 15.2400, 5.4744, -5.7459, -4.5705, 4.2853, -8.6595, 0.9687, 63.4786],
        [10.2455, 0.1017, 15.5196, -8.8065, 14.9044, 5.8487, -5.7345, -5.4368, 3.8105, -8.0519, 0.8875, 59.7990],
        [9.6763, 0.0036, 16.5968, -10.4593, 14.0887, 5.9912, -5.7377, -6.4140, 3.2868, -7.6187, 0.5521, 56.4969],
        [8.8845, 0.1394, 17.7532, -12.6862, 13.2818, 6.3613, -5.6228, -7.1690, 2.7486, -7.2653, 0.4403, 53.3601],
        [8.0927, 0.2753, 18.9097, -14.9130, 12.4748, 6.7315, -5.5078, -7.9241, 2.2104, -6.9119, 0.3285, 50.2234],
        [7.3009, 0.4111, 20.0662, -17.1399, 11.6679, 7.1017, -5.3928, -8.6792, 1.6722, -6.5585, 0.2167, 47.0867],
        [6.5091, 0.5469, 21.2226, -19.3667, 10.8610, 7.4719, -5.2779, -9.4342, 1.1339, -6.2051, 0.1049, 43.9500],
    ]

    /// The others', as the camera closes in on the chosen.
    private static let other: [[Float]] = [
        [8.0025, 0.2463, -0.0748, -0.0933, 5.7783, -5.7158, 0.0285, 2.3889, 2.8229, 24.1309, 5.0615, 159.9110],
        [8.0167, -0.6302, 0.0217, 0.0399, 5.9432, -5.6839, -0.0062, 2.3013, 2.8139, 25.3415, 5.1175, 151.0157],
        [8.0034, -0.6795, 0.0130, 0.0200, 5.8905, -5.6998, 0.0026, 2.3350, 2.8190, 26.7249, 4.5448, 142.6199],
        [8.0004, 0.0063, -0.0002, -0.0007, 5.6232, -5.6868, -0.0002, 2.8608, 2.8133, 28.1527, 4.5315, 134.7878],
        [8.0076, 0.5237, -0.0096, -0.0015, 5.9705, -5.6969, -0.0160, 2.2750, 2.8218, 29.4813, 4.0804, 127.1966],
        [8.0083, 0.7207, -0.0143, -0.0131, 5.8270, -5.6925, -0.0134, 2.4186, 2.8175, 30.6833, 4.0752, 120.1475],
        [8.0067, 0.5242, -0.0096, -0.0013, 5.9872, -5.7022, -0.0153, 2.2863, 2.8217, 31.7511, 3.6394, 113.4465],
        [8.0043, 0.3885, -0.0069, -0.0027, 6.0862, -5.6980, -0.0088, 2.1774, 2.8246, 32.7684, 3.6849, 107.1195],
        [8.0051, 0.3874, -0.0063, -0.0038, 6.0849, -5.7008, -0.0092, 2.1800, 2.8184, 33.7563, 3.2799, 101.1617],
        [8.0029, 0.4144, -0.0070, -0.0005, 5.9950, -5.6937, -0.0138, 2.2428, 2.8204, 34.6908, 3.2835, 95.5517],
        [8.0033, 0.3904, -0.0041, -0.0033, 6.0813, -5.7006, -0.0093, 2.1859, 2.8265, 35.5588, 2.9291, 90.2142],
        [8.0011, 0.4371, -0.0060, -0.0009, 6.0184, -5.6920, -0.0146, 2.3081, 2.8236, 36.3987, 2.9385, 85.2270],
        [7.9987, -0.0220, -0.0013, 0.0010, 5.7322, -5.6921, -0.0028, 2.5976, 2.8136, 37.0896, 2.5646, 80.5245],
        [8.0024, 0.0092, 0.0010, 0.0005, 5.6248, -5.6851, 0.0041, 2.8748, 2.8174, 37.8401, 2.5624, 76.1117],
        [7.9963, 0.0094, -0.0006, -0.0019, 5.9837, -5.6991, -0.0065, 2.2589, 2.8238, 38.5339, 2.3284, 71.7650],
        [7.9964, -0.0090, -0.0010, -0.0027, 5.6139, -5.6855, -0.0044, 2.8192, 2.8095, 39.1879, 2.2790, 67.8700],
        [8.0003, 0.0087, -0.0003, 0.0016, 5.6150, -5.6921, 0.0008, 2.8613, 2.8130, 39.8184, 2.0240, 64.1143],
        [7.9975, -0.0093, -0.0011, -0.0016, 5.6203, -5.6862, -0.0034, 2.8204, 2.8108, 40.3999, 2.0329, 60.5410],
        [7.9978, -0.0119, -0.0008, -0.0021, 5.9454, -5.7051, -0.0051, 2.2865, 2.8325, 40.9575, 1.8548, 57.0941],
        [7.9989, -0.0031, -0.0015, 0.0016, 5.6335, -5.6868, -0.0020, 2.8414, 2.8113, 41.4827, 1.8179, 54.0058],
        [7.9988, 0.0093, -0.0009, -0.0001, 5.6098, -5.6922, -0.0019, 2.8554, 2.8128, 41.9797, 1.6077, 51.0077],
        [8.0030, 0.0052, -0.0001, 0.0008, 5.6273, -5.6848, 0.0030, 2.8515, 2.8129, 42.4534, 1.6202, 48.1801],
        [8.0030, 0.0052, -0.0001, 0.0008, 5.6273, -5.6848, 0.0030, 2.8515, 2.8129, 42.9270, 1.6326, 45.3524],
    ]
}
#endif
