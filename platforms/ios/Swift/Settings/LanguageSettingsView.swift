// LanguageSettingsView.swift — the app language picker
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct LanguageSettingsView: View {
    @State private var settings = SettingsStore.shared

    var body: some View {
        SettingsForm(order: ["settings.language.app-language"]) {
            SettingsGroup("Interface Language") {
                SettingsPicker("App Language", id: "settings.language.app-language", selection: $settings.appLanguage,
                               options: AppLanguage.allCases.map { (id: $0, title: $0.label) },
                               line: "Some words may still be in English.",
                               info: "ARMSX2 iOS menus will use this language where available. Some emulator terms and debug messages may still appear in English.",
                               default: .system)
            }
        }
        .navigationTitle(settings.localized("Language"))
        .navigationBarTitleDisplayMode(.inline)
        .navigationBarTitleDisplayMode(.large)
    }
}
