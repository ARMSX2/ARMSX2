// PS2Social.swift — Discord friends as PS2 Mode's lists
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation

/// Friends: the Discord sign-in, what the player's own status shows, and who has ARMSX2 open now, each
/// by their picture. It is the sign-in of the app's Discord page.
@MainActor
enum PS2Friends {
    private static var discord: DiscordPresence { .shared }

    static func node(_ controller: PS2Controller) -> PS2Node {
        let folder = PS2Folder(.rows) { [unowned controller] in
            let notes = notice.map { [PS2Node.line("friends.notice", $0, .dim)] } ?? []
            switch discord.link {
            // The folder is left out then.
            case .unavailable: return []
            case .signedOut, .signingIn:
                let about = discord.link == .signingIn ? ps2Text("Waiting for Discord...") : ps2Text("Show your Discord friends what you're playing.")
                return [
                    .line("friends.about", about, .dim),
                    PS2Node(key: "friends.signIn", title: ps2Text("Sign In with Discord"), kind: .action { discord.signIn() },
                            details: ps2Text("Opens the Discord app, or the browser if it isn't installed. ARMSX2 keeps the sign-in on this device only.")),
                ] + (discord.link == .signingIn ? [PS2Node(key: "friends.cancel", title: ps2Text("Cancel"), kind: .action { discord.cancelSignIn() })] : []) + notes
            case .connecting, .connected:
                return account(controller) + notes + [friends()]
            }
        }
        return PS2Node(key: "friends", title: ps2Text("Friends"), kind: .folder(folder))
    }

    private static var notice: String? {
        switch discord.notice {
        case .signInUnfinished: ps2Text("Discord sign-in didn't finish. Try again.")
        case .signInExpired: ps2Text("Your Discord sign-in ran out. Sign in again.")
        case .notSaved: ps2Text("ARMSX2 couldn't save your Discord sign-in, so you'll need to sign in again next time.")
        case nil: nil
        }
    }

    private static func account(_ controller: PS2Controller) -> [PS2Node] {
        [
            PS2Node(key: "friends.me", title: discord.account?.name ?? ps2Text("Discord"), kind: .action {},
                    value: { ps2Text(discord.link == .connected ? "Connected" : "Connecting...") }),
            PS2Node(key: "friends.signOut", title: ps2Text("Sign Out"), kind: .action { [unowned controller] in
                controller.ask("\(ps2Text("Sign out of Discord?"))\n\(ps2Text("Your status stops showing ARMSX2 until you sign in again."))") { discord.signOut() }
            }),
            PS2Node(key: "friends.showGame", title: ps2Text("Show the Game in My Status"),
                    kind: .setting(.toggle(get: { discord.showGame }, set: { discord.showGame = $0 })),
                    value: { ps2Text(discord.showGame ? "On" : "Off") },
                    details: "\(ps2Text("When off, your status says Playing ARMSX2.")) \(ps2Text("Your Discord profile still shows the game. Nothing shows while ARMSX2 is in the background."))"),
            PS2Node(key: "friends.notify", title: ps2Text("Notify me in game"),
                    kind: .setting(.toggle(get: { discord.notifyInGame }, set: { discord.notifyInGame = $0 })),
                    value: { ps2Text(discord.notifyInGame ? "On" : "Off") },
                    details: ps2Text("Show a message over the game when a friend starts playing ARMSX2.")),
        ]
    }

    private static func friends() -> PS2Node {
        guard !discord.friends.isEmpty else {
            return .line("friends.none", discord.link == .connected ? ps2Text("None of your Discord friends have ARMSX2 open right now.")
                : ps2Text("Friends show here once ARMSX2 is connected to Discord."), .dim)
        }
        let folder = PS2Folder(.grid) {
            let friends = discord.friends
            guard !friends.isEmpty else { return [.line("friends.none", ps2Text("None of your Discord friends have ARMSX2 open right now."))] }
            // Two friends can share a name and a picture, so the second of a name is numbered.
            return friends.enumerated().map { index, friend in
                page(friend, key: "friend:\(friend.name)#\(friends[..<index].filter { $0.name == friend.name }.count)")
            }
        }
        return PS2Node(key: "friends.playing", title: "\(ps2Text("Friends in ARMSX2")) (\(discord.friends.count))", kind: .folder(folder))
    }

    private static func page(_ friend: DiscordFriend, key: String) -> PS2Node {
        let picture = URL(string: friend.avatarURL).map(PS2Art.web)
        let cover = URL(string: DiscordActivityPlan.coverURL(serial: friend.serial)).map(PS2Art.web)
        let folder = PS2Folder(.text) {
            var lines = [PS2Node.line("friend.name", friend.name, .heading)]
            if let picture { lines.insert(.picture("friend.picture", picture), at: 0) }
            if friend.inLibrary { lines.append(.line("friend.game", ps2Text("In the library"))) }
            if !friend.game.isEmpty { lines.append(.line("friend.game", friend.game)) }
            if !friend.serial.isEmpty { lines.append(.line("friend.serial", friend.serial, .dim)) }
            if let cover { lines.append(.picture("friend.cover", cover)) }
            return lines
        }
        return PS2Node(key: key, title: friend.name, kind: .folder(folder), art: picture)
    }
}
#endif
