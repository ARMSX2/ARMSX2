// DiscordPresence.swift — Discord sign-in, the game shown in the status, and the friends who have ARMSX2 open
// SPDX-License-Identifier: GPL-3.0+

import Foundation
import Observation
import Security
import UIKit

struct DiscordAccount: Equatable {
    var name: String
    var avatarURL: String
}

@MainActor @Observable final class DiscordPresence {
    static let shared = DiscordPresence()

    enum Link: Equatable { case unavailable, signedOut, signingIn, connecting, connected }
    /// Why the last sign-in ended, shown on the Discord page until the next attempt.
    enum Notice: Equatable { case signInUnfinished, signInExpired, notSaved }

    private(set) var link: Link
    private(set) var account: DiscordAccount?
    private(set) var friends: [DiscordFriend] = []
    private(set) var notice: Notice?
    var showGame: Bool {
        didSet {
            Self.showGameSetting.write(showGame)
            apply()
        }
    }

    /// Says over the game that a friend started ARMSX2.
    var notifyInGame: Bool { didSet { Self.notifySetting.write(notifyInGame) } }
    static let friendArrived = Notification.Name("ARMSX2iOSDiscordFriendArrived")
    /// False until the first list after connecting: who was there already did not just arrive.
    private var knowsFriends = false

    private static let notifySetting = Setting<Bool>(
        section: "ARMSX2iOS/UI", key: "DiscordNotifyInGame", default: true, codec: .bool)
    private static let showGameSetting = Setting<Bool>(
        section: "ARMSX2iOS/UI", key: "DiscordShowGame", default: true, codec: .bool)
    private static let pumpInterval: TimeInterval = 0.05
    /// Long enough for the Discord app or the browser, as on Android.
    private static let signInWindow: TimeInterval = 5 * 60
    /// Polls short of connected before the client starts again, doubling while it keeps failing.
    private static let stuckPolls = 20
    private static let stuckPollsMax = 80
    /// Polls between RetroAchievements checks; Discord rate-limits presence updates.
    private static let richPresencePolls = 15
    /// Time a clear gets to go out before iOS suspends the app or the client stops.
    private static let flushTime: TimeInterval = 1.5

    private enum Sent: Equatable { case nothing, cleared, activity(DiscordActivity) }

    @ObservationIgnored private let bridge = DiscordBridge.shared
    /// Sign-in through the Discord app swaps the app delegate out and back; UIKit lets go of its own on the first swap.
    @ObservationIgnored private var appDelegate: UIApplicationDelegate?
    @ObservationIgnored private var started = false
    @ObservationIgnored private var foreground = true
    @ObservationIgnored private var game: DiscordGame?
    @ObservationIgnored private var richPresence = ""
    @ObservationIgnored private var sent = Sent.nothing
    @ObservationIgnored private var signInDeadline: Date?
    @ObservationIgnored private var waitingPolls = 0
    @ObservationIgnored private var stuckLimit = DiscordPresence.stuckPolls
    @ObservationIgnored private var polls = 0
    @ObservationIgnored private var pumpTimer: Timer?
    @ObservationIgnored private var pollTimer: Timer?
    @ObservationIgnored private var flushTask = UIBackgroundTaskIdentifier.invalid
    @ObservationIgnored private var flushGeneration = 0

    private init() {
        showGame = Self.showGameSetting.load()
        notifyInGame = Self.notifySetting.load()
        link = bridge == nil ? .unavailable : .signedOut
        guard bridge != nil else { return }
        appDelegate = UIApplication.shared.delegate
        let center = NotificationCenter.default
        center.addObserver(forName: UIApplication.didEnterBackgroundNotification, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated { DiscordPresence.shared.setForeground(false) }
        }
        center.addObserver(forName: UIApplication.willEnterForegroundNotification, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated { DiscordPresence.shared.setForeground(true) }
        }
        center.addObserver(forName: .ARMSX2iOSRuntimeMenuStateChanged, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated { DiscordPresence.shared.gameChanged() }
        }
        center.addObserver(forName: .ARMSX2iOSVMDidShutdown, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated { DiscordPresence.shared.gameStopped() }
        }
    }

    /// A saved sign-in reconnects at launch; calling it again does nothing.
    func launch() {
        guard bridge != nil, !started, link == .signedOut, let login = DiscordKeychain.load() else { return }
        link = .connecting
        begin(login)
    }

    func signIn() {
        guard let bridge, link == .signedOut || link == .signingIn else { return }
        // A sign-out still flushing, or a sign-in left unanswered in Discord, stops now.
        if started { end(.signedOut, notice: nil) }
        notice = nil
        link = .signingIn
        begin(nil)
        bridge.authorize()
        signInDeadline = Date().addingTimeInterval(Self.signInWindow)
    }

    func cancelSignIn() {
        guard link == .signingIn else { return }
        end(.signedOut, notice: nil)
    }

    /// The clear goes out before the client stops, so friends don't keep seeing the last game.
    func signOut() {
        guard let bridge, started else { return }
        DiscordKeychain.delete()
        bridge.clearActivity()
        sent = .cleared
        link = .signedOut
        account = nil
        friends = []
        DispatchQueue.main.asyncAfter(deadline: .now() + Self.flushTime) { [weak self] in
            guard let self, self.link == .signedOut, self.started else { return }
            self.end(.signedOut, notice: nil)
        }
    }

    /// Discord's sign-in callback. The SDK catches it in the app delegate, but scenes deliver URLs, so it is handed on.
    func handles(_ url: URL) -> Bool {
        guard bridge != nil, url.scheme?.lowercased().hasPrefix("discord-") == true else { return false }
        let app = UIApplication.shared
        _ = app.delegate?.application?(app, open: url, options: [:])
        return true
    }

    private func gameChanged() {
        let title = ARMSX2Bridge.currentGameTitle()
        guard !title.isEmpty else { return gameStopped() }
        let next = DiscordActivityPlan.started(serial: ARMSX2Bridge.currentTextureSerial(), title: title,
                                               previous: game, at: Date())
        guard next != game else { return }
        game = next
        richPresence = ""
        apply()
    }

    private func gameStopped() {
        guard game != nil else { return }
        game = nil
        richPresence = ""
        apply()
    }

    /// Out of sight the activity is cleared and the timers stop once the clear had time to go out.
    private func setForeground(_ visible: Bool) {
        guard visible != foreground else { return }
        foreground = visible
        flushGeneration += 1
        if visible {
            endFlush()
            if started { startTimers() }
            apply()
            return
        }
        apply()
        guard started else { return }
        let generation = flushGeneration
        flushTask = UIApplication.shared.beginBackgroundTask(withName: "armsx2-discord") { [weak self] in
            self?.stopTimers()
            self?.endFlush()
        }
        DispatchQueue.main.asyncAfter(deadline: .now() + Self.flushTime) { [weak self] in
            guard let self, generation == self.flushGeneration else { return }
            self.stopTimers()
            self.endFlush()
        }
    }

    private func begin(_ login: DiscordLogin?) {
        guard let bridge else { return }
        bridge.start(login)
        started = true
        knowsFriends = false
        sent = .nothing
        waitingPolls = 0
        if foreground { startTimers() }
        apply()
    }

    private func end(_ next: Link, notice: Notice?) {
        bridge?.stop()
        started = false
        stopTimers()
        endFlush()
        sent = .nothing
        signInDeadline = nil
        stuckLimit = Self.stuckPolls
        account = nil
        friends = []
        link = next
        self.notice = notice
    }

    private func apply() {
        guard let bridge, started, link != .signedOut else { return }
        if let want = DiscordActivityPlan.wanted(foreground: foreground, game: game, richPresence: richPresence,
                                                 showGame: showGame) {
            guard sent != .activity(want) else { return }
            bridge.setActivity(want)
            sent = .activity(want)
        } else {
            guard sent != .cleared else { return }
            bridge.clearActivity()
            sent = .cleared
        }
    }

    private func startTimers() {
        guard pumpTimer == nil else { return }
        let pump = Timer(timeInterval: Self.pumpInterval, repeats: true) { _ in
            MainActor.assumeIsolated { DiscordPresence.shared.bridge?.pump() }
        }
        let poll = Timer(timeInterval: 1, repeats: true) { _ in
            MainActor.assumeIsolated { DiscordPresence.shared.poll() }
        }
        // Common modes, so scrolling does not stall them.
        RunLoop.main.add(pump, forMode: .common)
        RunLoop.main.add(poll, forMode: .common)
        pumpTimer = pump
        pollTimer = poll
    }

    private func stopTimers() {
        saveFreshLogin()
        pumpTimer?.invalidate()
        pollTimer?.invalidate()
        pumpTimer = nil
        pollTimer = nil
    }

    private func endFlush() {
        guard flushTask != .invalid else { return }
        UIApplication.shared.endBackgroundTask(flushTask)
        flushTask = .invalid
    }

    private func saveFreshLogin() {
        guard let bridge, started, link != .signedOut,
              let login = DiscordActivityPlan.login(bridge.takeToken()) else { return }
        if !DiscordKeychain.save(login) { notice = .notSaved }
    }

    private func refreshRichPresence() {
        guard game != nil else { return }
        let state = ARMSX2Bridge.retroAchievementsState()
        func int(_ key: ARMSX2RAStateKey) -> Int { (state[key] as? NSNumber)?.intValue ?? 0 }
        let active = (state[.active] as? NSNumber)?.boolValue ?? false
        let hasPresence = (state[.hasRichPresence] as? NSNumber)?.boolValue ?? false
        let line = !active ? "" : DiscordActivityPlan.richPresenceLine(
            presence: hasPresence ? ((state[.richPresence] as? String) ?? "") : "",
            unlocked: int(.unlockedAchievements), total: int(.totalAchievements),
            hardcore: (state[.hardcoreActive] as? NSNumber)?.boolValue ?? false)
        guard line != richPresence else { return }
        richPresence = line
        apply()
    }

    private func poll() {
        guard let bridge, started, link != .signedOut else { return }
        saveFreshLogin()

        let error = bridge.error
        if error == "token expired" {
            DiscordKeychain.delete()
            end(.signedOut, notice: .signInExpired)
            return
        }

        if bridge.status == DiscordBridge.connected {
            waitingPolls = 0
            stuckLimit = Self.stuckPolls
            signInDeadline = nil
            // The bridge replays the activity on every Ready, so nothing goes out again here.
            if link != .connected { link = .connected }
            polls += 1
            if polls % Self.richPresencePolls == 0 { refreshRichPresence() }
            let me = DiscordActivityPlan.me(bridge.me).map { DiscordAccount(name: $0.name, avatarURL: $0.avatarURL) }
            if me != account { account = me }
            let current = DiscordActivityPlan.friends(bridge.friends)
#if ARMSX2_PS2_MODE
            if notifyInGame, knowsFriends {
                for friend in DiscordActivityPlan.arrivals(in: current, since: friends) {
                    NotificationCenter.default.post(name: Self.friendArrived, object: friend)
                }
            }
#endif
            knowsFriends = true
            if current != friends { friends = current }
            return
        }

        if link == .signingIn {
            if !error.isEmpty || (signInDeadline.map { Date() > $0 } ?? false) {
                DiscordKeychain.delete()
                end(.signedOut, notice: .signInUnfinished)
            }
            return
        }
        if link == .connected { link = .connecting }
        knowsFriends = false
        waitingPolls += 1
        // A refresh in flight replaces the saved sign-in, so only a hung one is cut short.
        let limit = bridge.status == DiscordBridge.refreshing ? Self.stuckPollsMax : stuckLimit
        if waitingPolls >= limit, let login = DiscordKeychain.load() {
            // The SDK sat on a dead or slow connection; a new client under the same sign-in repairs it.
            stuckLimit = min(stuckLimit * 2, Self.stuckPollsMax)
            waitingPolls = 0
            bridge.stop()
            started = false
            begin(login)
        }
    }
}

/// The Discord sign-in in this device's Keychain, never synced. A missing item reads as signed out.
private enum DiscordKeychain {
    private static var query: [String: Any] {
        [kSecClass as String: kSecClassGenericPassword, kSecAttrService as String: "armsx2.discord",
         kSecAttrAccount as String: "login"]
    }

    static func save(_ login: DiscordLogin) -> Bool {
        guard let data = try? JSONEncoder().encode(login) else { return false }
        var add = query
        add[kSecValueData as String] = data
        add[kSecAttrAccessible as String] = kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly
        var status = SecItemAdd(add as CFDictionary, nil)
        if status == errSecDuplicateItem {
            status = SecItemUpdate(query as CFDictionary, [kSecValueData as String: data] as CFDictionary)
        }
        return status == errSecSuccess
    }

    static func load() -> DiscordLogin? {
        var read = query
        read[kSecReturnData as String] = true
        read[kSecMatchLimit as String] = kSecMatchLimitOne
        var found: CFTypeRef?
        guard SecItemCopyMatching(read as CFDictionary, &found) == errSecSuccess, let data = found as? Data,
              let login = try? JSONDecoder().decode(DiscordLogin.self, from: data), !login.access.isEmpty else { return nil }
        return login
    }

    static func delete() {
        SecItemDelete(query as CFDictionary)
    }
}
