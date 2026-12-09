// SettingsRows.swift — the switch, menu, link and button rows of a settings card
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct SettingsToggle: View {
    private let title: String
    private let id: String
    @Binding private var isOn: Bool
    private let line: String?
    private let info: String?
    private let value: String?
    private let defaultValue: Bool?

    init(
        _ title: String,
        id: String,
        isOn: Binding<Bool>,
        line: String? = nil,
        info: String? = nil,
        value: String? = nil,
        default defaultValue: Bool? = nil
    ) {
        self.title = title
        self.id = id
        self._isOn = isOn
        self.line = line
        self.info = info ?? SettingsHelp.info(title)
        self.value = value
        self.defaultValue = defaultValue
    }

    var body: some View {
        let changed = defaultValue.map { $0 != isOn } ?? false
        HStack(spacing: 10) {
            SettingsRowText(title: title, line: line, changed: changed)
                .accessibilityHidden(true)
            Spacer(minLength: 0)
            SettingsInfoButton(title: title, text: info)
            if let value { SettingsRowValue(value) }
            Toggle(SettingsStore.shared.localized(title), isOn: $isOn)
                .toggleStyle(.switch)
                .labelsHidden()
                .accessibilityHint(SettingsRowText.hint(line: line, changed: changed))
        }
        .controllerAccessibilityToggleTarget(
            id: id, label: SettingsStore.shared.localized(title), isOn: $isOn
        )
        .settingsRowBackground(rowID: id)
    }
}

struct SettingsPicker<Value: Hashable>: View {
    private let title: String
    private let id: String
    @Binding private var selection: Value
    private let options: [(id: Value, title: String)]
    private let line: String?
    private let info: String?
    private let defaultValue: Value?
    @Environment(\.dynamicTypeSize) private var dynamicTypeSize

    init(
        _ title: String,
        id: String,
        selection: Binding<Value>,
        options: [(id: Value, title: String)],
        line: String? = nil,
        info: String? = nil,
        default defaultValue: Value? = nil
    ) {
        self.title = title
        self.id = id
        self._selection = selection
        self.options = options
        self.line = line
        self.info = info ?? SettingsHelp.info(title)
        self.defaultValue = defaultValue
    }

    var body: some View {
        let settings = SettingsStore.shared
        let changed = defaultValue.map { $0 != selection } ?? false
        let localizedOptions = options.map { (id: $0.id, title: settings.localized($0.title)) }
        let layout = dynamicTypeSize.isAccessibilitySize
            ? AnyLayout(VStackLayout(alignment: .leading, spacing: 4))
            : AnyLayout(HStackLayout(spacing: 10))
        layout {
            HStack(spacing: 10) {
                SettingsRowText(title: title, line: line, changed: changed)
                    .accessibilityHidden(true)
                Spacer(minLength: 0)
                SettingsInfoButton(title: title, text: info)
            }
            Picker(settings.localized(title), selection: $selection) {
                ForEach(localizedOptions, id: \.id) { option in
                    Text(option.title).tag(option.id)
                }
            }
            .pickerStyle(.menu)
            .settingsMenuTint()
            .labelsHidden()
            .accessibilityHint(SettingsRowText.hint(line: line, changed: changed))
        }
        .controllerAccessibilityOptionsPickerTarget(
            id: id,
            label: settings.localized(title),
            selection: $selection,
            options: localizedOptions
        )
        .settingsRowBackground(rowID: id)
    }
}

/// Opens another page of the Settings tab, at `row` if given.
struct SettingsLink: View {
    private let pane: SettingsPane
    private let id: String
    private let title: String
    private let line: String?
    private let value: String?
    private let row: String?
    private let icon: String?
    @Environment(\.openSettingsPane) private var openSettingsPane
    @Environment(\.uiAccentColour) private var accentColour

    init(
        _ pane: SettingsPane,
        id: String,
        title: String? = nil,
        line: String? = nil,
        value: String? = nil,
        row: String? = nil,
        icon: String? = nil
    ) {
        self.pane = pane
        self.id = id
        self.title = title ?? pane.title
        self.line = line
        self.value = value
        self.row = row
        self.icon = icon
    }

    var body: some View {
        Button(action: open) {
            HStack(spacing: 10) {
                if let icon {
                    Image(systemName: icon)
                        .foregroundStyle(accentColour)
                        .frame(width: 28)
                        .accessibilityHidden(true)
                }
                SettingsRowText(title: title, line: line)
                Spacer(minLength: 0)
                if let value { SettingsRowValue(value) }
                Image(systemName: "chevron.forward")
                    .font(.footnote.weight(.semibold))
                    .opacity(0.6)
                    .accessibilityHidden(true)
            }
            .contentShape(Rectangle().inset(by: SettingsRowText.tapMargin))
        }
        .buttonStyle(.plain)
        .controllerAccessibilityActionTarget(
            id: id, label: SettingsStore.shared.localized(title), action: open
        )
        .settingsRowBackground(rowID: id)
    }

    private func open() { openSettingsPane(pane, row) }
}

struct SettingsButton: View {
    private let title: String
    private let id: String
    private let icon: String?
    private let line: String?
    private let info: String?
    private let role: ButtonRole?
    private let action: () -> Void
    @Environment(\.uiCriticalTextColour) private var criticalColour
    @Environment(\.uiAccentColour) private var accentColour

    init(
        _ title: String,
        id: String,
        icon: String? = nil,
        line: String? = nil,
        info: String? = nil,
        role: ButtonRole? = nil,
        action: @escaping () -> Void
    ) {
        self.title = title
        self.id = id
        self.icon = icon
        self.line = line
        self.info = info ?? SettingsHelp.info(title)
        self.role = role
        self.action = action
    }

    var body: some View {
        let colour = role == .destructive ? criticalColour : accentColour
        HStack(spacing: 10) {
            Button(role: role, action: action) {
                HStack(spacing: 10) {
                    if let icon {
                        Image(systemName: icon).foregroundStyle(colour)
                    }
                    SettingsRowText(title: title, line: line, titleColour: colour)
                    Spacer(minLength: 0)
                }
                .contentShape(Rectangle().inset(by: SettingsRowText.tapMargin))
            }
            .buttonStyle(.plain)
            SettingsInfoButton(title: title, text: info)
        }
        .controllerAccessibilityActionTarget(
            id: id, label: SettingsStore.shared.localized(title), action: action
        )
        .settingsRowBackground(rowID: id)
    }
}

/// The left side of a row that has a control of its own.
struct SettingsLabel: View {
    private let title: String
    private let line: String?
    private let info: String?
    private let changed: Bool

    init(_ title: String, line: String? = nil, info: String? = nil, changed: Bool = false) {
        self.title = title
        self.line = line
        self.info = info ?? SettingsHelp.info(title)
        self.changed = changed
    }

    var body: some View {
        HStack(spacing: 10) {
            SettingsRowText(title: title, line: line, changed: changed)
            Spacer(minLength: 0)
            SettingsInfoButton(title: title, text: info)
        }
    }
}

private struct SettingsRowText: View {
    /// A plain button only takes taps on its label, this reaches the edge of the row.
    static let tapMargin: CGFloat = -12

    let title: String
    let line: String?
    var changed = false
    var titleColour: Color?
    @Environment(\.uiAccentColour) private var accentColour

    static func hint(line: String?, changed: Bool) -> String {
        [changed ? "Changed" : nil, line]
            .compactMap { $0.map(SettingsStore.shared.localized) }
            .joined(separator: ". ")
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 2) {
            HStack(spacing: 6) {
                if let titleColour {
                    Text(SettingsStore.shared.localized(title)).foregroundStyle(titleColour)
                } else {
                    Text(SettingsStore.shared.localized(title))
                }
                if changed {
                    Circle()
                        .fill(accentColour)
                        .frame(width: 7, height: 7)
                        .accessibilityElement()
                        .accessibilityLabel(SettingsStore.shared.localized("Changed"))
                }
            }
            if let line { SettingsRowLine(line) }
        }
        .multilineTextAlignment(.leading)
    }
}

struct SettingsRowLine: View {
    private let text: String

    init(_ text: String) { self.text = text }

    var body: some View {
        Text(SettingsStore.shared.localized(text))
            .font(.footnote)
            .opacity(SettingsCardBackground.quietText)
            .fixedSize(horizontal: false, vertical: true)
    }
}

private struct SettingsRowValue: View {
    private let text: String

    init(_ text: String) { self.text = text }

    var body: some View {
        Text(SettingsStore.shared.localized(text))
            .font(.callout)
            .opacity(SettingsCardBackground.quietText)
    }
}

/// Not a controller stop of its own: the focused row shows the pad's Square button here, and
/// Square opens the text through `SettingsNavigator.showFocusedInfo`.
struct SettingsInfoButton: View {
    let title: String
    let text: String?
    @State private var owner = UUID()
    @Environment(\.controllerAccessibilityTargetFocused) private var isFocused
    @Environment(\.menuControllerInputRouter) private var controllerInput
    @Environment(\.uiAccentColour) private var accentColour
    @Environment(\.uiContentTextColour) private var textColour

    var body: some View {
        if let text {
            Button {
                SettingsNavigator.shared.showInfo(title, text)
            } label: {
                Group {
                    if isFocused, controllerInput?.isControllerNavigationEnabled == true {
                        ControllerButtonGlyph(button: .square, tint: accentColour, symbolFont: .body)
                    } else {
                        Image(systemName: "info.circle")
                    }
                }
                .foregroundStyle(textColour)
                .frame(width: 32, height: 32)
                .contentShape(Rectangle().inset(by: -6))
            }
            .buttonStyle(.borderless)
            .accessibilityLabel(String(
                format: SettingsStore.shared.localized("About %@"),
                SettingsStore.shared.localized(title)
            ))
            .onChange(of: isFocused, initial: true) { _, focused in
                SettingsNavigator.shared.setInfoFocus(focused, owner: owner, title: title, text: text)
            }
            .onDisappear {
                SettingsNavigator.shared.setInfoFocus(false, owner: owner, title: title, text: text)
            }
        }
    }
}

struct SettingsRowDetails {
    var line: String?
    var info: String?
}

private struct SettingsRowDetailsKey: EnvironmentKey {
    static let defaultValue = SettingsRowDetails()
}

extension EnvironmentValues {
    /// What `settingsRow` hands to the NumberRow it wraps.
    var settingsRowDetails: SettingsRowDetails {
        get { self[SettingsRowDetailsKey.self] }
        set { self[SettingsRowDetailsKey.self] = newValue }
    }
}

extension View {
    /// Goes last on a NumberRow or a custom row. Only NumberRow draws `line` and `info`.
    func settingsRow(_ id: String, line: String? = nil, info: String? = nil) -> some View {
        environment(\.settingsRowDetails, SettingsRowDetails(line: line, info: info))
            .settingsRowBackground(rowID: id)
            .controllerAccessibilityTargetID(id)
    }
}

private struct SettingsMenuTint: ViewModifier {
    @Environment(\.uiContentTextColour) private var colour

    func body(content: Content) -> some View { content.tint(colour) }
}

extension View {
    /// Text colour for a menu's chosen value: the accent colour gets lost on clear glass.
    func settingsMenuTint() -> some View { modifier(SettingsMenuTint()) }
}
