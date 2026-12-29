// PS2OrbsIcon.swift — the library's PS2 Mode button: the main menu's ring of orbs, turning
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import SwiftUI

/// Seven orbs on a tilted ring, each with a fading trail, the far side smaller and dimmer.
/// Drawn here, so no picture from the BIOS ships. Android's Ps2OrbsIcon turns the same way; this
/// one is far smaller, so its ring is wider and its orbs larger.
///
/// The orbs are alike, so the picture repeats each time one reaches the next one's place. Those
/// frames are drawn once per theme and Core Animation plays them, which costs the app nothing while it idles.
struct PS2OrbsIcon: UIViewRepresentable {
    let isPaused: Bool

    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.uiToolbarColour) private var toolbarColour
    @Environment(\.uiCardTitleColour) private var libraryText

    fileprivate struct Colours: Equatable {
        let trail, orb: Color.Resolved
    }

    final class Coordinator {
        fileprivate var colours: Colours?
    }

    private static let width = 36.0
    private static let orbs = 7
    private static let secondsPerTurn = 7.0
    private static let framesPerSecond = 30
    private static let animationKey = "turn"
    private static var drawn: (colours: Colours, frames: [CGImage])?

    private static func frames(_ colours: Colours) -> [CGImage] {
        if let drawn, drawn.colours == colours { return drawn.frames }
        let count = Int(secondsPerTurn / Double(orbs) * Double(framesPerSecond))
        let renderer = UIGraphicsImageRenderer(size: CGSize(width: width, height: width))
        let frames = (0..<count).compactMap { frame in
            renderer.image { draw($0.cgContext, turn: Double(frame) / Double(count * orbs), colours) }.cgImage
        }
        drawn = (colours, frames)
        return frames
    }

    func makeCoordinator() -> Coordinator { Coordinator() }

    func makeUIView(context: Context) -> UIView {
        let view = UIView()
        view.isUserInteractionEnabled = false
        return view
    }

    func updateUIView(_ view: UIView, context: Context) {
        // White orbs vanish on the glass of a light theme, which has dark text.
        let orb = onAccent(libraryText) == .white ? libraryText : .white
        let colours = Colours(
            trail: toolbarColour.resolve(in: context.environment), orb: orb.resolve(in: context.environment)
        )
        if context.coordinator.colours != colours {
            context.coordinator.colours = colours
            view.layer.contents = Self.frames(colours).first
            view.layer.removeAnimation(forKey: Self.animationKey)
        }
        let isTurning = !isPaused && !reduceMotion
        guard isTurning != (view.layer.animation(forKey: Self.animationKey) != nil) else { return }
        guard isTurning else { return view.layer.removeAnimation(forKey: Self.animationKey) }
        let turn = CAKeyframeAnimation(keyPath: "contents")
        turn.values = Self.frames(colours)
        turn.calculationMode = .discrete
        turn.duration = Self.secondsPerTurn / Double(Self.orbs)
        turn.repeatCount = .infinity
        // Core Animation would drop it when the app goes to the background.
        turn.isRemovedOnCompletion = false
        let rate = Float(Self.framesPerSecond)
        turn.preferredFrameRateRange = CAFrameRateRange(minimum: rate / 2, maximum: rate, preferred: rate)
        view.layer.add(turn, forKey: Self.animationKey)
    }

    func sizeThatFits(_ proposal: ProposedViewSize, uiView: UIView, context: Context) -> CGSize? {
        CGSize(width: Self.width, height: Self.width)
    }

    /// Where the ring is at an angle, and how near that is: 0 at the back, 1 in front.
    private static func place(_ angle: Double) -> (point: CGPoint, near: Double) {
        let radius = width * 0.36, lean = 0.62, tilt = -0.32
        let x = cos(angle) * radius, y = -sin(angle) * radius * lean
        return (
            CGPoint(
                x: width * 0.5 + x * cos(tilt) - y * sin(tilt),
                y: width * 0.5 + x * sin(tilt) + y * cos(tilt)
            ),
            (sin(angle) + 1) / 2
        )
    }

    private static func draw(_ context: CGContext, turn: Double, _ colours: Colours) {
        let trail = UIColor(cgColor: colours.trail.cgColor), orb = UIColor(cgColor: colours.orb.cgColor)
        func fill(_ center: CGPoint, _ radius: Double, _ color: UIColor) {
            context.setFillColor(color.cgColor)
            context.fillEllipse(in: CGRect(x: center.x - radius, y: center.y - radius, width: radius * 2, height: radius * 2))
        }
        let angles = (0..<orbs).map { (turn + Double($0) / Double(orbs)) * 2 * .pi }
        for angle in angles {
            for step in 1...9 {
                let (point, near) = place(angle - Double(step) * 0.075)
                let depth = 0.55 + 0.45 * near
                let fade = 1 - Double(step) / 10
                fill(point, width * 0.05 * depth, trail.withAlphaComponent(0.75 * fade * depth))
            }
        }
        // The far orbs first, so the near ones cover them.
        for (point, near) in angles.map(place).sorted(by: { $0.near < $1.near }) {
            let depth = 0.6 + 0.4 * near
            let colors = [0.85 * depth, 0.4 * depth, 0].map { trail.withAlphaComponent($0).cgColor }
            if let gradient = CGGradient(colorsSpace: nil, colors: colors as CFArray, locations: [0, 0.35, 1]) {
                context.drawRadialGradient(gradient, startCenter: point, startRadius: 0,
                                           endCenter: point, endRadius: width * 0.17 * depth, options: [])
            }
            fill(point, width * 0.06 * depth, orb.withAlphaComponent(depth))
        }
    }
}
#endif
