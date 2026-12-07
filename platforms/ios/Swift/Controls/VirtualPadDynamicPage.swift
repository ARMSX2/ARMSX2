// VirtualPadDynamicPage.swift — floating sticks, swipe camera and gyroscope
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct VirtualPadDynamicPage: View {
    @State private var settings = SettingsStore.shared
    @State private var dynamicSettings = SettingsStore.shared.dynamicThumbsticks
    @State private var automaticFireBlockedByHardcore = false

    private static let restoreID = "settings.virtual-pad.restore-dynamic-defaults"

    private var order: [String] {
        VirtualPadDynamicControlSections.order(dynamicSettings)
            + VirtualPadThumbstickSections.order(dynamicSettings)
            + VirtualPadDynamicActionsSection.order(
                dynamicSettings, blockedByHardcore: automaticFireBlockedByHardcore)
            + [Self.restoreID]
    }

    var body: some View {
        SettingsForm(order: order) {
            VirtualPadDynamicControlSections()
            VirtualPadThumbstickSections()
            VirtualPadDynamicActionsSection(automaticFireBlockedByHardcore: automaticFireBlockedByHardcore)

            SettingsGroup {
                ConfirmedSettingsResetButton(
                    settings.localized("Restore Dynamic Control Defaults"),
                    confirmationTitle: settings.localized("Restore Dynamic Control Defaults?"),
                    confirmationMessage: settings.localized("This restores every Dynamic Control option to its original value."),
                    completionMessage: settings.localized("Defaults Restored"),
                    controllerTargetID: Self.restoreID
                ) {
                    dynamicSettings.restoreDefaults()
                }
                .uiCriticalForegroundStyle()
            }
        }
        .navigationTitle(settings.localized("Dynamic Controls"))
        .navigationBarTitleDisplayMode(.inline)
        .onAppear(perform: refreshHardcoreRestriction)
        .onReceive(NotificationCenter.default.publisher(for: .ARMSX2RetroAchievementsStateChanged)) { _ in
            refreshHardcoreRestriction()
        }
    }

    private func refreshHardcoreRestriction() {
        automaticFireBlockedByHardcore = SettingsStore.DynamicThumbsticks.automaticFireBlockedByHardcore()
    }
}
