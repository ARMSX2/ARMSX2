// ThemeNamePrompt.swift — asks for the name of a new theme
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

private struct ThemeNamePrompt: ViewModifier {
    @Binding var isPresented: Bool
    let onSave: (String) -> Void

    @State private var settings = SettingsStore.shared
    @State private var name = ""
    /// Decided when the prompt opens, so touching the screen halfway does not swap keyboards.
    @State private var usesControllerKeyboard: Bool?
    @Environment(\.menuControllerInputRouter) private var controllerInput

    func body(content: Content) -> some View {
        content
            .onChange(of: isPresented, initial: true) { _, shown in
                name = ""
                usesControllerKeyboard = shown ? controllerInput?.isControllerNavigationEnabled == true : nil
            }
            .alert(settings.localized("Save Custom Theme"), isPresented: shows(controllerKeyboard: false)) {
                TextField(settings.localized("Name"), text: $name)
                Button(settings.localized("Save")) { onSave(name) }
                    .disabled(name.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
                Button(settings.localized("Cancel"), role: .cancel) {}
            }
            .fullScreenCover(isPresented: shows(controllerKeyboard: true)) {
                OrbitKeysKeyboardView(
                    title: settings.localized("Save Custom Theme"), initialText: "",
                    startsInNormalKeyboard: true,
                    onCommit: onSave,
                    onCancel: { isPresented = false }
                )
                .presentationBackground(.clear)
                .appStatusBarHidden()
            }
    }

    private func shows(controllerKeyboard: Bool) -> Binding<Bool> {
        Binding(get: { usesControllerKeyboard == controllerKeyboard }, set: { if !$0 { isPresented = false } })
    }
}

extension View {
    func themeNamePrompt(isPresented: Binding<Bool>, onSave: @escaping (String) -> Void) -> some View {
        modifier(ThemeNamePrompt(isPresented: isPresented, onSave: onSave))
    }
}
