// NumberOverrideRow.swift — a per-game number that can follow the one for all games
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

/// Lets the parent live-preview transaction distinguish an explicit
/// "Change" activation from an actual value adjustment. The inherited
/// value is copied into the editor by the button, but that bookkeeping action
/// must not interrupt gameplay for a preview.
private struct PerGameOverrideWillActivateKey: EnvironmentKey {
    // SwiftUI reads and invokes this value from the main-actor view tree. The
    // unsafe nonisolated spelling is limited to the immutable empty default;
    // it avoids requiring every UI callback to pretend it is cross-actor
    // Sendable.
    nonisolated(unsafe) static let defaultValue: () -> Void = {}
}

extension EnvironmentValues {
    var perGameOverrideWillActivate: () -> Void {
        get { self[PerGameOverrideWillActivateKey.self] }
        set { self[PerGameOverrideWillActivateKey.self] = newValue }
    }
}

/// A per-game number that can follow the one for all games. Change starts at that value.
struct NumberOverrideRow: View {
    private let setting: NumberSetting
    private let id: String
    @Binding private var value: Double
    private let same: Double
    private let global: Double
    private let settings = SettingsStore.shared
    @Environment(\.dynamicTypeSize) private var dynamicTypeSize
    @Environment(\.perGameOverrideWillActivate)
    private var perGameOverrideWillActivate

    init(_ setting: NumberSetting, id: String, value: Binding<Int>, same: Int = SettingsOptions.useGlobalID,
         global: Int) {
        self.setting = setting
        self.id = id
        self._value = Binding(get: { Double(value.wrappedValue) },
                              set: { value.wrappedValue = Int($0.rounded()) })
        self.same = Double(same)
        self.global = Double(global)
    }

    init(_ setting: NumberSetting, id: String, value: Binding<Float>, global: Float) {
        self.setting = setting
        self.id = id
        self._value = Binding(get: { Double(value.wrappedValue) },
                              set: { value.wrappedValue = Float($0) })
        self.same = -1
        self.global = Double(global)
    }

    var body: some View {
        if value == same {
            sameRow
                .controllerAccessibilityTargetID(id)
        } else {
            NumberRow(setting, value: $value,
                      accessory: NumberRowAccessory(
                          systemImage: "arrow.uturn.backward",
                          label: "Use the global value for %@",
                          isVisible: true,
                          action: { value = same }),
                      settings: settings)
                .controllerAccessibilityTargetID(id)
        }
    }

    private var sameRow: some View {
        HStack {
            Text(settings.localized(setting.title))
            Spacer()
            Text(PerGameText.same(globalText))
                .font(.callout.monospacedDigit())
                .foregroundStyle(.secondary)
                .lineLimit(dynamicTypeSize.isAccessibilitySize ? nil : 1)
                .layoutPriority(1)
            Button(settings.localized("Change"), action: change)
                .buttonStyle(.bordered)
                .controlSize(.small)
                .accessibilityLabel(changeLabel)
            SettingsInfoButton(title: setting.title, text: SettingsHelp.info(setting.title))
        }
        .contentShape(Rectangle())
        .controllerAccessibilityActionTarget(
            label: changeLabel,
            activationFeedback: .activate,
            action: change
        )
#if ARMSX2_PS2_MODE
        .ps2Row(id, settings.localized(setting.title), value: PerGameText.same(globalText)) { _ in .action { change() } }
        .ps2Details(nil, SettingsHelp.info(setting.title))
#endif
    }

    private var globalText: String { setting.format.text(global, settings: settings) }

    private var changeLabel: String {
        "\(settings.localized(setting.title)), \(settings.localized("Change"))"
    }

    // Clamped, because a hand-edited INI can hold a global value outside this control's range.
    private func change() {
        perGameOverrideWillActivate()
        value = min(max(global, setting.range.lowerBound), setting.range.upperBound)
    }
}
