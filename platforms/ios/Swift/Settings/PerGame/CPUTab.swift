// CPUTab.swift — one game's boot, speedhacks and CPU settings
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct CPUTab: View {
    @Bindable var draft: PerGameSettingsDraft
    @State private var settings = SettingsStore.shared

#if !ARMSX2_APP_STORE
    private static let cores: [(id: Int, title: String)] = [(1, "JIT"), (0, "Interpreter")]
#endif

    var body: some View {
        PerGameTab(page: .cpu, draft: draft) {
            Group {
                PerGameGroup {
                    PerGamePicker("Fast Boot", id: "per-game.cpu.fast-boot", selection: $draft.fastBoot,
                                  isOn: settings.fastBoot)
                }
                speedhacks
#if !ARMSX2_APP_STORE
                recompilers
#endif
                advanced
            }
            .disabled(!draft.hasGameSettingsIdentity)
        }
    }

    private var speedhacks: some View {
        PerGameGroup("Speedhacks") {
            PerGamePicker("EE Cycle Rate", id: "per-game.cpu.ee-cycle-rate", selection: $draft.eeCycleRate,
                          same: PerGameSettingsDraft.signedUseGlobalSentinel, global: settings.eeCycleRate,
                          options: SettingsStore.eeCycleRateRange.map {
                              (id: $0, title: $0 > 0 ? "+\($0)" : "\($0)")
                          })
            PerGameNote("0 is normal. Lower is lighter, higher is riskier.")
            PerGamePicker("EE Cycle Skip", id: "per-game.cpu.ee-cycle-skip", selection: $draft.eeCycleSkip,
                          global: settings.eeCycleSkip, options: (0...3).map { (id: $0, title: "\($0)") })
            PerGameNote("Faster, but can break a game's timing.")
            PerGamePicker("VU1 Thread", id: "per-game.cpu.vu1-thread", selection: $draft.perGameVU1Thread,
                          global: settings.vu1ThreadChoice, options: SettingsOptions.threadChoice)
            PerGameNote("Runs VU1 on its own thread. Faster in most games.")
            if SpeedhacksSettingsView.withoutJIT {
                PerGamePicker("Fast VU1 Math", id: "per-game.cpu.vu1-fast-math", selection: $draft.perGameVU1FastMath,
                              isOn: settings.vu1FastMath)
                PerGameNote("Faster in 3D-heavy games, less exact.")
            }
            PerGamePicker("Dynamic Pacing", id: "per-game.cpu.dynamic-pacing", selection: $draft.perGameDynamicPacing,
                          same: SettingsOptions.useGlobalID, global: SettingsOptions.useGlobalID,
                          globalTitle: "Game Database", options: [(0, "Off"), (1, "On")])
            PerGameNote("Lets a struggling game draw fewer frames.")
        }
    }

#if !ARMSX2_APP_STORE
    private var recompilers: some View {
        PerGameGroup("CPU Recompiler") {
            PerGamePicker("EE Core", id: "per-game.cpu.ee-core", selection: $draft.eeCoreType,
                          global: settings.eeCoreType == 1 ? 1 : 2,
                          options: [(2, "ARM64 JIT"), (1, "Interpreter")])
            PerGamePicker("IOP", id: "per-game.cpu.iop-recompiler", selection: $draft.perGameIOP,
                          isOn: settings.iopRecompiler, options: Self.cores)
            PerGamePicker("VU0", id: "per-game.cpu.vu0-recompiler", selection: $draft.perGameVU0,
                          isOn: settings.vu0Recompiler, options: Self.cores)
            PerGamePicker("VU1", id: "per-game.cpu.vu1-recompiler", selection: $draft.perGameVU1,
                          isOn: settings.vu1Recompiler, options: Self.cores)
        }
    }
#endif

    private var advanced: some View {
        PerGameGroup("Advanced CPU", note: draft.restartNote) {
            PerGameNote("Can fix one game and break another.", warning: true)
            modePicker("EE FPU Round Mode", id: "ee-fpu-round", selection: $draft.perGameEEFpuRound,
                       global: settings.eeFpuRoundMode, labels: SettingsStore.roundModeLabels)
            modePicker("VU0 Round Mode", id: "vu0-round", selection: $draft.perGameVU0Round,
                       global: settings.vu0RoundMode, labels: SettingsStore.roundModeLabels)
            modePicker("VU1 Round Mode", id: "vu1-round", selection: $draft.perGameVU1Round,
                       global: settings.vu1RoundMode, labels: SettingsStore.roundModeLabels)
            modePicker("EE Clamp Mode", id: "ee-clamp", selection: $draft.perGameEEClamp,
                       global: settings.eeClampMode, labels: SettingsStore.eeClampModeLabels)
            modePicker("VU Clamp Mode", id: "vu-clamp", selection: $draft.perGameVUClamp,
                       global: settings.vuClampMode, labels: SettingsStore.vuClampModeLabels)
        }
    }

    private func modePicker(
        _ title: String, id: String, selection: Binding<Int>, global: Int, labels: [String]
    ) -> some View {
        PerGamePicker(title, id: "per-game.cpu.\(id)", selection: selection, global: global,
                      options: labels.enumerated().map { (id: $0.offset, title: $0.element) })
    }
}
