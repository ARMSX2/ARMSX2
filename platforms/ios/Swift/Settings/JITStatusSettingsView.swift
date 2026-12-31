// JITStatusSettingsView.swift — JIT status, the StikDebug button and its script
// SPDX-License-Identifier: GPL-3.0+

#if !ARMSX2_APP_STORE
import SwiftUI
import UIKit

struct JITStatusSettingsView: View {
    @State private var settings = SettingsStore.shared
    @State private var jitAvailable = ARMSX2Bridge.isJITAvailable()
    @State private var noJITFallbackActive = ARMSX2Bridge.isNoJITFallbackActive()
    @State private var openFailed = false
    @State private var openInProgress = false

    private static let order = [
        "settings.jit.open-stik-debug",
        "settings.jit.script",
        "settings.jit.auto-open-stik-debug",
    ]

    var body: some View {
        SettingsForm(order: Self.order) {
            SettingsGroup {
                HStack(spacing: 12) {
                    Circle()
                        .fill(statusColour)
                        .frame(width: 12, height: 12)
                        .accessibilityHidden(true)
                    SettingsLabel(statusTitle, line: statusLine)
                }
                .accessibilityElement(children: .combine)
                if openFailed {
                    SettingsNote("Open StikDebug/StosDebug manually, then run the selected script and relaunch ARMSX2.",
                                 warning: true)
                }
                SettingsButton("Open StikDebug/StosDebug", id: "settings.jit.open-stik-debug",
                               icon: "bolt.horizontal.circle",
                               info: "To check JIT in a game, turn on the overlay: it should show EE:JIT, IOP:JIT and VU:JIT.",
                               action: openStikDebug)
                    .disabled(openInProgress)
            }

            SettingsGroup(note: "Restart ARMSX2 to apply.") {
                SettingsPicker("JIT Script", id: "settings.jit.script", selection: $settings.jitScriptProtocol,
                               options: JITScriptProtocol.allCases.map { (id: $0, title: $0.label) },
                               line: "Pick the script you run in StikDebug/StosDebug.",
                               info: settings.jitScriptProtocol.subtitle,
                               default: JITScriptProtocol.defaultValue)
                SettingsToggle("Auto-open StikDebug/StosDebug", id: "settings.jit.auto-open-stik-debug",
                               isOn: $settings.autoOpenStikDebug, default: false)
            }
        }
        .navigationTitle(settings.localized("JIT Status"))
        .navigationBarTitleDisplayMode(.inline)
        .onAppear(perform: refresh)
        .onReceive(NotificationCenter.default.publisher(for: UIApplication.didBecomeActiveNotification)) { _ in
            refresh()
        }
    }

    private var statusColour: Color {
        if noJITFallbackActive { return .orange }
        return jitAvailable ? .green : .red
    }

    private var statusTitle: String {
        if noJITFallbackActive { return "JIT Off" }
        return jitAvailable ? "JIT Access Detected" : "JIT Not Detected"
    }

    private var statusLine: String {
        if jitAvailable, !noJITFallbackActive { return "iOS allows JIT right now." }
        return String(
            format: settings.localized("Start ARMSX2 from StikDebug/StosDebug with the %@ script."),
            settings.localized(settings.jitScriptProtocol.label)
        )
    }

    private func refresh() {
        jitAvailable = ARMSX2Bridge.isJITAvailable()
        noJITFallbackActive = ARMSX2Bridge.isNoJITFallbackActive()
    }

    private func openStikDebug() {
        openInProgress = true
        openFailed = false
        StikDebugLauncher.open(reason: "jit-status") { success in
            openInProgress = false
            openFailed = !success
            refresh()
        }
    }
}
#endif
