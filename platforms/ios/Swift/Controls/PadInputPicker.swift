// PadInputPicker.swift — the buttons and sticks of a controller, to pick or to watch
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct PadInputPicker: View {
    let selected: Set<String>
    let tap: (String) -> Void
    var body: some View {
        VStack(spacing: 10) {
            HStack {
                row(["l2", "l1"])
                Spacer()
                row(["r1", "r2"])
            }
            HStack {
                diamond(["up", "left", "right", "down"])
                Spacer(minLength: 8)
                VStack(spacing: 8) {
                    row(["select", "start"])
                    row(["l3", "r3"])
                }
                Spacer(minLength: 8)
                diamond(["triangle", "square", "circle", "cross"])
            }
        }
        .frame(maxWidth: 420)
        .frame(maxWidth: .infinity)
        // A controller does not mirror in Arabic or Kurdish.
        .environment(\.layoutDirection, .leftToRight)
    }

    static let order = ["l2", "l1", "r1", "r2", "up", "left", "right", "down", "select", "start", "l3", "r3",
                        "triangle", "square", "circle", "cross"].map { "pad-input.\($0)" }

    private func row(_ ids: [String]) -> some View {
        HStack(spacing: 6) { ForEach(ids, id: \.self, content: key) }
    }

    private func diamond(_ ids: [String]) -> some View {
        VStack(spacing: 0) {
            key(ids[0])
            HStack(spacing: 28) {
                key(ids[1])
                key(ids[2])
            }
            key(ids[3])
        }
    }

    private func key(_ id: String) -> some View {
        let isOn = selected.contains(id)
        return Button { tap(id) } label: {
            PadInputLabel(id: id)
                .frame(width: 44, height: 40)
                .background(isOn ? AnyShapeStyle(.tint) : AnyShapeStyle(.quaternary), in: .rect(cornerRadius: 12))
                .foregroundStyle(isOn ? AnyShapeStyle(.white) : AnyShapeStyle(.primary))
                .frame(height: 44)
                .contentShape(.rect)
        }
        .buttonStyle(.plain)
        .accessibilityAddTraits(isOn ? .isSelected : [])
        .controllerAccessibilityActionTarget(id: "pad-input.\(id)", label: padPieceName(id)) { tap(id) }
    }
}

struct PadInputLabel: View {
    let id: String
    private static let symbols = [
        "up": "arrowtriangle.up.fill", "down": "arrowtriangle.down.fill",
        "left": "arrowtriangle.left.fill", "right": "arrowtriangle.right.fill",
        "cross": "xmark", "circle": "circle", "square": "square", "triangle": "triangle",
    ]

    var body: some View {
        if let symbol = Self.symbols[id] {
            Image(systemName: symbol).fontWeight(.bold).accessibilityLabel(padPieceName(id))
        } else {
            Text(padPieceName(id)).font(.footnote.bold()).lineLimit(1).minimumScaleFactor(0.6)
        }
    }
}

/// Drag it where the stick should be. Letting go near the middle centres it.
struct PadStickPicker: View {
    /// X and Y, a byte each.
    let value: UInt16
    let label: String
    let onChange: (UInt16) -> Void
    @State private var dragged: UInt16?
    private static let centred: UInt16 = 0x7f7f
    private static let size: CGFloat = 84

    var body: some View {
        let offset = Self.offset(dragged ?? value)
        Circle().fill(.quaternary)
            .overlay {
                Circle().fill(value == Self.centred && dragged == nil ? AnyShapeStyle(.secondary) : AnyShapeStyle(.tint))
                    .frame(width: 34, height: 34)
                    .offset(x: offset.width * Self.size / 2, y: offset.height * Self.size / 2)
            }
            .frame(width: Self.size, height: Self.size)
            .contentShape(.circle)
            .gesture(
                DragGesture(minimumDistance: 0)
                    .onChanged { dragged = Self.value(at: $0.location) }
                    .onEnded {
                        dragged = nil
                        onChange(Self.value(at: $0.location))
                    }
            )
            .accessibilityElement(children: .ignore)
            .accessibilityLabel(label)
            .accessibilityValue(Text(Self.arrow(value) ?? SettingsStore.shared.localized("Centered")))
            .accessibilityAdjustableAction { turn($0 == .increment ? 1 : -1) }
    }

    /// Centred, then the eight directions clockwise from up.
    func turn(_ step: Int) {
        let now = Self.direction(value).map { $0 + 1 } ?? 0
        let next = (now + step + 9) % 9
        guard next > 0 else { return onChange(Self.centred) }
        let angle = Double(next - 1) * .pi / 4
        onChange(Self.packed(x: sin(angle), y: -cos(angle)))
    }

    static func arrow(_ value: UInt16) -> String? { direction(value).map { ["↑", "↗", "→", "↘", "↓", "↙", "←", "↖"][$0] } }

    private static func direction(_ value: UInt16) -> Int? {
        guard value != centred else { return nil }
        let point = offset(value)
        return (Int((atan2(point.width, -point.height) / (.pi / 4)).rounded()) + 8) % 8
    }

    private static func offset(_ value: UInt16) -> CGSize {
        CGSize(width: (Double(value & 0xff) - 127) / 128, height: (Double(value >> 8) - 127) / 128)
    }

    private static func value(at point: CGPoint) -> UInt16 {
        let x = point.x / (size / 2) - 1, y = point.y / (size / 2) - 1, length = hypot(x, y)
        guard length > 0.25 else { return centred }
        return packed(x: x / max(length, 1), y: y / max(length, 1))
    }

    private static func packed(x: Double, y: Double) -> UInt16 {
        func byte(_ v: Double) -> UInt16 { UInt16(min(max(127 + (v * 128).rounded(), 0), 255)) }
        return byte(x) | byte(y) << 8
    }
}
