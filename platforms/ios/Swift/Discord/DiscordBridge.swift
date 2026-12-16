// DiscordBridge.swift — ARMSX2Discord.framework, loaded with dlopen so the app never links Discord's SDK
// SPDX-License-Identifier: GPL-3.0+

import Darwin
import Foundation

@MainActor
final class DiscordBridge {
    /// Nil in a build without the framework, which then has no Discord.
    static let shared: DiscordBridge? = DiscordBridge()

    private typealias VoidFn = @convention(c) () -> Void
    private typealias StringFn = @convention(c) () -> UnsafeMutablePointer<CChar>?
    private typealias StartFn = @convention(c) (UnsafePointer<CChar>?, UnsafePointer<CChar>?, Int64) -> Void
    private typealias StatusFn = @convention(c) () -> Int32
    private typealias ActivityFn = @convention(c) (UnsafePointer<CChar>?, UnsafePointer<CChar>?, UnsafePointer<CChar>?,
                                                   UnsafePointer<CChar>?, Int32, Int64) -> Void
    private typealias FreeFn = @convention(c) (UnsafeMutablePointer<CChar>?) -> Void

    static let refreshing = 2
    static let connected = 4

    private let startFn: StartFn
    private let authorizeFn: VoidFn
    private let takeTokenFn: StringFn
    private let statusFn: StatusFn
    private let errorFn: StringFn
    private let setActivityFn: ActivityFn
    private let clearActivityFn: VoidFn
    private let friendsFn: StringFn
    private let selfFn: StringFn
    private let freeFn: FreeFn
    private let pumpFn: VoidFn
    private let stopFn: VoidFn

    private init?() {
        guard let frameworks = Bundle.main.privateFrameworksPath,
              let handle = dlopen(frameworks + "/ARMSX2Discord.framework/ARMSX2Discord", RTLD_NOW | RTLD_LOCAL) else { return nil }
        func symbol<T>(_ name: String, _: T.Type) -> T? {
            dlsym(handle, name).map { unsafeBitCast($0, to: T.self) }
        }
        guard let start = symbol("armsx2_discord_start", StartFn.self),
              let authorize = symbol("armsx2_discord_authorize", VoidFn.self),
              let takeToken = symbol("armsx2_discord_take_token", StringFn.self),
              let status = symbol("armsx2_discord_status", StatusFn.self),
              let error = symbol("armsx2_discord_error", StringFn.self),
              let setActivity = symbol("armsx2_discord_set_activity", ActivityFn.self),
              let clearActivity = symbol("armsx2_discord_clear_activity", VoidFn.self),
              let friends = symbol("armsx2_discord_friends", StringFn.self),
              let me = symbol("armsx2_discord_self", StringFn.self),
              let free = symbol("armsx2_discord_free", FreeFn.self),
              let pump = symbol("armsx2_discord_pump", VoidFn.self),
              let stop = symbol("armsx2_discord_stop", VoidFn.self) else {
            dlclose(handle)
            return nil
        }
        startFn = start
        authorizeFn = authorize
        takeTokenFn = takeToken
        statusFn = status
        errorFn = error
        setActivityFn = setActivity
        clearActivityFn = clearActivity
        friendsFn = friends
        selfFn = me
        freeFn = free
        pumpFn = pump
        stopFn = stop
    }

    private func take(_ fn: StringFn) -> String {
        guard let text = fn() else { return "" }
        defer { freeFn(text) }
        return String(cString: text)
    }

    func start(_ login: DiscordLogin?) { startFn(login?.access ?? "", login?.refresh ?? "", login?.expiresAt ?? 0) }
    func authorize() { authorizeFn() }
    func takeToken() -> String { take(takeTokenFn) }
    var status: Int { Int(statusFn()) }
    var error: String { take(errorFn) }
    func setActivity(_ activity: DiscordActivity) {
        setActivityFn(activity.serial, activity.title, activity.coverURL, activity.richPresence,
                      activity.showGame ? 1 : 0, activity.startSeconds)
    }
    func clearActivity() { clearActivityFn() }
    var friends: String { take(friendsFn) }
    var me: String { take(selfFn) }
    func pump() { pumpFn() }
    func stop() { stopFn() }
}
