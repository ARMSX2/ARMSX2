// CheatsFeedbackRow.swift — The Cheats & Patches panel's message, at the top or beside the button it answers
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct CheatsFeedbackRow: View {
    let controllerInput: MenuControllerInputRouter?
    let controllerTarget: CheatsPatchesManagerView.ControllerTarget

    @State private var settings = SettingsStore.shared
    @State private var store = PatchStore.shared

    var body: some View {
        HStack(alignment: .top, spacing: 12) {
            Image(systemName: icon)
                .foregroundStyle(color)
                .accessibilityHidden(true)
            Text(store.lastMessage ?? "")
                .font(.callout)
                .fixedSize(horizontal: false, vertical: true)
            Spacer(minLength: 8)
            Button {
                store.dismissMessage()
            } label: {
                Image(systemName: "xmark.circle.fill")
                    .foregroundStyle(.secondary)
                    .modifier(cheatsControllerFocus(.dismissFeedback, controllerInput: controllerInput, controllerTarget: controllerTarget))
            }
            .buttonStyle(.plain)
            .accessibilityLabel(settings.localized("Dismiss message"))
        }
        .id(CheatsPatchesManagerView.ControllerTarget.dismissFeedback)
    }

    private var icon: String {
        switch store.lastMessageKind {
        case .information: return "info.circle.fill"
        case .success: return "checkmark.circle.fill"
        case .error: return "exclamationmark.triangle.fill"
        }
    }

    private var color: Color {
        switch store.lastMessageKind {
        case .information: return .secondary
        case .success: return .green
        case .error: return .red
        }
    }
}
