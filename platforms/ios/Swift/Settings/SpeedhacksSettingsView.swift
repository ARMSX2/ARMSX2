// SpeedhacksSettingsView.swift — trades accuracy for speed
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct SpeedhacksSettingsView: View {
    @State private var settings = SettingsStore.shared

    private static let order = [
        "settings.emulator.ee-cycle-rate",
        "settings.emulator.ee-cycle-skip",
        "settings.emulator.vu1-thread",
        "settings.emulator.vu1-instant",
        "settings.emulator.vu-flag-hack",
        "settings.emulator.vu1-fast-math",
        "settings.emulator.wait-loop-detection",
        "settings.emulator.intc-stat-hack",
        "settings.emulator.fast-cdvd",
    ]

    static let withoutJIT = !ARMSX2Bridge.isJITAvailable() || ARMSX2Bridge.isNoJITFallbackActive()

    var body: some View {
        SettingsForm(order: Self.order) {
            SettingsGroup(note: "Restart the game to apply.") {
                SettingsNote("Change one at a time and test your game.")
                SettingsPicker("EE Cycle Rate", id: "settings.emulator.ee-cycle-rate",
                               selection: $settings.eeCycleRate,
                               options: SettingsStore.eeCycleRateRange.map {
                                   (id: $0, title: $0 > 0 ? "+\($0)" : "\($0)")
                               },
                               line: "0 is normal. Lower is lighter, higher is riskier.", default: 0)
                SettingsPicker("EE Cycle Skip", id: "settings.emulator.ee-cycle-skip",
                               selection: $settings.eeCycleSkip,
                               options: (0...3).map { (id: $0, title: "\($0)") },
                               line: "Faster, but can break a game's timing.", default: 0)
                SettingsPicker("VU1 Thread", id: "settings.emulator.vu1-thread", selection: $settings.vu1ThreadChoice,
                               options: SettingsOptions.threadChoice,
                               line: "Runs VU1 on its own thread. Faster in most games.", default: 0)
                SettingsToggle("VU1 Instant", id: "settings.emulator.vu1-instant", isOn: $settings.vu1Instant,
                               info: "On by default. Turn it off for a game that hangs or shows glitches.",
                               default: true)
                SettingsToggle("VU Flag Hack", id: "settings.emulator.vu-flag-hack", isOn: $settings.vuFlagHack,
                               line: "Faster, can break some games.",
                               info: "Skips some flag work in the vector units. Faster and safe for most games, but a few show graphics errors.",
                               default: true)
                if Self.withoutJIT {
                    SettingsToggle("Fast VU1 Math", id: "settings.emulator.vu1-fast-math", isOn: $settings.vu1FastMath,
                                   line: "Faster in 3D-heavy games, less exact.",
                                   default: true)
                }
                SettingsToggle("Wait Loop Detection", id: "settings.emulator.wait-loop-detection",
                               isOn: $settings.waitLoop, line: "Safe, saves a little power.",
                               info: "Skips the time a game spends waiting in an idle loop. Safe, and saves some CPU time.",
                               default: true)
                SettingsToggle("INTC Stat Hack", id: "settings.emulator.intc-stat-hack",
                               isOn: $settings.intcStat, line: "Safe, saves a little power.",
                               info: "Skips loops where a game waits for the next frame. Safe, and saves some CPU time.",
                               default: true)
                SettingsToggle("Fast CDVD", id: "settings.emulator.fast-cdvd", isOn: $settings.fastCDVD,
                               line: "Faster loading. Rarely causes problems.",
                               info: "Reads the disc faster than a real PS2. Rarely, a game breaks or hangs while loading.",
                               default: false)
            }
        }
        .navigationTitle(settings.localized("Speedhacks"))
        .navigationBarTitleDisplayMode(.inline)
    }
}
