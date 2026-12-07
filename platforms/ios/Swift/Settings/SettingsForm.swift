// SettingsForm.swift — the page, card and text row every settings screen is built from
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct SettingsForm<Content: View>: View {
    private let order: [String]
    private let content: () -> Content
    private var navigator: SettingsNavigator { .shared }

    /// `order` holds the controller ids of the visible rows, top to bottom. Leave it empty where
    /// the screen around the form owns the order, as the per-game panel does.
    init(order: [String] = [], @ViewBuilder content: @escaping () -> Content) {
        self.order = order
        self.content = content
    }

    var body: some View {
        // Publishing an empty order would wipe the one the panel around this form declared.
        if order.isEmpty {
            form
        } else {
            form.controllerAccessibilityTargetOrder(order)
        }
    }

    private var form: some View {
        ScrollViewReader { proxy in
            Form(content: content)
                .scrollContentBackground(.hidden)
                .task(id: navigator.target) {
                    guard let target = navigator.target else { return }
                    proxy.scrollTo(
                        ControllerAccessibilityNavigationSession.explicitKey(target),
                        anchor: .center
                    )
                }
        }
    }
}

/// One dark card with an optional title above it.
struct SettingsGroup<Content: View>: View {
    private let title: String?
    private let note: String?
    private let content: () -> Content

    init(
        _ title: String? = nil,
        note: String? = nil,
        @ViewBuilder content: @escaping () -> Content
    ) {
        self.title = title
        self.note = note
        self.content = content
    }

    var body: some View {
        Section {
            Group {
                content()
                if let note { SettingsNote(note) }
            }
            .settingsCardRows()
        } header: {
            if let title { SettingsGroupTitle(title) }
        }
    }
}

struct SettingsGroupTitle: View {
    private let title: String
    @Environment(\.uiContentTextColour) private var colour

    init(_ title: String) { self.title = title }

    var body: some View {
        Text(SettingsStore.shared.localized(title))
            .font(.subheadline.weight(.semibold))
            .foregroundStyle(colour)
            .textCase(nil)
    }
}

struct SettingsNote: View {
    private let text: String
    private let warning: Bool

    init(_ text: String, warning: Bool = false) {
        self.text = text
        self.warning = warning
    }

    var body: some View {
        Text(SettingsStore.shared.localized(text))
            .font(.footnote)
            .foregroundStyle(warning ? AnyShapeStyle(Color.orange) : AnyShapeStyle(.primary))
            .opacity(warning ? 1 : SettingsCardBackground.quietText)
            .fixedSize(horizontal: false, vertical: true)
    }
}

struct SettingsCardBackground: View {
    /// Keeps small text above 4.5:1 on the card, even over a white background.
    static let quietText = 0.82

    var rowID: String?
    @Environment(\.accessibilityReduceTransparency) private var reduceTransparency
    @Environment(\.uiAccentColour) private var accentColour

    private var isTarget: Bool {
        rowID != nil && SettingsNavigator.shared.target == rowID
    }

    var body: some View {
        OverlayTheme.scrimBase
            .opacity(reduceTransparency ? 1 : 0.78)
            .overlay(accentColour.opacity(isTarget ? 0.3 : 0))
            .animation(.easeOut(duration: 0.3), value: isTarget)
    }
}

extension View {
    /// Card look for the rows of a Section that needs its own header. Everything else uses
    /// SettingsGroup. The header stays outside: it sits on the page, not on the dark card.
    func settingsCardRows() -> some View {
        contextMenuPanelTextAppearance()
            .environment(\.colorScheme, .dark)
            .listRowBackground(SettingsCardBackground())
            .listRowSeparatorTint(.white.opacity(0.18))
    }

    /// Keeps a page transparent above RootView's moving background.
    func settingsPageSurface() -> some View {
        scrollContentBackground(.hidden)
            .background(Color.clear)
            .clearNavigationContainerBackground()
            .toolbarBackground(.hidden, for: .navigationBar)
    }
}
