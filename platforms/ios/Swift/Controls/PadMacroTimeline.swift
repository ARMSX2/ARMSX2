// PadMacroTimeline.swift — a macro's steps in a row, as wide as they last
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct PadMacroTimeline: View {
    let steps: [PadMacro.Step]
    var selection: UUID?
    /// Milliseconds since the start while the macro plays.
    var time: Double?
    var select: (UUID) -> Void = { _ in }
    /// Puts the first step where the second one is.
    var move: ((UUID, UUID) -> Void)?
    private static let height: CGFloat = 52
    fileprivate static let space = "macro.timeline"
    /// The held step, where the hold began and where the finger is now.
    @State private var held: (id: UUID, start: CGFloat, now: CGFloat)?

    /// Wide enough to tap and for its buttons, and a long wait does not push the rest away.
    private static func width(_ step: PadMacro.Step) -> CGFloat {
        let inputs = step.buttons.count + (0...1).count { step.stick($0) != PadMacro.Step().stick($0) }
        return min(max(CGFloat(step.ms) * 0.3, 42, CGFloat(inputs) * 20 + 14), 260)
    }

    private var playing: PadMacro.Step.ID? { time.flatMap { PadMacro(steps: steps).step(at: $0)?.id } }

    var body: some View {
        ScrollViewReader { proxy in
            ScrollView(.horizontal) {
                LazyHStack(spacing: 2) { ForEach(steps, content: block) }
                    .coordinateSpace(.named(Self.space))
                    .overlay(alignment: .leading) {
                        if let time { Capsule().fill(.red).frame(width: 3).offset(x: playhead(time)) }
                    }
            }
            .scrollIndicators(.hidden)
            .frame(height: Self.height)
            .onChange(of: playing) { _, id in
                if let id { proxy.scrollTo(id, anchor: .center) }
            }
            .onChange(of: selection) { _, id in
                if let id { withAnimation { proxy.scrollTo(id) } }
            }
            .onChange(of: steps.count) { old, new in
                if new > old, selection == nil, let last = steps.last { withAnimation { proxy.scrollTo(last.id) } }
            }
        }
        // Time runs left to right on every player.
        .environment(\.layoutDirection, .leftToRight)
    }

    private func block(_ step: PadMacro.Step) -> some View {
        let isOn = step.id == selection
        return VStack(spacing: 3) {
            PadMacroStepLabel(step: step).frame(maxHeight: .infinity)
            Text(verbatim: PadMacro.length(step.ms))
                .font(.system(size: 9).monospacedDigit())
                .opacity(0.7)
        }
        .lineLimit(1)
        .minimumScaleFactor(0.6)
        .padding(4)
        .frame(width: Self.width(step), height: Self.height)
        .background(step.isPause ? AnyShapeStyle(HierarchicalShapeStyle.quaternary.opacity(0.5)) : AnyShapeStyle(TintShapeStyle.tint.opacity(0.35)), in: .rect(cornerRadius: 8))
        .overlay { if isOn { RoundedRectangle(cornerRadius: 8).strokeBorder(.primary, lineWidth: 2) } }
        .contentShape(.rect)
        .accessibilityElement(children: .ignore)
        .accessibilityLabel(Text(verbatim: "\(PadMacro.name(of: step)), \(PadMacro.length(step.ms))"))
        .accessibilityAddTraits(isOn ? [.isButton, .isSelected] : .isButton)
        .controllerAccessibilityActionTarget(id: "macro.step.\(step.id)", label: PadMacro.name(of: step)) { select(step.id) }
        .opacity(held?.id == step.id ? 0.7 : 1)
        .offset(x: held.map { $0.id == step.id ? $0.now - $0.start : 0 } ?? 0)
        .zIndex(held?.id == step.id ? 1 : 0)
        // Not a Button: that one takes the hold, or the hold takes its tap.
        .onTapGesture { select(step.id) }
        .modifier(PadMacroStepHold(isOn: move != nil) { state, x in hold(step.id, state, at: x) })
    }

    private func hold(_ id: UUID, _ state: UIGestureRecognizer.State, at x: CGFloat) {
        switch state {
        case .began: held = (id, x, x)
        case .changed: held?.now = x
        default:
            if state == .ended, let held, abs(held.now - held.start) > 8 { drop(id, at: held.now) }
            held = nil
        }
    }

    private func drop(_ id: UUID, at x: CGFloat) {
        var end: CGFloat = 0
        let target = steps.first {
            end += Self.width($0) + 2
            return x < end
        } ?? steps.last
        if let target, target.id != id { move?(id, target.id) }
    }

    private func playhead(_ time: Double) -> CGFloat {
        var x: CGFloat = 0, start = 0
        for step in steps {
            let width = Self.width(step)
            guard time >= Double(start + step.ms) else { return x + width * (time - Double(start)) / Double(step.ms) }
            x += width + 2
            start += step.ms
        }
        return x
    }
}

/// The form's own drag lifts the whole row, and SwiftUI's hold and drag stops the scrolling. UIKit's hold does neither.
private struct PadMacroStepHold: ViewModifier {
    let isOn: Bool
    let action: (UIGestureRecognizer.State, CGFloat) -> Void

    func body(content: Content) -> some View {
        if #available(iOS 18.0, *), isOn {
            content.gesture(Hold(action: action))
        } else {
            // Without that gesture steps stay where they are on iOS 17.
            content
        }
    }

    @available(iOS 18.0, *)
    private struct Hold: UIGestureRecognizerRepresentable {
        let action: (UIGestureRecognizer.State, CGFloat) -> Void

        func makeUIGestureRecognizer(context: Context) -> UILongPressGestureRecognizer {
            let hold = UILongPressGestureRecognizer()
            hold.minimumPressDuration = 0.3
            return hold
        }

        func handleUIGestureRecognizerAction(_ hold: UILongPressGestureRecognizer, context: Context) {
            action(hold.state, context.converter.location(in: .named(PadMacroTimeline.space)).x)
        }
    }
}

struct PadMacroStepLabel: View {
    let step: PadMacro.Step

    var body: some View {
        HStack(spacing: 3) {
            if step.isPause { Image(systemName: "pause").foregroundStyle(.secondary) }
            ForEach(step.buttons, id: \.self) { PadInputLabel(id: $0) }
            if let arrow = PadStickPicker.arrow(step.stick(0)) { Text(verbatim: "L\(arrow)").font(.footnote.bold()) }
            if let arrow = PadStickPicker.arrow(step.stick(1)) { Text(verbatim: "R\(arrow)").font(.footnote.bold()) }
        }
        .font(.footnote)
    }
}

extension PadMacro.Step {
    /// 0 is the left stick, 1 the right one.
    func stick(_ index: Int) -> UInt16 { UInt16(truncatingIfNeeded: sticks >> (UInt32(index) * 16)) }

    mutating func setStick(_ index: Int, _ value: UInt16) {
        let shift = UInt32(index) * 16
        sticks = sticks & ~(0xffff << shift) | UInt32(value) << shift
    }
}

extension PadMacro {
    static func length(_ ms: Int) -> String {
        ms < 1000 ? "\(ms) ms" : "\((Double(ms) / 1000).formatted(.number.precision(.fractionLength(0...1)))) s"
    }

    @MainActor
    static func name(of step: Step) -> String {
        let sticks = ["L", "R"].enumerated().compactMap { index, name in PadStickPicker.arrow(step.stick(index)).map { name + $0 } }
        return step.isPause ? SettingsStore.shared.localized("Pause") : (step.buttons.map(padPieceName) + sticks).joined(separator: " + ")
    }
}
