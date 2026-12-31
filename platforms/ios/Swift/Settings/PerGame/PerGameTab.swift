// PerGameTab.swift — Container for a per-game settings tab.
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct PerGameTab<Content: View>: View {
    let page: PerGameSettingsCategory
    let draft: PerGameSettingsDraft
    @ViewBuilder let content: () -> Content
#if ARMSX2_PS2_MODE
    @Environment(\.ps2Collector) private var ps2Collector
#endif

    var body: some View {
#if ARMSX2_PS2_MODE
        if ps2Collector != nil {
            // A Form makes only the rows on screen; PS2 Mode needs every one.
            VStack(alignment: .leading) {
                PerGamePageStatus(page: page, draft: draft)
                content()
            }
        } else {
            form
        }
#else
        form
#endif
    }

    private var form: some View {
        Form {
            PerGamePageStatus(page: page, draft: draft)
            content()
        }
        .perGameRightStickScroll()
        .scrollContentBackground(.hidden)
        .background(Color.clear)
        .navigationTitle(SettingsStore.shared.localized(page.titleKey))
        .navigationBarTitleDisplayMode(.inline)
        .toolbarBackground(.hidden, for: .navigationBar)
    }
}

/// Takes no room unless something stops the player from saving. General also shows the result of a save.
struct PerGamePageStatus: View {
    let page: PerGameSettingsCategory
    let draft: PerGameSettingsDraft

    var body: some View {
        if !draft.hasGameSettingsIdentity {
            PerGameGroup {
                PerGameNote("Start this game once before saving its settings.", warning: true)
            }
        } else if let statusMessage = draft.statusMessage, page == .general || draft.hasPendingChanges {
            PerGameGroup {
                PerGameNote(statusMessage, warning: draft.hasPendingChanges)
            }
        }
    }
}

/// The panel sits over a running game and has to stay compact, so it does not use the cards and
/// two-line rows of the Settings tab.
struct PerGameGroup<Content: View>: View {
    private let title: String?
    private let note: String?
    private let content: () -> Content

    init(_ title: String? = nil, note: String? = nil, @ViewBuilder content: @escaping () -> Content) {
        self.title = title
        self.note = note
        self.content = content
    }

    var body: some View {
        Section {
            content().environment(\.controllerFocusOutset, SettingsCardBackground.focusOutset)
            if let note { PerGameNote(note) }
        } header: {
            if let title {
                Text(SettingsStore.shared.localized(title))
#if ARMSX2_PS2_MODE
                    .ps2Line(SettingsStore.shared.localized(title), style: .heading)
#endif
            }
        }
    }
}

struct PerGameNote: View {
    private let text: String
    private let warning: Bool
    @Environment(\.panelSmallPrintStyle) private var smallPrintStyle

    init(_ text: String, warning: Bool = false) {
        self.text = text
        self.warning = warning
    }

    var body: some View {
        Text(SettingsStore.shared.localized(text))
            .font(.caption)
            .foregroundStyle(warning ? AnyShapeStyle(OverlayTheme.warm) : smallPrintStyle)
#if ARMSX2_PS2_MODE
            .ps2Line(SettingsStore.shared.localized(text), style: .dim)
#endif
    }
}

struct PerGameButton: View {
    private let title: String
    private let id: String
    private let icon: String?
    private let role: ButtonRole?
    private let action: () -> Void
    @Environment(\.isEnabled) private var isEnabled

    init(_ title: String, id: String, icon: String? = nil, role: ButtonRole? = nil, action: @escaping () -> Void) {
        self.title = title
        self.id = id
        self.icon = icon
        self.role = role
        self.action = action
    }

    var body: some View {
        let label = SettingsStore.shared.localized(title)
        Button(role: role, action: action) {
            if let icon, role == .destructive {
                Label {
                    Text(label).criticalRowText()
                } icon: {
                    Image(systemName: icon).criticalRowIcon()
                }
                .opacity(isEnabled ? 1 : 0.5)
            } else if let icon {
                Label(label, systemImage: icon)
            } else {
                Text(label)
            }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .controllerAccessibilityActionTarget(id: id, label: label, action: action)
    }
}

struct PerGameToggle: View {
    private let title: String
    private let id: String
    @Binding private var isOn: Bool
    private let info: String?

    init(_ title: String, id: String, isOn: Binding<Bool>, info: String? = nil) {
        self.title = title
        self.id = id
        self._isOn = isOn
        self.info = info ?? SettingsHelp.info(title)
    }

    var body: some View {
        let label = SettingsStore.shared.localized(title)
        HStack(spacing: 4) {
            Toggle(label, isOn: $isOn)
            SettingsInfoButton(title: title, text: info)
        }
        .controllerAccessibilityToggleTarget(id: id, label: label, isOn: $isOn)
#if ARMSX2_PS2_MODE
        .ps2Details(nil, info)
#endif
    }
}

extension View {
    /// The right stick scrolls a per-game tab's Form, which every tab needs on its own.
    func perGameRightStickScroll() -> some View {
        modifier(PerGameRightStickScroll())
    }
}

private struct PerGameRightStickScroll: ViewModifier {
    @Environment(\.menuControllerInputRouter) private var controllerInput
    @Environment(\.controllerAccessibilityTargetsSuppressed)
    private var controllerTargetsSuppressed

    func body(content: Content) -> some View {
        content.background {
            // Keep the analog-scroll owner alive independently of lazy Form
            // cells. Its full-pane bounds let the local UIKit lookup resolve
            // this Form's scroll view without scanning the entire window.
            ControllerRightStickScrollTarget(
                controllerInput: controllerInput,
                axes: .vertical,
                priority: 220,
                isEnabled: !controllerTargetsSuppressed,
                searchesNearbyScrollViews: true
            )
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .allowsHitTesting(false)
        }
    }
}
