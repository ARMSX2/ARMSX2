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
