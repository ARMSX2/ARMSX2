// CPUSettingsView.swift — recompilers, rounding and memory
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct CPUSettingsView: View {
    @State private var settings = SettingsStore.shared

#if ARMSX2_APP_STORE
    private static let jitRows: [String] = []
    private static let memoryRows = ["settings.emulator.host-filesystem"]
#else
    private static let jitRows = [
        "settings.emulator.ee-core",
        "settings.emulator.iop-core",
        "settings.emulator.vu0-core",
        "settings.emulator.vu1-core",
        "settings.emulator.jit-status",
        "settings.emulator.vu1-interpreter-preset",
        "settings.emulator.full-interpreter-preset",
    ]
    private static let memoryRows = ["settings.emulator.fastmem", "settings.emulator.host-filesystem"]
#endif
    private static let order = jitRows + [
        "settings.emulator.ee-fpu-round",
        "settings.emulator.vu0-round",
        "settings.emulator.vu1-round",
        "settings.emulator.ee-clamp",
        "settings.emulator.vu-clamp",
    ] + memoryRows

    var body: some View {
        SettingsForm(order: Self.order) {
#if !ARMSX2_APP_STORE
            SettingsGroup("CPU Recompiler", note: "Restart the game to apply.") {
                SettingsToggle("EE Core", id: "settings.emulator.ee-core", isOn: Binding(
                    get: { settings.eeCoreType != 1 },
                    set: { settings.eeCoreType = $0 ? 2 : 1 }
                ), value: settings.eeCoreType != 1 ? "ARM64 JIT" : "Interpreter", default: true)
                SettingsToggle("IOP", id: "settings.emulator.iop-core", isOn: $settings.iopRecompiler,
                               value: settings.iopRecompiler ? "JIT" : "Interpreter", default: true)
                SettingsToggle("VU0", id: "settings.emulator.vu0-core", isOn: $settings.vu0Recompiler,
                               value: settings.vu0Recompiler ? "JIT" : "Interpreter", default: true)
                SettingsToggle("VU1", id: "settings.emulator.vu1-core", isOn: $settings.vu1Recompiler,
                               value: settings.vu1Recompiler ? "JIT" : "Interpreter", default: true)
                SettingsLink(.jitStatus, id: "settings.emulator.jit-status")
            }

            SettingsGroup("Compatibility", note: "Restart the game to apply.") {
                SettingsButton("Use VU1 Interpreter Preset", id: "settings.emulator.vu1-interpreter-preset", icon: "wand.and.stars",
                               line: "Try this first when a game crashes or looks wrong.",
                               info: "Runs only VU1 without JIT, the most common fix for crashes and broken graphics. Slower, but most games stay playable.") {
                    settings.applyVU1CompatibilityPreset()
                }
                SettingsButton("Use Full Interpreter Preset", id: "settings.emulator.full-interpreter-preset", icon: "tortoise",
                               line: "Much slower. For finding the cause of a problem.",
                               info: "Runs every CPU without JIT. Very slow; only to find out whether JIT causes a problem.") {
                    settings.applyFullInterpreterPreset()
                }
            }
#endif

            SettingsGroup("Advanced CPU", note: "Restart the game to apply.") {
                SettingsNote("Can fix one game and break another.", warning: true)
                modePicker("EE FPU Round Mode", id: "ee-fpu-round", selection: $settings.eeFpuRoundMode,
                           labels: SettingsStore.roundModeLabels, default: 3)
                modePicker("VU0 Round Mode", id: "vu0-round", selection: $settings.vu0RoundMode,
                           labels: SettingsStore.roundModeLabels, default: 3)
                modePicker("VU1 Round Mode", id: "vu1-round", selection: $settings.vu1RoundMode,
                           labels: SettingsStore.roundModeLabels, default: 3)
                modePicker("EE Clamp Mode", id: "ee-clamp", selection: $settings.eeClampMode,
                           labels: SettingsStore.eeClampModeLabels, default: 1)
                modePicker("VU Clamp Mode", id: "vu-clamp", selection: $settings.vuClampMode,
                           labels: SettingsStore.vuClampModeLabels, default: 1)
            }

            SettingsGroup("Memory", note: "Restart the game to apply.") {
#if !ARMSX2_APP_STORE
                SettingsToggle("Fastmem", id: "settings.emulator.fastmem", isOn: $settings.fastmem,
                               line: "Turn off if 3D graphics are broken.",
                               info: "A faster way to reach PS2 memory. A few games draw broken 3D with it; turn it off for them.",
                               default: true)
#endif
                SettingsToggle("Enable Host Filesystem", id: "settings.emulator.host-filesystem",
                               isOn: $settings.hostFilesystem, line: "For homebrew, not for USB drives.",
                               info: "Lets PS2 homebrew and ELF tools open files through the host: device.",
                               default: false)
            }
        }
        .navigationTitle(settings.localized("CPU"))
        .navigationBarTitleDisplayMode(.inline)
    }

    private func modePicker(
        _ title: String,
        id: String,
        selection: Binding<Int>,
        labels: [String],
        default defaultValue: Int
    ) -> some View {
        SettingsPicker(title, id: "settings.emulator.\(id)", selection: selection,
                       options: labels.enumerated().map { (id: $0.offset, title: $0.element) },
                       default: defaultValue)
    }
}
