// PS2Scene.swift — the PS2's boot and main menu, drawn from the user's BIOS
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation
import Metal
import simd

enum PS2MenuButton {
    case up, down, left, right, cross, circle, triangle, square, l1, r1, start
}

/// The boot and the main menu on the console's schedule, in seconds since PS2 Mode started. The boot
/// pops in at 0.9 s, shows ARMSX2 where the BIOS shows its maker, rushes ahead from 5 s and fades to
/// black over 6.45-7.0 s. Seven orbs then gather and ride a ring the clock turns, as the BIOS's do;
/// the menu itself appears at BIOS frame 555.
@MainActor
final class PS2Scene {
    enum Sound {
        case step, enter, back
    }

    /// What the main menu opens.
    enum Opening {
        case browser, systemConfiguration, version
    }

    enum Row: Int, CaseIterable {
        case browser, systemConfiguration

        /// In the BIOS's own letters, which hold English only.
        var words: String {
            switch self {
            case .browser: "Browser"
            case .systemConfiguration: "System Configuration"
            }
        }
    }

    /// Circle's way out, in the menu's place.
    enum ExitRow: Int, CaseIterable {
        case exit, cancel

        var words: String {
            switch self {
            case .exit: "Exit PS2 Mode"
            case .cancel: "Cancel"
            }
        }
    }

    /// The console's fields a second: the BIOS's frame counter's rate.
    static let fields: Float = 59.94
    static let fogIn: Float = 0.9
    /// When the menu's words and choices are up.
    static let menuFrame: Float = 555
    /// The picture Reduce Motion holds: the boot is over, the ring is open and its orbs are evenly apart.
    static let still: (seconds: Float, timeOfDay: Double) = (50, 39_497)

    /// Set with Reduce Motion: no flights, and `draw` is given `still`.
    var isStill = false {
        didSet { if isStill { (arrivesNext, arrivedAt) = (false, nil) } }
    }
    var onSound: (Sound) -> Void = { _ in }
    var onExit: () -> Void = {}
    var onOpen: (Opening) -> Void = { _ in }

    private let gl: PS2Renderer
    private let bios: PS2Bios
    private let boot: PS2Boot
    private let font: PS2Font
    let words: PS2Words
    private let letters: PS2Renderer.Image
    private let buttons, glow, heart: PS2Renderer.Image?
    private var target, copy: PS2Renderer.Target?
    private var room: PS2Room?
    private var builtFor = SIMD4<Float>.zero

    private var selection = Row.browser
    /// The way out, open in the menu's place, and its chosen row.
    private var exitRow: ExitRow?
    private var isLeaving = false
    /// The BIOS frame last drawn.
    private(set) var frame: Float = 0
    /// The way into the Browser, and back out of it.
    private var leave: Leave?
    private var arrivedAt: Float?
    private var arrivesNext = false
    private var timeOfDay = 0.0
    /// The hints drawn last: button, left and right edge in frame pixels.
    private var hints: [(button: PS2MenuButton, from: Float, to: Float)] = []

    /// Nil when the BIOS lacks the menu's letters.
    init?(_ gl: PS2Renderer, _ bios: PS2Bios, history: [PS2History.Entry?]) {
        guard let sheet = bios.asciiFont(), let letters = gl.image(sheet) else { return nil }
        self.gl = gl
        self.bios = bios
        self.letters = letters
        font = PS2Font(sheet)
        words = PS2Words(gl, font, letters, bios.osdSymbols())
        boot = PS2Boot(gl, bios, history: history)
        buttons = gl.image(bios.texture("TEXCMARU"))
        // The glow and the heart carry alpha past the GS's 1.0: kept as stored, added as the GS adds them.
        glow = gl.image(bios.textureGSAlpha("TEXOCRBL"))
        heart = gl.image(bios.textureGSAlpha("TEXOCRLE"))
    }

    /// Where a point of the cubes' camera space lands in the frame.
    static func project(_ p: SIMD3<Float>) -> SIMD2<Float> {
        [320 + 512 * p.x / p.z, 224 + 481.4 * p.y / p.z]
    }

    // MARK: Input

    var menuIsUp: Bool { frame >= Self.menuFrame && leave == nil && arrivedAt.map { frame - $0 >= 128 } ?? true }

    func press(_ button: PS2MenuButton) {
        guard menuIsUp, !isLeaving else { return }
        if let row = exitRow {
            switch button {
            case .up, .down:
                guard let next = ExitRow(rawValue: row.rawValue + (button == .up ? -1 : 1)) else { return }
                exitRow = next
                onSound(.step)
            case .cross: choose(row)
            case .circle: choose(.cancel)
            default: break
            }
            return
        }
        switch button {
        case .up, .down:
            selection = selection == .browser ? .systemConfiguration : .browser
            onSound(.step)
        case .circle:
            exitRow = .cancel
            onSound(.enter)
        case .cross where selection == .browser:
            onSound(.enter)
            startLeave()
        case .cross: onOpen(.systemConfiguration)
        case .triangle: onOpen(.version)
        default: break
        }
    }

    /// A tap in the view's `size`: on a hint, that button; on a row, that row, chosen; anywhere else with
    /// the way out open, back to the menu.
    func tap(_ point: SIMD2<Float>, in size: SIMD2<Float>) {
        guard menuIsUp, !isLeaving else { return }
        let p = gl.framePoint(point / size)
        if (380...430).contains(p.y), let hint = hints.first(where: { ($0.from - 12...$0.to + 12).contains(p.x) }) {
            press(hint.button)
            return
        }
        // The letters stand 3 lines under the row's top.
        let row = p.x > 250 ? Int(((p.y - rowTop - 3) / 32).rounded(.down)) : -1
        if exitRow != nil {
            choose(ExitRow(rawValue: row) ?? .cancel)
        } else if let row = Row(rawValue: row) {
            selection = row
            press(.cross)
        }
    }

    private func choose(_ row: ExitRow) {
        exitRow = nil
        onSound(row == .exit ? .enter : .back)
        if row == .exit {
            isLeaving = true
            onExit()
        }
    }

    // MARK: Frames

    /// Draws the scene `t` seconds after PS2 Mode started onto `screen`, `scale` times as sharp as the
    /// console, with the orbs where they stand at `timeOfDay` (seconds since midnight).
    /// `showsMenu` is false while Version Information stands in the words' place.
    func draw(_ t: Float, timeOfDay: Double, scale: Float, onto screen: MTLTexture, showsMenu: Bool = true) {
        guard prepare([Float(screen.width), Float(screen.height)], scale, gl.shape), let target, let copy, let room else { return }
        let f = t * Self.fields
        (frame, self.timeOfDay) = (f, timeOfDay)
        if arrivesNext { startArrival() }
        // The menu's room goes at once on the way into the Browser; its orbs fly on in the dark.
        if let leave, isStill || f - leave.since >= 4 {
            gl.bind(target.texture, clear: true)
            orbs(f, timeOfDay)
            gl.bindScreen(screen, clear: true)
            gl.fill(SIMD4(repeating: 128))
            gl.flush(target.image, .opaque)
            if isStill || f - leave.since >= 134 {
                self.leave = nil
                onOpen(.browser)
            }
            return
        }
        let onStage = f >= 420
        if onStage {
            // The orbs come up under black that clears one level a frame from frame 426; then the veil.
            let black = arrivedAt.map { max(128 - (f - $0), 0) } ?? (f < Self.menuFrame ? min(max(128 - (f - 426), 0.001), 128) : 0)
            room.draw(black: black) { orbs(f, timeOfDay) }
        } else {
            gl.bind(target.texture, clear: true)
            if t >= Self.fogIn, t < 7 { boot.draw(f, into: target, copy: copy) }
        }
        // The frame, then the text and fades, which the console draws sharp.
        gl.bindScreen(screen, clear: true)
        gl.fill(SIMD4(repeating: 128))
        gl.flush((onStage ? room.frame : target).image, .opaque)
        title(t)
        if t >= 6.45, t < 7 {
            gl.fill([0, 0, 0, 128 * (t - 6.45) / 0.55])
            gl.flush(nil, .alpha)
        }
        if menuIsUp, showsMenu { menu() }
    }

    /// Sets the frame for the screen, and makes the targets again when it or the scale changed.
    func prepare(_ size: SIMD2<Float>, _ scale: Float, _ shape: PS2Renderer.Shape) -> Bool {
        guard size.x > 0, size.y > 0 else { return false }
        let wanted = SIMD4(size.x, size.y, scale, Float(shape.rawValue))
        guard builtFor != wanted else { return room != nil }
        builtFor = wanted
        gl.setFrame(size, scale: scale, shape: shape)
        let width = Int(gl.width * scale), height = Int(gl.fieldHeight * scale)
        (target, copy, room) = (gl.target(width: width, height: height), gl.target(width: width, height: height), PS2Room(gl))
        return room != nil
    }

    // MARK: Into the Browser and back

    /// The deep blue orb, the one that flies into the Browser, breaking free of the ring.
    private static let leaver = 0

    private struct Leave {
        let since, released: Float
        let from, speed: SIMD2<Float>
        let size: Float
    }

    private func ring(_ k: Int, _ f: Float) -> SIMD3<Float> {
        let p = Self.orb(k, f, timeOfDay + Double((f - frame) / Self.fields)), xy = Self.project(p)
        return [xy.x, xy.y, 102.9865 / p.z]
    }

    /// It breaks free the first frame from 40 on that it heads left, or at 90.
    private func startLeave() {
        guard !isStill else { return onOpen(.browser) }
        arrivedAt = nil
        var at = frame + 40
        while at < frame + 90, ring(Self.leaver, at + 1).x - ring(Self.leaver, at).x >= -1 { at += 1 }
        let from = ring(Self.leaver, at), next = ring(Self.leaver, at + 1)
        var speed = SIMD2(next.x - from.x, next.y - from.y)
        if speed.x > -1 { speed = [-2.5, 0] }
        leave = Leave(since: frame, released: at, from: [from.x, from.y], speed: speed, size: from.z)
    }

    /// The menu comes up again from black, its orbs flying in, from the next frame drawn.
    func arrive() { arrivesNext = !isStill }

    private func startArrival() {
        arrivesNext = false
        (leave, arrivedAt) = (nil, frame)
    }

    /// Orb `k` on the screen at frame `f`: x, y and size.
    private func place(_ k: Int, _ f: Float) -> SIMD3<Float> {
        if let leave, k == Self.leaver, f >= leave.released {
            // It keeps its heading and speeds up along it, a step of e every 16 frames.
            let s = f - leave.released, boost = 1.7 * (s - 16 * (1 - exp(-s / 16)))
            return SIMD3(leave.from + leave.speed * s + simd_normalize(leave.speed) * boost, leave.size)
        }
        var p = Self.orb(k, f, timeOfDay + Double((f - frame) / Self.fields))
        guard let arrivedAt, f >= arrivedAt else {
            let xy = Self.project(p)
            return [xy.x, xy.y, 102.9865 / p.z]
        }
        p.z *= 1 + 0.95 * exp((arrivedAt - f) / 30)
        var xy = Self.project(p)
        if k == Self.leaver {
            let from = ring(k, arrivedAt), s = (f - arrivedAt) / 20
            xy += (SIMD2(gl.left + 40, 402) - SIMD2(from.x, from.y)) * (1 + s) * exp(-s)
        }
        return [xy.x, xy.y, 102.9865 / p.z]
    }

    /// ARMSX2 where the BIOS shows its maker: centred on the same line, on its schedule and opacity.
    private func title(_ t: Float) {
        let shown = min(1, (t - 1.68) / 0.47, (3.69 - t) / 0.47)
        guard shown > 0 else { return }
        let text = "ARMSX2", spacing: Float = 2
        let width = font.width(text) + spacing * Float(text.count - 1)
        // The maker stands with its capitals on rows 216-236; the font's sit on rows 10-31 of its cells.
        font.draw(text, at: [320 - width / 2, 206], [128, 128, 128, 112 * shown], spacing: spacing, with: gl)
        gl.flush(letters, .alpha)
    }

    // MARK: The orbs

    /// Each orb's own colour, which the BIOS takes in a straight line to the menu's blue over 128 frames.
    private static let orbColours: [SIMD3<Float>] = [
        [0, 0, 128], [0, 127, 1], [0, 127, 128], [127, 0, 1], [127, 0, 68], [127, 68, 1], [127, 127, 128],
    ]

    private func colour(_ orb: Int, _ f: Float) -> SIMD3<Float> {
        let own = Self.orbColours[orb], blue = SIMD3<Float>(48, 98, 128)
        if let leave {
            // The one that leaves goes back to its own deep blue as it flies.
            return orb == Self.leaver ? simd_mix(blue, own, SIMD3(repeating: min(max((f - leave.since - 2) / 128, 0), 1))) : blue
        }
        return simd_mix(own, blue, SIMD3(repeating: min(max((f - (arrivedAt ?? 426)) / 128, 0), 1)))
    }

    /// Orb `k` at BIOS frame `f` in the console's camera space, placed as the BIOS places it, from the
    /// clock: on a ring about the hub at (k + 21) times the seconds hand's angle round it, so the seven
    /// bunch as a minute turns and fan out as it goes on; the ring flipped about its axis by the seconds
    /// hand (eased, a degree behind) less 1100 times the minute hand; that axis turned in the clock's
    /// face by the hour hand. The orbs come in on that same ring from far out.
    private static func orb(_ k: Int, _ f: Float, _ timeOfDay: Double) -> SIMD3<Float> {
        func wrapped(_ value: Double, _ limit: Double) -> Double {
            let rest = value.truncatingRemainder(dividingBy: limit)
            return rest < 0 ? rest + limit : rest
        }
        let minutes = wrapped(timeOfDay / 60, 60)
        let second = wrapped(timeOfDay, 60) * .pi / 30
        let around = Double(k + 21) * second
        let flip = second - 1.015 * .pi / 180 - minutes * .pi / 30 * 1_100
        let hour = wrapped(timeOfDay / 3_600, 24) * .pi / 6
        let radius = radius(Double(f), minutes) + 50.4 * exp((456 - Double(f)) / 22)
        let x = radius * sin(around) * sin(flip), y = -radius * cos(around)
        let onFace = SIMD3(cos(hour) * x - sin(hour) * y, sin(hour) * x + cos(hour) * y, radius * sin(around) * cos(flip))
        return [-10.4411, -0.2276, 102.9865] + SIMD3<Float>(camera * onFace)
    }

    /// The ring's radius: 10 + 7.25 f3, f3 easing a 200th of the way a frame from 0 at frame 420 toward
    /// the minute hand's turn, so the ring grows through each hour and shrinks back as the next begins.
    private static func radius(_ f: Double, _ minutes: Double) -> Double {
        let n = f - 420
        guard n > 0 else { return 10 }
        let sinceHour = minutes * 60 * Double(fields)
        var eased = minutes / 60 * (1 - pow(0.995, min(n, sinceHour)))
        // The hour turned since: from where the ring had got to, down toward the new hour's.
        if sinceHour < n { eased += (1 - pow(0.995, n - sinceHour)) * pow(0.995, sinceHour) }
        return 10 + 7.25 * eased
    }

    /// The clock's face as the BIOS's camera sees it, tilted 0.031 about x and 0.145 about y.
    private static let camera: simd_double3x3 = {
        let (c, s, cb, sb) = (cos(0.031), sin(0.031), cos(0.145), sin(0.145))
        return simd_double3x3([cb, sb * s, sb * c], [0, c, -s], [-sb, cb * s, cb * c])
    }()

    /// Each orb's trail of 49 points (now, then every third frame back) is added to what is there, as the
    /// GS blends antialiased lines, so where trails run together every one adds its light. The soft glow
    /// and the white heart are added after in the GS's whole steps.
    func orbs(_ f: Float, _ timeOfDay: Double, glowAlpha: Float = 60, heartAlpha: Float = 128) {
        (frame, self.timeOfDay) = (f, timeOfDay)
        if let leave, f - leave.since >= 132 { return }
        let shown = arrivedAt.map { min((f - $0) / 36, 1) } ?? min((f - 420) / 44, 1)
        // The points after the live one are kept every third frame, from when the orbs came.
        let kept = 3 * ((f - 1) / 3).rounded(.down), first = arrivedAt ?? 432
        let count = kept < first ? 0 : min(48, Int((kept - first) / 3) + 1)
        // A full trail is gone 42.7 points back, a young one sooner, so it fades out short of where its
        // orb came from.
        let fade = 128 / 147 * Float(count + 1)
        for k in 0..<7 {
            let now = place(k, f)
            var last = now
            for point in 0..<count {
                let left = 1 - Float(point + 1) / fade
                guard left > 0 else { break }
                let at = kept - 3 * Float(point), next = place(k, at)
                // Red falls with the fourth power, green the square, blue straight down, of the colour the
                // orb had when the point was laid down.
                let c = (colour(k, at) * [left * left * left * left, left * left, left]).rounded(.down)
                let tint = SIMD4(c, (64 * left).rounded(.down))
                gl.line([last.x, last.y], [next.x, next.y], tint, tint)
                last = next
            }
            gl.flush(nil, .addCover)
            let centre = SIMD2(now.x, now.y)
            gl.sprite(centre - 31.5 * now.z, centre + 31.5 * now.z, SIMD4(colour(k, f), glowAlpha * shown))
            gl.flush(glow, .addGS)
            gl.sprite(centre - 4.725 * now.z, centre + 4.725 * now.z, [128, 128, 128, heartAlpha * shown])
            gl.flush(heart, .addGS)
        }
    }

    // MARK: The main menu

    private var rowTop: Float { 188 }

    private func menu() {
        let rows = exitRow == nil ? Row.allCases.map(\.words) : ExitRow.allCases.map(\.words)
        let chosen = exitRow?.rawValue ?? selection.rawValue
        for (index, text) in rows.enumerated() {
            font.draw(text, at: [432 - font.width(text) / 2, rowTop + 32 * Float(index)],
                      index == chosen ? [30, 110, 156, 128] : [44, 44, 44, 128], with: gl)
        }
        // The console's two hints, with Circle between them so a touch screen always has a way out.
        let labels: [(PS2MenuButton, String, Float)] = exitRow == nil
            ? [(.cross, "Enter", 213), (.circle, "Exit", 357), (.triangle, "Version", 501)]
            : [(.cross, "Enter", 213), (.circle, "Back", 357)]
        hints = labels.map { button, label, x in
            font.draw(label, at: [x + 28, 394], [96, 96, 96, 128], scale: 0.8, with: gl)
            return (button, x, x + 28 + font.width(label, scale: 0.8))
        }
        gl.flush(letters, .alpha)
        // The button glyphs from the BIOS's own sheet (TEXCMARU: Square, Triangle / Cross, Circle).
        for hint in hints {
            let corner: SIMD2<Float> = switch hint.button {
            case .triangle: [0.5, 0]
            case .cross: [0, 0.5]
            case .circle: [0.5, 0.5]
            default: .zero
            }
            gl.sprite([hint.from, 400], [hint.from + 25, 424], uv: corner, corner + 0.5, SIMD4(repeating: 128))
        }
        gl.flush(buttons, .alpha)
    }
}
#endif
