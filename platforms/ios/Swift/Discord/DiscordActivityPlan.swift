// DiscordActivityPlan.swift — what ARMSX2 shows on Discord and how a friend's status reads back
// SPDX-License-Identifier: GPL-3.0+

import Foundation

struct DiscordGame: Equatable {
    var serial: String
    var title: String
    var started: Date
}

struct DiscordActivity: Equatable {
    var serial: String
    var title: String
    var coverURL: String
    var richPresence: String
    var showGame: Bool
    var startSeconds: Int64
}

/// What a sign-in or a refresh hands back. `expiresAt` is Unix seconds.
struct DiscordLogin: Codable, Equatable {
    var access: String
    var refresh: String
    var expiresAt: Int64
}

/// A Discord friend with ARMSX2 open, on iOS or Android. An empty game means the library.
struct DiscordFriend: Equatable {
    var name: String
    var game: String
    var serial: String
    var avatarURL: String
    var inLibrary: Bool { game.isEmpty && serial.isEmpty }
}

enum DiscordActivityPlan {
    static let richPresenceLimit = 126  // Discord cuts a longer status line mid-word.

    /// The default cover source, as Android publishes; a user's own template can point anywhere.
    static func coverURL(serial: String) -> String {
        serial.isEmpty ? "" : "https://raw.githubusercontent.com/xlenore/ps2-covers/main/covers/default/\(serial).jpg"
    }

    /// Nil means clear: out of sight nothing is shown.
    static func wanted(foreground: Bool, game: DiscordGame?, richPresence: String, showGame: Bool) -> DiscordActivity? {
        guard foreground else { return nil }
        guard let game else {
            return DiscordActivity(serial: "", title: "", coverURL: "", richPresence: "", showGame: showGame, startSeconds: 0)
        }
        return DiscordActivity(serial: game.serial, title: game.title, coverURL: coverURL(serial: game.serial),
                               richPresence: richPresence, showGame: showGame,
                               startSeconds: Int64(game.started.timeIntervalSince1970))
    }

    /// Android's RetroAchievements line, measured in UTF-16 as Kotlin does; when too long, only the count and mode stay.
    static func richPresenceLine(presence: String, unlocked: Int, total: Int, hardcore: Bool) -> String {
        let badge = total > 0 ? "\u{1F3C6} \(unlocked)/\(total)  ·  " + (hardcore ? "\u{1F534} Hardcore" : "\u{1F535} Casual") : ""
        var line = [presence.trimmingCharacters(in: .whitespacesAndNewlines), badge].filter { !$0.isEmpty }
            .joined(separator: "  ·  ")
        if line.utf16.count <= richPresenceLimit { return line }
        if !badge.isEmpty { return badge }
        while line.utf16.count > richPresenceLimit { line.removeLast() }
        return line
    }

    /// The same game booting again, such as a reset, keeps the clock running.
    static func started(serial: String, title: String, previous: DiscordGame?, at now: Date) -> DiscordGame {
        if let previous, previous.serial == serial, previous.title == title { return previous }
        return DiscordGame(serial: serial, title: title, started: now)
    }

    /// The bridge's list: records split by \u{1E}, fields by \u{1F} (name, game, serial, avatar).
    static func friends(_ text: String) -> [DiscordFriend] {
        text.split(separator: "\u{1E}", omittingEmptySubsequences: true).compactMap { record in
            let fields = record.split(separator: "\u{1F}", omittingEmptySubsequences: false).map(String.init)
            guard fields.count == 4, !fields[0].isEmpty else { return nil }
            return DiscordFriend(name: fields[0], game: fields[1], serial: fields[2], avatarURL: fields[3])
        }
    }

    static func arrivals(in current: [DiscordFriend], since before: [DiscordFriend]) -> [DiscordFriend] {
        let known = Set(before.map(\.name))
        return current.filter { !known.contains($0.name) }
    }

    static func login(_ text: String) -> DiscordLogin? {
        let fields = text.split(separator: "\u{1F}", omittingEmptySubsequences: false).map(String.init)
        guard fields.count == 3, !fields[0].isEmpty, let expiresAt = Int64(fields[2]) else { return nil }
        return DiscordLogin(access: fields[0], refresh: fields[1], expiresAt: expiresAt)
    }

    static func me(_ text: String) -> (name: String, avatarURL: String)? {
        let fields = text.split(separator: "\u{1F}", omittingEmptySubsequences: false).map(String.init)
        guard fields.count == 2, !fields[0].isEmpty else { return nil }
        return (fields[0], fields[1])
    }
}
