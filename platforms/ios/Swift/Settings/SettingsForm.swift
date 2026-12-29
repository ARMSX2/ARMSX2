// SettingsForm.swift — the page, card and text row every settings screen is built from
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct SettingsForm<Content: View>: View {
    private let order: [String]
    private let content: () -> Content
    private var navigator: SettingsNavigator { .shared }
    @Environment(\.usesPerGamePanelRows) private var usesPanelRows
#if ARMSX2_PS2_MODE
    @Environment(\.ps2Collector) private var ps2Collector
#endif

    /// `order` holds the controller ids of the visible rows, top to bottom. Leave it empty where
    /// the screen around the form owns the order, as the per-game panel does.
    init(order: [String] = [], @ViewBuilder content: @escaping () -> Content) {
        self.order = order
        self.content = content
    }

    var body: some View {
#if ARMSX2_PS2_MODE
        if ps2Collector != nil {
            // A Form makes only the rows on screen; PS2 Mode needs every one.
            VStack(alignment: .leading) { content() }
                .transformPreference(PS2SettingsRows.self) { [order] in $0.order = order }
        } else {
            page
        }
#else
        page
#endif
    }

    @ViewBuilder
    private var page: some View {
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
                .listRowSpacing(usesPanelRows ? nil : SettingsCardBackground.rowSpacing)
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

/// Rows that belong together, with an optional title above them.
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
#if ARMSX2_PS2_MODE
            .ps2Line(SettingsStore.shared.localized(title), style: .heading)
#endif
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
        HStack(alignment: .firstTextBaseline, spacing: 8) {
            if warning {
                Image(systemName: "exclamationmark.triangle.fill")
                    .foregroundStyle(.orange)
                    .accessibilityHidden(true)
            }
            Text(SettingsStore.shared.localized(text))
                .opacity(warning ? 1 : SettingsCardBackground.quietText)
        }
        .font(.footnote)
        .fixedSize(horizontal: false, vertical: true)
        .settingsRowBackground(isPlain: !warning)
#if ARMSX2_PS2_MODE
        .ps2Line(SettingsStore.shared.localized(text), style: .dim)
#endif
    }
}

@available(iOS 26.0, *)
private struct SettingsRowGlass: UIViewRepresentable {
    let isClear: Bool

    // UIKit glass, because the page's GlassEffectContainer would melt SwiftUI glass rows together.
    func makeUIView(context: Context) -> UIVisualEffectView {
        let view = UIVisualEffectView()
        view.cornerConfiguration = .corners(radius: .fixed(26))
        view.isUserInteractionEnabled = false
        return view
    }

    func updateUIView(_ view: UIVisualEffectView, context: Context) {
        guard context.coordinator.isClear != isClear else { return }
        context.coordinator.isClear = isClear
        view.effect = UIGlassEffect(style: isClear ? .clear : .regular)
    }

    func makeCoordinator() -> Coordinator { Coordinator() }

    final class Coordinator { var isClear: Bool? }
}

struct SettingsCardBackground: View {
    /// Keeps small text above 4.5:1 on a dark row, even over a white background.
    static let quietText = 0.82
    static let rowSpacing: CGFloat = 10
    static let focusOutset = CGSize(width: 12, height: 11)

    var rowID: String?
    /// Text without a setting gets no glass row of its own.
    var isPlain = false
    @Environment(\.clearLiquidGlassUIEnabled) private var clearGlass
    @Environment(\.accessibilityReduceTransparency) private var reduceTransparency
    @Environment(\.uiAccentColour) private var accentColour

    private var isTarget: Bool {
        rowID != nil && SettingsNavigator.shared.target == rowID
    }

    @ViewBuilder private var surface: some View {
        if reduceTransparency || SettingsStore.shared.appearance.darkSettingsRows {
            OverlayTheme.scrimBase.opacity(reduceTransparency ? 1 : 0.78)
        } else if isPlain {
            Color.clear
        } else if #available(iOS 26.0, *) {
            SettingsRowGlass(isClear: clearGlass)
        } else {
            Rectangle().fill(clearGlass ? .ultraThinMaterial : .regularMaterial)
        }
    }

    var body: some View {
        surface
            .overlay(accentColour.opacity(isTarget ? 0.3 : 0))
            .animation(.easeOut(duration: 0.3), value: isTarget)
    }
}

private struct SettingsRowBackground: ViewModifier {
    let rowID: String?
    let isPlain: Bool
    let isCapturing: Bool
    @Environment(\.usesPerGamePanelRows) private var usesPanelRows
    @Environment(\.settingsRowIsHalf) private var isHalf

    /// What the list gives its own rows.
    private static var halfRadius: CGFloat {
        if #available(iOS 26.0, *) { 26 } else { 10 }
    }

    func body(content: Content) -> some View {
        let content = content.environment(\.controllerFocusOutset, rowID == nil ? .zero : SettingsCardBackground.focusOutset)
        if isHalf {
            content
                .padding(.horizontal, 16)
                .padding(.vertical, 12)
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .background { SettingsCardBackground(rowID: rowID).clipShape(.rect(cornerRadius: Self.halfRadius)) }
        } else {
            content.listRowBackground(usesPanelRows && !isCapturing ? nil : ZStack {
                if !usesPanelRows { SettingsCardBackground(rowID: rowID, isPlain: isPlain) }
                Color.orange.opacity(isCapturing ? 0.25 : 0)
            })
        }
    }
}

private struct SettingsRowIsHalfKey: EnvironmentKey {
    static let defaultValue = false
}

private struct UsesPerGamePanelRowsKey: EnvironmentKey {
    static let defaultValue = false
}

extension EnvironmentValues {
    fileprivate var settingsRowIsHalf: Bool {
        get { self[SettingsRowIsHalfKey.self] }
        set { self[SettingsRowIsHalfKey.self] = newValue }
    }

    /// One game's panel keeps the system's joined rows, so more of them fit while playing.
    var usesPerGamePanelRows: Bool {
        get { self[UsesPerGamePanelRowsKey.self] }
        set { self[UsesPerGamePanelRowsKey.self] = newValue }
    }
}

extension View {
    /// `isCapturing` turns a button mapping row orange while it waits for a press.
    func settingsRowBackground(
        rowID: String? = nil, isPlain: Bool = false, isCapturing: Bool = false
    ) -> some View {
        modifier(SettingsRowBackground(rowID: rowID, isPlain: isPlain, isCapturing: isCapturing))
    }

    /// For a stack of rows that share one row of the list. Each draws its own card.
    func settingsRowsSideBySide() -> some View {
        environment(\.settingsRowIsHalf, true)
            .listRowInsets(EdgeInsets())
            .listRowBackground(Color.clear)
    }

    /// Row look for a Section that needs its own header. Everything else uses SettingsGroup.
    func settingsCardRows() -> some View {
        modifier(SettingsCardRows())
    }

    /// Keeps a page transparent above RootView's moving background.
    func settingsPageSurface() -> some View {
        scrollContentBackground(.hidden)
            .background(Color.clear)
            .clearNavigationContainerBackground()
            .toolbarBackground(.hidden, for: .navigationBar)
    }
}

private struct SettingsCardRows: ViewModifier {
    @Environment(\.accessibilityReduceTransparency) private var reduceTransparency
    @Environment(\.usesPerGamePanelRows) private var usesPanelRows

    func body(content: Content) -> some View {
        Group {
            if usesPanelRows {
                content
            } else if reduceTransparency || SettingsStore.shared.appearance.darkSettingsRows {
                content
                    .contextMenuPanelTextAppearance(text: .white)
                    .environment(\.colorScheme, .dark)
            } else {
                content
            }
        }
        .settingsRowBackground()
        .listRowSeparator(usesPanelRows ? .automatic : .hidden)
    }
}
