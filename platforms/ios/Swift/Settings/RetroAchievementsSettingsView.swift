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
    @State private var username = ""
    @State private var password = ""
    @State private var showingLogin = false
    @State private var loggingIn = false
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
                if !bool(.loggedIn) && achievementsEnabled && !loggingIn {
                    ids.append("settings.achievements.login-again")
                }
            } else if achievementsEnabled && !loggingIn {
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
                   info: achievementsSupported ? "Uses the same achievements core as ARMSX2 Android. Login tokens are stored in ARMSX2's local config; passwords are not stored by this screen." : nil,
                   default: false)

                statusRow("Client", value: bool(.active) ? "Active" : "Inactive")
                statusRow("Account", value: accountSummary, localizeValue: !hasStoredAccount)
            }

            if achievementsSupported {
                SettingsGroup("Account") {
                    if hasStoredAccount {
                        statusRow("User", value: displayName, localizeValue: false)
                        if bool(.loggedIn) {
                            statusRow("Points", value: hardcoreSupported ?
                                "\(int(.points)) hard / \(int(.softcorePoints)) soft" :
                                "\(int(.softcorePoints))", localizeValue: false)
                            if int(.unreadMessages) > 0 {
                                statusRow("Messages", value: "\(int(.unreadMessages)) \(settings.localized("unread"))", localizeValue: false)
                            }
                        } else {
                            // Stored account but not logged in (token expired or session dead).
                            // Show a re-login button so the user is not stuck behind "Log Out".
                            statusRow("Session", value: settings.localized("Not connected — log in again"))
                        }

                        SettingsButton("Log Out", id: "settings.achievements.logout", role: .destructive) {
                            ARMSX2Bridge.logoutRetroAchievements()
                            refreshSoon()
                        }

                        if !bool(.loggedIn) {
                            SettingsButton(loggingIn ? "Logging In..." : "Log In Again",
                                           id: "settings.achievements.login-again", action: openLogin)
                                .disabled(!achievementsEnabled || loggingIn)
                        }
                    } else {
                        SettingsButton(loggingIn ? "Logging In..." : "Log In",
                                       id: "settings.achievements.login", action: openLogin)
                            .disabled(!achievementsEnabled || loggingIn)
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

                        statusRow("Hardcore Status", value: hardcoreStatus)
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
                    SettingsButton("Why is RetroAchievements unavailable?", id: "settings.achievements.unavailable") {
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
            RetroAchievementsLoginSheet(
                username: username,
                password: password,
                loggingIn: loggingIn,
                controllerInput: controllerInput,
                onLogin: { enteredUsername, enteredPassword in
                    username = enteredUsername
                    password = enteredPassword
                    beginLogin()
                },
                onCancel: {
                    guard !loggingIn else { return }
                    password = ""
                    showingLogin = false
                }
            )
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
        guard achievementsEnabled else { return "Disabled" }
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
        username = string(.username)
        password = ""
        // Each sign-in starts at a field, not on the Log In it last ended on.
        let field = username.isEmpty ? "achievements.login.username" : "achievements.login.password"
        controllerInput?.rememberNavigationFocusKey(
            ControllerAccessibilityNavigationSession.explicitKey(field),
            forScope: "settings.achievements.login"
        )
        showingLogin = true
    }

    private func beginLogin() {
        let trimmedUsername = username.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmedUsername.isEmpty, !password.isEmpty else {
            showMessage(title: "Missing Login", body: settings.localized("Enter both your RetroAchievements username and password."))
            return
        }

        loggingIn = true
        ARMSX2Bridge.loginRetroAchievements(username: trimmedUsername, password: password) { success, message in
            Task { @MainActor in
                loggingIn = false
                password = ""
                showingLogin = false
                refresh()
                showMessage(title: success ? "Logged In" : "Login Failed", body: settings.localized(message))
            }
        }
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

private struct RetroAchievementsLoginSheet: View {
    @State private var settings = SettingsStore.shared
    // Sheet-local state: keystrokes must not invalidate the presenting parent's
    // body, which would rebuild the sheet, re-snap the presentation detent, and
    // dismiss the keyboard.
    @State var username: String
    @State var password: String
    let loggingIn: Bool
    let controllerInput: MenuControllerInputRouter?
    let onLogin: (String, String) -> Void
    let onCancel: () -> Void
    // A controller can't type into the fields, so it types on OrbitKeys.
    @State private var keyboardField: LoginField?

    private enum LoginField: String, Identifiable {
        case username, password
        var id: String { rawValue }
    }

    private var canSubmit: Bool {
        !loggingIn &&
        !username.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty &&
        !password.isEmpty
    }

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    TextField(settings.localized("Username"), text: $username)
                        .textInputAutocapitalization(.never)
                        .autocorrectionDisabled()
                        .textContentType(.username)
                        .submitLabel(.next)
                        .controllerAccessibilityActionTarget(
                            id: "achievements.login.username",
                            label: settings.localized("Username")
                        ) { keyboardField = .username }

                    SecureField(settings.localized("Password"), text: $password)
                        .textContentType(.password)
                        .submitLabel(.go)
                        .onSubmit {
                            if canSubmit {
                                onLogin(username, password)
                            }
                        }
                        .controllerAccessibilityActionTarget(
                            id: "achievements.login.password",
                            label: settings.localized("Password")
                        ) { keyboardField = .password }
                } footer: {
                    Text(settings.localized("Use your RetroAchievements account credentials."))
                }

                if loggingIn {
                    Section {
                        HStack {
                            ProgressView()
                            Text(settings.localized("Logging In..."))
                        }
                    }
                }
            }
            .navigationTitle(settings.localized("RetroAchievements Login"))
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button(settings.localized("Cancel"), action: onCancel)
                        .disabled(loggingIn)
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button(settings.localized("Log In")) { onLogin(username, password) }
                        .disabled(!canSubmit)
                        .controllerAccessibilityActionTarget(
                            id: "achievements.login.submit",
                            label: settings.localized("Log In")
                        ) { if canSubmit { onLogin(username, password) } }
                }
            }
        }
        .controllerAccessibilityNavigation(
            controllerInput: controllerInput,
            isActive: keyboardField == nil && !loggingIn,
            scopeKey: "settings.achievements.login",
            priority: 600,
            onBack: {
                onCancel()
                return true
            },
            usesExplicitTargetGeometryOnly: true,
            preferredInitialFocusLabel: username.isEmpty ? "achievements.login.username" : "achievements.login.password",
            declaredTargetOrder: ["achievements.login.username", "achievements.login.password", "achievements.login.submit"]
        )
        .fullScreenCover(item: $keyboardField) { field in
            OrbitKeysKeyboardView(
                title: settings.localized(field == .username ? "Username" : "Password"),
                initialText: field == .username ? username : password,
                startsInNormalKeyboard: true,
                masksText: field == .password,
                onCommit: { text in
                    if field == .username {
                        username = text.trimmingCharacters(in: .whitespacesAndNewlines)
                    } else {
                        password = text
                    }
                    keyboardField = nil
                },
                onCancel: { keyboardField = nil }
            )
            .presentationBackground(.clear)
            .appStatusBarHidden()
        }
        .interactiveDismissDisabled(loggingIn)
        .presentationDetents([.medium])
    }
}
