// SettingsSearchView.swift — the search field and the results in the main Settings list
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct SettingsSearchField: View {
    static let controllerID = "settings.root.search"

    @Binding var query: String
    @State private var settings = SettingsStore.shared
    @State private var showsKeyboard = false
    @Environment(\.menuControllerInputRouter) private var controllerInput
    @Environment(\.uiContentTextColour) private var textColour

    var body: some View {
        HStack(spacing: 10) {
            Image(systemName: "magnifyingglass")
                .opacity(SettingsCardBackground.quietText)
                .accessibilityHidden(true)
            // A controller can't type into the field, so it types on OrbitKeys.
            if controllerInput?.isControllerNavigationEnabled == true {
                Button {
                    showsKeyboard = true
                } label: {
                    Text(query.isEmpty ? settings.localized("Search Settings") : query)
                        .frame(maxWidth: .infinity, alignment: .leading)
                        .contentShape(Rectangle().inset(by: -12))
                }
                .buttonStyle(.plain)
            } else {
                TextField(
                    settings.localized("Search Settings"),
                    text: $query,
                    prompt: Text(verbatim: "")
                )
                // The field's own prompt stays at the left in Arabic.
                .overlay(alignment: .leading) {
                    if query.isEmpty {
                        Text(settings.localized("Search Settings"))
                            .foregroundStyle(textColour.opacity(SettingsCardBackground.quietText))
                            .allowsHitTesting(false)
                            .accessibilityHidden(true)
                    }
                }
                .autocorrectionDisabled()
                .textInputAutocapitalization(.never)
                .submitLabel(.search)
            }
            if !query.isEmpty {
                Button {
                    query = ""
                } label: {
                    Image(systemName: "xmark.circle.fill")
                        .contentShape(Rectangle().inset(by: -12))
                }
                .buttonStyle(.borderless)
                .accessibilityLabel(settings.localized("Clear"))
            }
        }
        .controllerAccessibilityActionTarget(
            id: Self.controllerID,
            label: settings.localized("Search Settings")
        ) {
            showsKeyboard = true
        }
        .fullScreenCover(isPresented: $showsKeyboard) {
            OrbitKeysKeyboardView(
                title: settings.localized("Search Settings"),
                initialText: query,
                startsInNormalKeyboard: true,
                onCommit: { text in
                    query = text
                    showsKeyboard = false
                },
                onCancel: { showsKeyboard = false }
            )
            .presentationBackground(.clear)
            .appStatusBarHidden()
        }
    }
}

struct SettingsSearchResults: View {
    let results: [SettingsSearchEntry]

    static func controllerID(_ index: Int) -> String { "settings.search.\(index)" }

    var body: some View {
        SettingsGroup {
            if results.isEmpty {
                SettingsNote("No settings match that search.")
            }
            ForEach(results.indices, id: \.self) { index in
                let entry = results[index]
                SettingsLink(
                    entry.pane,
                    id: Self.controllerID(index),
                    title: entry.title,
                    line: entry.row.isEmpty ? nil : location(of: entry.pane),
                    row: entry.row.isEmpty ? nil : entry.row,
                    icon: entry.pane.icon
                )
            }
        }
    }

    private func location(of pane: SettingsPane) -> String {
        [pane.parent, pane]
            .compactMap { $0.map { SettingsStore.shared.localized($0.title) } }
            .joined(separator: " › ")
    }
}
