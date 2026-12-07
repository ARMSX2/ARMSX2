// SettingsNavigator.swift — jumps to a settings row and opens the focused row's info text
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

@MainActor
@Observable
final class SettingsNavigator {
    static let shared = SettingsNavigator()

    /// The row a page scrolls to and lights up.
    private(set) var target: String?
    @ObservationIgnored private var clearTask: Task<Void, Never>?
    @ObservationIgnored private var focusedInfo: (owner: UUID, title: String, text: String)?

    func jump(to row: String) {
        target = row
        clearTask?.cancel()
        clearTask = Task {
            try? await Task.sleep(for: .seconds(2))
            guard !Task.isCancelled else { return }
            target = nil
        }
    }

    /// For a screen's `onContextMenu`. Only one row has the focus, so its id is not needed.
    func showFocusedInfo(_ id: String) -> Bool {
        guard let focusedInfo else { return false }
        showInfo(focusedInfo.title, focusedInfo.text)
        return true
    }

    func showInfo(_ title: String, _ text: String) {
        let settings = SettingsStore.shared
        ControllerPrompt.shared.ask(
            settings.localized(title), message: settings.localized(text), actions: [.ok]
        )
    }

    /// A row that loses the focus may report it after the next row has it, so it only clears its own.
    func setInfoFocus(_ isFocused: Bool, owner: UUID, title: String, text: String) {
        if isFocused {
            focusedInfo = (owner, title, text)
        } else if focusedInfo?.owner == owner {
            focusedInfo = nil
        }
    }
}

private struct OpenSettingsPaneKey: EnvironmentKey {
    static let defaultValue: @MainActor (SettingsPane, String?) -> Void = { _, _ in }
}

extension EnvironmentValues {
    /// Opens a page of the Settings tab, at one row if given. Does nothing outside that tab.
    var openSettingsPane: @MainActor (SettingsPane, String?) -> Void {
        get { self[OpenSettingsPaneKey.self] }
        set { self[OpenSettingsPaneKey.self] = newValue }
    }
}
