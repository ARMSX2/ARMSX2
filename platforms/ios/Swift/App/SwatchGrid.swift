// SwatchGrid.swift — a grid of small round choices, such as icons and colours
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct SwatchGrid<Value: Hashable, Label: View>: View {
    let values: [Value]
    var width: CGFloat = 44
    let isSelected: (Value) -> Bool
    let select: (Value) -> Void
    @ViewBuilder let label: (Value) -> Label

    var body: some View {
        LazyVGrid(columns: [GridItem(.adaptive(minimum: width))]) {
            ForEach(values, id: \.self) { value in
                Button {
                    select(value)
                } label: {
                    label(value)
                        .frame(width: width, height: 44)
                        .overlay {
                            if isSelected(value) { Capsule().strokeBorder(.primary, lineWidth: 2) }
                        }
                        .contentShape(.capsule)
                }
                .buttonStyle(.plain)
                .accessibilityAddTraits(isSelected(value) ? .isSelected : [])
            }
        }
    }
}

/// An icon to choose. VoiceOver would read the symbol's own name, such as "Love" for a heart.
struct SwatchIcon: View {
    let symbol: String

    private static let names = [
        "folder.fill": "Folder", "gamecontroller.fill": "Gamepad", "star.fill": "Star", "heart.fill": "Heart",
        "bolt.fill": "Lightning", "flame.fill": "Flame", "trophy.fill": "Trophy", "flag.checkered": "Finish Flag",
        "car.fill": "Car", "moon.stars.fill": "Moon", "play.fill": "Play", "scope": "Crosshair", "target": "Target",
        "burst.fill": "Burst", "shield.fill": "Shield", "flag.fill": "Flag", "figure.run": "Runner",
        "hare.fill": "Rabbit", "wand.and.stars": "Magic Wand", "repeat": "Repeat",
    ]

    static func name(_ symbol: String) -> String { SettingsStore.shared.localized(names[symbol] ?? symbol) }

    var body: some View {
        Image(systemName: symbol)
            .font(.title3)
            .accessibilityLabel(Self.name(symbol))
    }
}
