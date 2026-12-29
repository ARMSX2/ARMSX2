// RetroAchievementsSettingsView.swift — RetroAchievements account and status UI
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct RetroAchievementsSettingsView: View {
    @State private var settings = SettingsStore.shared
    @Environment(\.menuControllerInputRouter) private var controllerInput
    @State private var state: [ARMSX2RAStateKey: Any] = [:]
    @State private var achievementsEnabled = false
    @State private var hardcoreEnabled = false
    @State private var notificationsEnabled = true
    @State private var leaderboardNotificationsEnabled = true
    @State private var overlaysEnabled = true
    @State private var showingLogin = false
    @State private var showingLogoutConfirm = false
    @State private var messageTitle = ""
    @State private var messageBody = ""
    @State private var showingMessage = false
    @State private var showingHardcoreDisableConfirm = false
    @State private var options: [String: Bool] = [:]
    @State private var achievementPopupSeconds = 5
    @State private var leaderboardPopupSeconds = 10

    private struct Option {
        let key: String
        let title: String
        let line: String
        let defaultValue: Bool
        var reloads = true
        var id: String { "settings.achievements.\(key)" }
    }

    // Keys from Pcsx2Config::AchievementsOptions; the core reloads the game for the last four.
    private static let moreOptions = [
        Option(key: "LBOverlays", title: "Leaderboard Trackers",
               line: "The timer or score while a leaderboard attempt runs.", defaultValue: true, reloads: false),
        Option(key: "SoundEffects", title: "Sound Effects",
               line: "A sound when you unlock, start or submit.", defaultValue: true, reloads: false),
        Option(key: "BonusSets", title: "Bonus Sets",
               line: "Extra achievement sets some games have.", defaultValue: true),
        Option(key: "EncoreMode", title: "Encore Mode",
               line: "Earn achievements you already have again, for the popups.", defaultValue: false),
        Option(key: "SpectatorMode", title: "Spectator Mode",
               line: "Nothing is sent to RetroAchievements: no unlocks, no scores.", defaultValue: false),
        Option(key: "UnofficialTestMode", title: "Test Unofficial Achievements",
               line: "Load achievements still in testing. Their unlocks are not saved.", defaultValue: false),
    ]

    private var controllerTargetOrder: [String] {
        var ids = ["settings.achievements.enabled"]
        if achievementsSupported {
            if hasStoredAccount {
                ids.append("settings.achievements.logout")
                if !bool(.loggedIn) && achievementsEnabled {
                    ids.append("settings.achievements.login-again")
                }
            } else if achievementsEnabled {
                ids.append("settings.achievements.login")
            }
            if hardcoreSupported {
                ids.append("settings.achievements.hardcore")
            }
            ids += [
                "settings.achievements.notifications",
                "settings.achievements.leaderboards",
                "settings.achievements.overlays",
                "settings.achievements.achievement-popup-time",
                "settings.achievements.leaderboard-popup-time",
            ]
            ids += Self.moreOptions.map(\.id)
        } else {
            ids.append("settings.achievements.unavailable")
        }
        return ids
    }

    private func applyHardcoreChange(_ enabled: Bool) {
        hardcoreEnabled = enabled
        ARMSX2Bridge.setRetroAchievementsHardcore(enabled)
        if enabled && bool(.hasActiveGame) && !bool(.hardcoreActive) {
            showMessage(
                title: "Hardcore Mode",
                body: settings.localized("Hardcore mode will apply after a full reset of the current game.")
            )
        } else if enabled && !bool(.hasActiveGame) {
            showMessage(
                title: "Hardcore Mode",
                body: settings.localized("Hardcore mode is ready and will apply when you boot a game.")
            )
        }
        refreshSoon()
    }

    var body: some View {
        SettingsForm(order: controllerTargetOrder) {
            SettingsGroup("RetroAchievements") {
                SettingsToggle("Enable RetroAchievements", id: "settings.achievements.enabled", isOn: Binding(
                    get: { achievementsEnabled },
                    set: { newValue in
                        guard achievementsSupported || !newValue else {
                            achievementsEnabled = false
                            ARMSX2Bridge.setRetroAchievementsEnabled(false)
                            showMessage(title: "RetroAchievements", body: unavailableMessage)
                            refreshSoon()
                            return
                        }
                        achievementsEnabled = newValue
                        ARMSX2Bridge.setRetroAchievementsEnabled(newValue)
                        refreshSoon()
                    }
                ), line: "Trophies for PS2 games, with a free account.",
                   info: achievementsSupported ? "Login tokens are stored in ARMSX2's local config; passwords are not stored by this screen." : nil,
                   default: false)

                if achievementsEnabled {
                    statusRow("Client", value: bool(.active) ? "Active" : "Inactive")
                    statusRow("Account", value: accountSummary, localizeValue: !hasStoredAccount)
                }
            }

            if achievementsSupported {
                SettingsGroup("Account") {
                    if hasStoredAccount {
                        statusRow("User", value: displayName, localizeValue: false)
                        if bool(.loggedIn) {
                            if hardcoreSupported {
                                statusRow("Hardcore Points", value: int(.points).formatted(), localizeValue: false)
                            }
                            statusRow(hardcoreSupported ? "Casual Points" : "Points",
                                      value: int(.softcorePoints).formatted(), localizeValue: false)
                            if int(.unreadMessages) > 0 {
                                statusRow("Messages", value: "\(int(.unreadMessages)) \(settings.localized("unread"))", localizeValue: false)
                            }
                        } else {
                            // Stored account but not logged in (token expired or session dead).
                            // Show a re-login button so the user is not stuck behind "Log Out".
                            statusRow("Session", value: settings.localized("Not connected — log in again"))
                        }

                        SettingsButton("Log Out", id: "settings.achievements.logout", icon: "rectangle.portrait.and.arrow.right", role: .destructive) {
                            showingLogoutConfirm = true
                        }
                        .controllerPrompt(
                            settings.localized("Log out of RetroAchievements?"),
                            isPresented: $showingLogoutConfirm,
                            message: settings.localized("Achievements you unlocked stay on your account."),
                            actions: [
                                .cancel,
                                .init(title: settings.localized("Log Out"), isDestructive: true) {
                                    ARMSX2Bridge.logoutRetroAchievements()
                                    refreshSoon()
                                },
                            ]
                        )

                        if !bool(.loggedIn) {
                            SettingsButton("Log In Again", id: "settings.achievements.login-again", icon: "person.crop.circle", action: openLogin)
                                .disabled(!achievementsEnabled)
                        }
                    } else {
                        SettingsButton("Log In", id: "settings.achievements.login", icon: "person.crop.circle", action: openLogin)
                            .disabled(!achievementsEnabled)
                    }
                    if !achievementsEnabled && !bool(.loggedIn) {
                        SettingsNote("Turn on RetroAchievements to log in.")
                    }
                }

                SettingsGroup("Modes") {
                    if hardcoreSupported {
                        SettingsToggle("Hardcore Mode", id: "settings.achievements.hardcore", isOn: Binding(
                            get: { hardcoreEnabled },
                            set: { newValue in
                                if newValue {
                                    applyHardcoreChange(true)
                                } else {
                                    showingHardcoreDisableConfirm = true
                                }
                            }
                        ), line: "No cheats and no loading save states.",
                           default: false)
                        .controllerPrompt(
                            settings.localized("Turn off Hardcore Mode?"),
                            isPresented: $showingHardcoreDisableConfirm,
                            message: settings.localized("Disabling Hardcore drops you to Casual mode for the rest of this session. Re-enable it after resetting the game."),
                            actions: [
                                .cancel,
                                .init(title: settings.localized("Turn Off Hardcore"), isDestructive: true) {
                                    applyHardcoreChange(false)
                                },
                            ]
                        )

                        if achievementsEnabled { statusRow("Hardcore Status", value: hardcoreStatus) }
                    }

                    SettingsToggle("Achievement Notifications", id: "settings.achievements.notifications", isOn: Binding(
                        get: { notificationsEnabled },
                        set: { newValue in
                            notificationsEnabled = newValue
                            ARMSX2Bridge.setRetroAchievementsNotifications(newValue)
                            refreshSoon()
                        }
                    ), default: true)

                    SettingsToggle("Leaderboard Notifications", id: "settings.achievements.leaderboards", isOn: Binding(
                        get: { leaderboardNotificationsEnabled },
                        set: { newValue in
                            leaderboardNotificationsEnabled = newValue
                            ARMSX2Bridge.setRetroAchievementsLeaderboards(newValue)
                            refreshSoon()
                        }
                    ), default: true)

                    SettingsToggle("In-Game Overlays", id: "settings.achievements.overlays", isOn: Binding(
                        get: { overlaysEnabled },
                        set: { newValue in
                            overlaysEnabled = newValue
                            ARMSX2Bridge.setRetroAchievementsOverlays(newValue)
                            refreshSoon()
                        }
                    ), default: true)

                    NumberRow(.achievementPopupTime, value: popupSeconds("NotificationsDuration", $achievementPopupSeconds),
                              settings: settings)
                        .settingsRow("settings.achievements.achievement-popup-time")
                    NumberRow(.leaderboardPopupTime, value: popupSeconds("LeaderboardsDuration", $leaderboardPopupSeconds),
                              settings: settings)
                        .settingsRow("settings.achievements.leaderboard-popup-time")
                }

                SettingsGroup("More") {
                    ForEach(Self.moreOptions, id: \.key) { option in
                        // Reloading restarts the session in softcore, so a Hardcore game would lose Hardcore.
                        let locked = option.reloads && bool(.hardcoreActive)
                        SettingsToggle(option.title, id: option.id, isOn: Binding(
                            get: { options[option.key] ?? option.defaultValue },
                            set: { newValue in
                                guard !locked else { return }
                                options[option.key] = newValue
                                ARMSX2Bridge.setRetroAchievementsSetting(option.key, enabled: newValue)
                                refreshSoon()
                            }
                        ), line: locked ? "Can't change during a Hardcore game." : option.line, default: option.defaultValue)
                        .disabled(locked)
                    }
                }

                SettingsGroup("Current Game") {
                    if bool(.hasActiveGame) {
                        statusRow("Title", value: string(.gameTitle, fallback: settings.localized("Unknown Game")), localizeValue: false)
                        statusRow("Game ID", value: "\(int(.gameId))", localizeValue: false)

                        if int(.totalAchievements) > 0 {
                            statusRow("Achievements", value: "\(int(.unlockedAchievements)) / \(int(.totalAchievements))", localizeValue: false)
                            statusRow("Points", value: "\(int(.unlockedPoints)) / \(int(.totalPoints))", localizeValue: false)
                        } else if bool(.hasAchievements) {
                            statusRow("Achievements", value: "Loaded")
                        } else {
                            statusRow("Achievements", value: "None found")
                        }

                        if bool(.hasLeaderboards) {
                            statusRow("Leaderboards", value: "Available")
                        }

                        if bool(.hasRichPresence) {
                            statusRow("Rich Presence", value: string(.richPresence, fallback: settings.localized("Active")), localizeValue: false)
                        }
                    } else {
                        SettingsNote("Boot a game while RetroAchievements is enabled to see game progress here.")
                    }
                }
            } else {
                SettingsGroup("Status") {
                    statusRow("Status", value: "Temporarily Unavailable")
                    SettingsNote(unavailableMessage, warning: true)
                    SettingsButton("Why is RetroAchievements unavailable?", id: "settings.achievements.unavailable", icon: "questionmark.circle") {
                        showMessage(title: "RetroAchievements", body: unavailableMessage)
                    }
                }
            }

            SettingsGroup {
                SettingsNote("You can set these per game in a game's own settings.")
            }
        }
        .navigationTitle(settings.localized("RetroAchievements"))
        .navigationBarTitleDisplayMode(.inline)
        .onAppear(perform: refresh)
        .onReceive(NotificationCenter.default.publisher(for: .ARMSX2RetroAchievementsStateChanged)) { _ in
            refresh()
        }
        .sheet(isPresented: $showingLogin) {
            RetroAchievementsLoginSheet(username: string(.username), controllerInput: controllerInput) {
                showingLogin = false
                refresh()
                showMessage(title: "Logged In", body: string(.username))
            }
        }
        .controllerPrompt(
            settings.localized(messageTitle),
            isPresented: $showingMessage,
            message: messageBody,
            actions: [.ok]
        )
    }

    private var accountSummary: String {
        if bool(.loggedIn) {
            return displayName
        }
        if bool(.savedLogin) {
            return displayName
        }
        return achievementsEnabled ? "Not logged in" : "Disabled"
    }

    private var displayName: String {
        string(.displayName, fallback: string(.username, fallback: "Logged in"))
    }

    private var achievementsSupported: Bool {
        bool(.supported, fallback: true)
    }

    private var hardcoreSupported: Bool {
        bool(.hardcoreSupported, fallback: true)
    }

    private var hasStoredAccount: Bool {
        bool(.loggedIn) || bool(.savedLogin)
    }

    private var unavailableMessage: String {
        string(.unavailableMessage, fallback: "RetroAchievements is temporarily unavailable in this build.")
    }

    private var hardcoreStatus: String {
        if hardcoreEnabled && !bool(.hasActiveGame) { return "Ready" }
        if bool(.hardcoreActive) { return "Active" }
        if hardcoreEnabled { return "Pending Reset" }
        return "Off"
    }

    private func statusRow(_ title: String, value: String, localizeValue: Bool = true) -> some View {
        HStack(alignment: .firstTextBaseline) {
            Text(settings.localized(title))
            Spacer(minLength: 16)
            Text(localizeValue ? settings.localized(value) : value)
                .foregroundStyle(.secondary)
                .multilineTextAlignment(.trailing)
        }
#if ARMSX2_PS2_MODE
        .ps2Line(settings.localized(title), localizeValue ? settings.localized(value) : value)
#endif
    }

    private func refresh() {
        // Skip while the login sheet is up: refresh() mutates @State, which
        // re-evaluates this view's body and re-runs the .sheet content closure,
        // rebuilding the sheet and dismissing the keyboard on each keystroke.
        guard !showingLogin else { return }
        state = ARMSX2Bridge.retroAchievementsState()
        achievementsEnabled = bool(.enabled)
        // The in-memory EmuConfig.Achievements.HardcoreMode (exposed via
        // "hardcorePreference") can lag the persisted INI when no game has
        // booted yet, so the home-screen toggle showed stale state. Fall back
        // to the persisted Achievements/ChallengeMode INI value in that case so
        // the toggle reflects what was last saved.
        if bool(.hardcoreActive) {
            hardcoreEnabled = bool(.hardcorePreference)
        } else {
            hardcoreEnabled = SettingsStore._achievementsChallengeModeConfig.load()
        }
        notificationsEnabled = bool(.notifications, fallback: true)
        leaderboardNotificationsEnabled = bool(.leaderboardNotifications, fallback: true)
        overlaysEnabled = bool(.overlays, fallback: true)
        for option in Self.moreOptions {
            options[option.key] = ARMSX2Bridge.getINIBool("Achievements", key: option.key, defaultValue: option.defaultValue)
        }
        achievementPopupSeconds = Int(ARMSX2Bridge.getINIInt("Achievements", key: "NotificationsDuration", defaultValue: 5))
        leaderboardPopupSeconds = Int(ARMSX2Bridge.getINIInt("Achievements", key: "LeaderboardsDuration", defaultValue: 10))
    }

    // The bridge saves the value and hands it to the running RetroAchievements session.
    private func popupSeconds(_ key: String, _ shown: Binding<Int>) -> Binding<Int> {
        Binding(
            get: { shown.wrappedValue },
            set: { seconds in
                guard seconds != shown.wrappedValue else { return }
                shown.wrappedValue = seconds
                ARMSX2Bridge.setRetroAchievementsDuration(key, seconds: Int32(seconds))
            }
        )
    }

    private func refreshSoon() {
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.25) {
            refresh()
        }
    }

    private func openLogin() {
        RetroAchievementsLoginSheet.startAtField(username: string(.username), controllerInput: controllerInput)
        showingLogin = true
    }

    private func showMessage(title: String, body: String) {
        messageTitle = title
        messageBody = body
        showingMessage = true
    }

    private func bool(_ key: ARMSX2RAStateKey, fallback: Bool = false) -> Bool {
        state[key] as? Bool ?? fallback
    }

    private func int(_ key: ARMSX2RAStateKey, fallback: Int = 0) -> Int {
        if let value = state[key] as? Int {
            return value
        }
        if let value = state[key] as? NSNumber {
            return value.intValue
        }
        return fallback
    }

    private func string(_ key: ARMSX2RAStateKey, fallback: String = "") -> String {
        guard let value = state[key] as? String, !value.isEmpty else {
            return fallback
        }
        return value
    }
}
