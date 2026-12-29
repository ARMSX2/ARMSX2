// RetroAchievementsLoginSheet.swift — signing in to RetroAchievements, from Settings and from a game
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct RetroAchievementsLoginSheet: View {
    @Environment(\.dismiss) private var dismiss
    @Environment(\.openURL) private var openURL
    @State private var settings = SettingsStore.shared
    // Sheet-local state: keystrokes must not invalidate the presenting parent's
    // body, which would rebuild the sheet, re-snap the presentation detent, and
    // dismiss the keyboard.
    @State var username: String
    @State private var password = ""
    @State private var loggingIn = false
    @State private var loginError: String?
    let controllerInput: MenuControllerInputRouter?
    let onLoggedIn: () -> Void
    // A controller can't type into the fields, so it types on OrbitKeys.
    @State private var keyboardField: LoginField?

    private enum LoginField: String, Identifiable {
        case username, password
        var id: String { rawValue }
    }

    /// Each sign-in starts at a field, not on the Log In it last ended on.
    static func startAtField(username: String, controllerInput: MenuControllerInputRouter?) {
        controllerInput?.rememberNavigationFocusKey(
            ControllerAccessibilityNavigationSession.explicitKey(username.isEmpty ? "achievements.login.username" : "achievements.login.password"),
            forScope: "settings.achievements.login"
        )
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
                        .onSubmit(logIn)
                        .controllerAccessibilityActionTarget(
                            id: "achievements.login.password",
                            label: settings.localized("Password")
                        ) { keyboardField = .password }
                } footer: {
                    if let loginError {
                        Text(loginError).foregroundStyle(.red)
                    } else {
                        Text(settings.localized("Use your RetroAchievements account credentials."))
                    }
                }

                Section {
                    link("Create an Account", "https://retroachievements.org/createaccount.php", id: "achievements.login.create")
                    link("Forgot Password?", "https://retroachievements.org/resetPassword.php", id: "achievements.login.reset")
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
                    Button(settings.localized("Cancel")) { dismiss() }
                        .disabled(loggingIn)
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button(settings.localized("Log In"), action: logIn)
                        .disabled(!canSubmit)
                        .controllerAccessibilityActionTarget(
                            id: "achievements.login.submit",
                            label: settings.localized("Log In"),
                            action: logIn
                        )
                }
            }
        }
        .controllerAccessibilityNavigation(
            controllerInput: controllerInput,
            isActive: keyboardField == nil && !loggingIn,
            scopeKey: "settings.achievements.login",
            priority: 600,
            onBack: {
                dismiss()
                return true
            },
            usesExplicitTargetGeometryOnly: true,
            preferredInitialFocusLabel: username.isEmpty ? "achievements.login.username" : "achievements.login.password",
            declaredTargetOrder: ["achievements.login.username", "achievements.login.password", "achievements.login.create",
                                  "achievements.login.reset", "achievements.login.submit"]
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
        .contextMenuPanelTextAppearance(text: .white)
    }

    private func link(_ title: String, _ address: String, id: String) -> some View {
        let url = URL(string: address)!
        return Link(settings.localized(title), destination: url)
            .controllerAccessibilityActionTarget(id: id, label: settings.localized(title)) { openURL(url) }
    }

    private func logIn() {
        guard canSubmit else { return }
        loggingIn = true
        loginError = nil
        ARMSX2Bridge.loginRetroAchievements(username: username.trimmingCharacters(in: .whitespacesAndNewlines),
                                            password: password) { success, message in
            Task { @MainActor in
                loggingIn = false
                if success {
                    onLoggedIn()
                } else {
                    // rcheevos names the kind of error in front of the server's English text.
                    let text = message.hasPrefix("Invalid credentials") ? settings.localized("Wrong username or password.")
                        : message.hasPrefix("No response") ? settings.localized("Can't reach RetroAchievements. Check your internet connection and try again.")
                        : "\(settings.localized("Login Failed")): \(message)"
                    loginError = text
                    UIAccessibility.post(notification: .announcement, argument: text)
                }
            }
        }
    }
}
