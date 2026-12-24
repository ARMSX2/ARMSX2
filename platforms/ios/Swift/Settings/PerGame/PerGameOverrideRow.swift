// PerGameOverrideRow.swift — the one-line menu row and the change count of the per-game panel
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

/// A menu that starts with "Same", which follows the setting for all games. Not a native Picker:
/// that one wraps a long value, and the panel has to stay compact over a running game.
struct PerGamePicker<Value: Hashable>: View {
    private let title: String
    private let id: String
    @Binding private var selection: Value
    private let same: Value
    private let global: Value
    private let globalTitle: String?
    private let options: [(id: Value, title: String)]
    private let info: String?
    @Environment(\.isEnabled) private var isEnabled
    @Environment(\.dynamicTypeSize) private var dynamicTypeSize
    @Environment(\.uiAccentColour) private var accentColour

    init(
        _ title: String,
        id: String,
        selection: Binding<Value>,
        same: Value,
        global: Value,
        globalTitle: String? = nil,
        options: [(id: Value, title: String)],
        info: String? = nil
    ) {
        self.title = title
        self.id = id
        self._selection = selection
        self.same = same
        self.global = global
        self.globalTitle = globalTitle
        self.options = options
        self.info = info ?? SettingsHelp.info(title)
    }

    var body: some View {
        let settings = SettingsStore.shared
        let choices = localizedChoices
        let value = choices.first { $0.id == selection }?.title ?? ""
        let allGames = selection == same ? nil : PerGameText.allGames(globalName)
        let layout = dynamicTypeSize.isAccessibilitySize
            ? AnyLayout(VStackLayout(alignment: .leading, spacing: 4))
            : AnyLayout(HStackLayout(spacing: 10))
        HStack(spacing: 4) {
            layout {
                Text(settings.localized(title))
                if !dynamicTypeSize.isAccessibilitySize { Spacer(minLength: 0) }
                HStack(spacing: 4) {
                    ViewThatFits(in: .horizontal) {
                        if let allGames {
                            HStack(spacing: 8) {
                                Text(allGames)
                                    .font(.footnote)
                                    .foregroundStyle(.secondary)
                                Text(value).foregroundStyle(accentColour)
                            }
                            .lineLimit(1)
                        }
                        VStack(alignment: dynamicTypeSize.isAccessibilitySize ? .leading : .trailing, spacing: 2) {
                            Text(value)
                                .foregroundStyle(accentColour)
                                .minimumScaleFactor(0.75)
                            if let allGames {
                                Text(allGames)
                                    .font(.footnote)
                                    .foregroundStyle(.secondary)
                            }
                        }
                        .lineLimit(1)
                    }
                    Image(systemName: "chevron.up.chevron.down")
                        .font(.footnote)
                        .foregroundStyle(accentColour)
                }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
            .opacity(isEnabled ? 1 : 0.4)
            .accessibilityHidden(true)
            // The whole row opens the menu, as a native picker row does.
            .overlay {
                Menu {
                    Picker(settings.localized(title), selection: $selection) {
                        ForEach(choices, id: \.id) { choice in
                            Text(choice.title).tag(choice.id)
                        }
                    }
                    .pickerStyle(.inline)
                    .labelsHidden()
                } label: {
                    Color.clear
                        .frame(maxWidth: .infinity, maxHeight: .infinity)
                        .contentShape(Rectangle())
                }
                .padding(.vertical, -10)
                .accessibilityLabel(settings.localized(title))
                .accessibilityValue([value, allGames].compactMap { $0 }.joined(separator: ", "))
            }
            // Beside the menu, not on it: the menu covers the rest of the row.
            SettingsInfoButton(title: title, text: info)
        }
        .controllerAccessibilityOptionsPickerTarget(
            id: id,
            label: settings.localized(title),
            selection: $selection,
            options: choices
        )
    }

    private var localizedChoices: [(id: Value, title: String)] {
        var choices = [(id: same, title: PerGameText.same(globalName))]
        choices += options.map { (id: $0.id, title: SettingsStore.shared.localized($0.title)) }
        // A hand-edited file can hold a value the menu does not offer, and must not show as blank.
        if !choices.contains(where: { $0.id == selection }) {
            choices.append((id: selection, title: "\(selection)"))
        }
        return choices
    }

    private var globalName: String {
        SettingsStore.shared.localized(
            globalTitle ?? options.first { $0.id == global }?.title ?? "\(global)"
        )
    }
}

extension PerGamePicker where Value == Int {
    init(
        _ title: String,
        id: String,
        selection: Binding<Int>,
        global: Int,
        options: [(id: Int, title: String)],
        info: String? = nil
    ) {
        self.init(title, id: id, selection: selection, same: SettingsOptions.useGlobalID, global: global,
                  options: options, info: info)
    }

    init(
        _ title: String,
        id: String,
        selection: Binding<Int>,
        isOn global: Bool,
        options: [(id: Int, title: String)] = [(0, "Off"), (1, "On")],
        info: String? = nil
    ) {
        self.init(title, id: id, selection: selection, global: global ? 1 : 0, options: options, info: info)
    }
}

@MainActor
enum PerGameText {
    static func same(_ value: String) -> String {
        String(format: SettingsStore.shared.localized("Same (%@)"), short(value))
    }

    static func allGames(_ value: String) -> String {
        String(format: SettingsStore.shared.localized("All games: %@"), short(value))
    }

    /// "1x Native (512x448)" does not fit beside the title.
    private static func short(_ value: String) -> String {
        guard value.hasSuffix(")"), let end = value.range(of: " (", options: .backwards) else { return value }
        return String(value[..<end.lowerBound])
    }
}

/// How many settings on a page are the game's own. Shows nothing for none.
struct PerGameChangeCount: View {
    let count: Int

    var body: some View {
        if count > 0 {
            Text("\(count)")
                .font(.footnote.monospacedDigit())
                .foregroundStyle(.secondary)
                .accessibilityLabel(String(format: SettingsStore.shared.localized("%d changed"), count))
        }
    }
}
