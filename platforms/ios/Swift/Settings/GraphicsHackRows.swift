// GraphicsHackRows.swift — what the two graphics hack pages share
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

/// Touching a hack claims it, which is what stops the game database overwriting that
/// one on the next apply. Without this the row writes the INI and the database wins.
@MainActor
func claiming<T: Equatable>(_ key: String, _ value: Binding<T>) -> Binding<T> {
    Binding(
        get: { value.wrappedValue },
        set: { newValue in
            guard newValue != value.wrappedValue else { return }
            value.wrappedValue = newValue
            SettingsStore.shared.setGraphicsHackPinned(key, true)
        }
    )
}

/// One line under a row when what the game is running isn't what the row says, plus
/// the way back to the database value once the player has claimed it.
struct GraphicsHackNote: View {
    let key: String
    let shown: Int
    @State private var settings = SettingsStore.shared
    @State private var session = GameSession.shared

    init(_ key: String, shown: Int) {
        self.key = key
        self.shown = shown
    }

    static func rowID(_ key: String) -> String { "settings.graphics.hack.\(key)" }

    /// The controller ids of a hack row and of the button that can sit under it.
    @MainActor
    static func order(_ key: String) -> [String] {
        showsButton(key) ? [rowID(key), buttonID(key)] : [rowID(key)]
    }

    private static func buttonID(_ key: String) -> String { rowID(key) + ".database" }

    @MainActor
    private static func showsButton(_ key: String) -> Bool {
        guard let status = SettingsStore.shared.graphicsHack(key) else { return false }
        return status.reason != .noGame && status.pinned
    }

    var body: some View {
        if let status = settings.graphicsHack(key), status.effective != shown,
           let explanation = explanation(for: status.reason) {
            SettingsNote(explanation, warning: true)
        }
        if Self.showsButton(key) {
            SettingsButton("Use the game database value", id: Self.buttonID(key)) {
                // Reset first; the value write may pin again, so the unpin must come last.
                settings.resetGraphicsHackValue(key)
                settings.setGraphicsHackPinned(key, false)
            }
        }
    }

    private func explanation(for reason: SettingsStore.GraphicsHackReason) -> String? {
        switch reason {
        case .needsUpscaling:
            return "Ignored at 1x Internal Resolution."
        case .fromGameDatabase:
            guard let game = session.runningGameName else {
                return "The game database is setting this for this game."
            }
            return String(format: settings.localized("The game database is setting this for %@."), game)
        case .needsManualHacks:
            return "The automatic graphics fixes are in charge of this one."
        case .perGame:
            // This screen edits the global value, so the row can honestly disagree with
            // what the game is running. Change it in the game's own settings.
            return "This game has its own setting for this, and that is what it is using."
        case .applied, .noGame:
            return nil
        }
    }
}

extension View {
    /// The core re-snapshots after every apply and on a game change, since that is
    /// when the masks and the database have finished arguing.
    func refreshesGraphicsHackStatus() -> some View {
        onAppear { SettingsStore.shared.refreshGraphicsHackStatus() }
            .onReceive(NotificationCenter.default.publisher(for: .ARMSX2GraphicsHackStateChanged)) { _ in
                SettingsStore.shared.refreshGraphicsHackStatus()
            }
    }
}
