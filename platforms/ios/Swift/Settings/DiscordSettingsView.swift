// DiscordSettingsView.swift — Discord sign-in, the status switch and the friends who have ARMSX2 open
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct DiscordSettingsView: View {
    @State private var settings = SettingsStore.shared
    @State private var discord = DiscordPresence.shared
    @State private var confirmingSignOut = false

    private var signedIn: Bool { discord.link == .connecting || discord.link == .connected }

    private var controllerTargetOrder: [String] {
        switch discord.link {
        case .signingIn: return ["settings.discord.cancel"]
        case .unavailable, .signedOut: return ["settings.discord.sign-in"]
        case .connecting, .connected: return ["settings.discord.sign-out", "settings.discord.show-game"]
        }
    }

    private var noticeMessage: String? {
        switch discord.notice {
        case .signInUnfinished: return "Discord sign-in didn't finish. Try again."
        case .signInExpired: return "Your Discord sign-in ran out. Sign in again."
        case .notSaved: return "ARMSX2 couldn't save your Discord sign-in, so you'll need to sign in again next time."
        case nil: return nil
        }
    }

    var body: some View {
        SettingsForm(order: controllerTargetOrder) {
            if discord.link == .signingIn {
                SettingsGroup {
                    HStack(spacing: 12) {
                        ProgressView()
                        Text(settings.localized("Waiting for Discord..."))
                        Spacer(minLength: 0)
                    }
                    .accessibilityElement(children: .combine)
                    .settingsRowBackground()
                    SettingsButton("Cancel", id: "settings.discord.cancel", icon: "xmark") { discord.cancelSignIn() }
                }
            } else if !signedIn {
                SettingsGroup(note: noticeMessage) {
                    SettingsButton("Sign In with Discord",
                                   id: "settings.discord.sign-in", icon: "person.crop.circle",
                                   line: "Show your Discord friends what you're playing.",
                                   info: "Opens the Discord app, or the browser if it isn't installed. ARMSX2 keeps the sign-in on this device only.") {
                        discord.signIn()
                    }
                }
            } else {
                SettingsGroup("Account", note: noticeMessage) {
                    accountRow
                    SettingsButton("Sign Out", id: "settings.discord.sign-out", icon: "rectangle.portrait.and.arrow.right",
                                   info: "Clears your status and forgets the Discord sign-in on this device.",
                                   role: .destructive) {
                        confirmingSignOut = true
                    }
                }
                SettingsGroup("Status") {
                    SettingsToggle("Show the Game in My Status", id: "settings.discord.show-game",
                                   isOn: $discord.showGame,
                                   line: "When off, your status says Playing ARMSX2.",
                                   info: "Your Discord profile still shows the game. Nothing shows while ARMSX2 is in the background.",
                                   default: true)
#if ARMSX2_PS2_MODE
                    SettingsToggle("Notify me in game", id: "settings.discord.notify",
                                   isOn: $discord.notifyInGame,
                                   line: "Show a message over the game when a friend starts playing ARMSX2.",
                                   info: "Only for friends who start while you play, not for those who were already there.",
                                   default: true)
#endif
                }
                SettingsGroup("Friends in ARMSX2") {
                    if discord.friends.isEmpty {
                        SettingsNote(discord.link == .connected
                                     ? "None of your Discord friends have ARMSX2 open right now."
                                     : "Friends show here once ARMSX2 is connected to Discord.")
                    }
                    // Two friends can share a name and a default avatar, so rows are keyed by position.
                    ForEach(Array(discord.friends.enumerated()), id: \.offset) { _, friend in
                        friendRow(friend)
                    }
                }
            }
        }
        .navigationTitle(settings.localized("Discord"))
        .navigationBarTitleDisplayMode(.inline)
        .controllerPrompt(
            settings.localized("Sign out of Discord?"),
            isPresented: $confirmingSignOut,
            message: settings.localized("Your status stops showing ARMSX2 until you sign in again."),
            actions: [
                .cancel,
                .init(title: settings.localized("Sign Out"), isDestructive: true) { discord.signOut() },
            ]
        )
    }

    private var accountRow: some View {
        HStack(spacing: 12) {
            DiscordAvatar(url: discord.account?.avatarURL, size: 40)
            VStack(alignment: .leading, spacing: 2) {
                Text(verbatim: discord.account?.name ?? "Discord")
                HStack(spacing: 6) {
                    if discord.link == .connecting { ProgressView().controlSize(.small) }
                    Text(settings.localized(discord.link == .connected ? "Connected" : "Connecting..."))
                }
                .font(.footnote)
                .foregroundStyle(.secondary)
            }
            Spacer(minLength: 0)
        }
        .accessibilityElement(children: .combine)
        .settingsRowBackground()
#if ARMSX2_PS2_MODE
        .ps2Line(discord.account?.name ?? "Discord",
                 settings.localized(discord.link == .connected ? "Connected" : "Connecting..."))
#endif
    }

    private func friendRow(_ friend: DiscordFriend) -> some View {
        HStack(spacing: 12) {
            DiscordAvatar(url: friend.avatarURL, size: 32)
            Text(verbatim: friend.name)
                .lineLimit(1)
                .layoutPriority(1)
            Spacer(minLength: 8)
            Group {
                if friend.inLibrary {
                    Text(settings.localized("In the library"))
                } else {
                    Text(verbatim: friend.game.isEmpty ? friend.serial : friend.game)
                }
            }
            .font(.subheadline)
            .foregroundStyle(.secondary)
            .lineLimit(1)
        }
        .accessibilityElement(children: .combine)
        .settingsRowBackground()
#if ARMSX2_PS2_MODE
        .ps2Line(friend.name, friend.inLibrary ? settings.localized("In the library")
            : friend.game.isEmpty ? friend.serial : friend.game)
#endif
    }
}

/// A Discord avatar from its CDN, a plain circle until it loads.
private struct DiscordAvatar: View {
    let url: String?
    let size: CGFloat

    var body: some View {
        AsyncImage(url: url.flatMap(URL.init(string:))) { image in
            image.resizable().scaledToFill()
        } placeholder: {
            Circle().fill(.secondary.opacity(0.25))
        }
        .frame(width: size, height: size)
        .clipShape(Circle())
        .accessibilityHidden(true)
    }
}
