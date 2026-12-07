// VirtualPadDynamicActionsSection.swift — aim, tap and automatic fire actions of the touch sticks
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

private enum DynamicActionRole {
    case aim
    case fire
    case holdFire
}

struct VirtualPadDynamicActionsSection: View {
    let automaticFireBlockedByHardcore: Bool

    @State private var settings = SettingsStore.shared
    @State private var dynamicSettings = SettingsStore.shared.dynamicThumbsticks

    private static func isShown(_ dynamic: SettingsStore.DynamicThumbsticks) -> Bool {
        dynamic.swipeCamera || (dynamic.dynamicThumbsticks
            && (dynamic.leftThumbstickActionsEnabled || dynamic.rightThumbstickActionsEnabled))
    }

    static func order(_ dynamic: SettingsStore.DynamicThumbsticks, blockedByHardcore: Bool) -> [String] {
        guard isShown(dynamic) else { return [] }
        var order: [String] = []
        if dynamic.swipeCamera { order.append("unhold-button") }
        order += ["hold-aim", "double-tap-aim"]
        if dynamic.doubleTapToHoldAim && !dynamic.actionsOnNonAimMode { order.append("single-tap-no-aim") }
        order.append("actions-no-aim")
        if dynamic.holdAimWhileSwipe || dynamic.doubleTapToHoldAim { order.append("aim-release-delay") }
        if dynamic.doubleTapToHoldAim { order.append("double-tap-window") }
        order += ["tap-fire", "tap-duration", "tap-tolerance", "auto-fire"]
        if !blockedByHardcore && dynamic.rapidTapFireEnabled {
            order += ["auto-fire-window", "auto-fire-taps", "auto-fire-interval", "auto-fire-drag", "auto-fire-release"]
            if !dynamic.releaseFireWhenTouchEnds { order.append("auto-fire-delay") }
        }
        return order.map { "settings.virtual-pad." + $0 }
    }

    var body: some View {
        if Self.isShown(dynamicSettings) {
            SettingsGroup("Dynamic Actions") {
                aimRows
                fireRows
                if automaticFireBlockedByHardcore {
                    SettingsNote("Automatic Fire is disabled while RetroAchievements Hardcore Mode is on.", warning: true)
                }
                automaticFireRows
            }
        }
    }

    @ViewBuilder
    private var aimRows: some View {
        if dynamicSettings.swipeCamera {
            SettingsPicker(
                "Trigger Button When Un-holding Swipe", id: "settings.virtual-pad.unhold-button",
                selection: $dynamicSettings.triggerButtonWhenUnholdingSwipe,
                options: [(-1, "Off")] + VirtualPadActionButton.allCases.map { ($0.rawValue, $0.title) },
                default: -1
            )
        }
        SettingsToggle(
            title("Hold Aim While Touching Camera", .aim), id: "settings.virtual-pad.hold-aim",
            isOn: Binding(
                get: { dynamicSettings.holdAimWhileSwipe },
                set: { dynamicSettings.setHoldAimWhileSwipe($0) }
            ),
            default: false
        )
        SettingsToggle(
            title("Double Tap to Hold Aim", .aim), id: "settings.virtual-pad.double-tap-aim",
            isOn: Binding(
                get: { dynamicSettings.doubleTapToHoldAim },
                set: { dynamicSettings.setDoubleTapToHoldAim($0) }
            ),
            default: false
        )
        if dynamicSettings.doubleTapToHoldAim && !dynamicSettings.actionsOnNonAimMode {
            SettingsToggle(
                "Enable Single-Tap Action on Non-Aim Mode", id: "settings.virtual-pad.single-tap-no-aim",
                isOn: Binding(
                    get: { dynamicSettings.singleTapActionAllowedInNonAimMode },
                    set: { dynamicSettings.singleTapActionOnNonAimMode = $0 }
                ),
                default: true
            )
        }
        SettingsToggle(
            "Enable Actions on Non-Aim Mode", id: "settings.virtual-pad.actions-no-aim",
            isOn: Binding(
                get: { dynamicSettings.actionsOnNonAimMode },
                set: { dynamicSettings.setActionsOnNonAimMode($0) }
            ),
            default: false
        )
        if dynamicSettings.holdAimWhileSwipe || dynamicSettings.doubleTapToHoldAim {
            DynamicControlSlider(
                title: title("Aim Release Delay", .aim), id: "settings.virtual-pad.aim-release-delay",
                value: $dynamicSettings.aimReleaseDelay,
                range: 0...2, step: 0.05, format: .seconds, defaultValue: 1.25
            )
        }
        if dynamicSettings.doubleTapToHoldAim {
            DynamicControlSlider(
                title: title("Double-Tap Window", .aim), id: "settings.virtual-pad.double-tap-window",
                value: $dynamicSettings.doubleTapWindow,
                range: 0.15...0.60, step: 0.01, format: .seconds, defaultValue: 0.28
            )
        }
    }

    @ViewBuilder
    private var fireRows: some View {
        SettingsToggle(title("Tap to Fire Single Shots", .fire), id: "settings.virtual-pad.tap-fire",
                       isOn: $dynamicSettings.tapToFire, default: true)
        DynamicControlSlider(
            title: title("Single-Shot Tap Duration", .fire), id: "settings.virtual-pad.tap-duration",
            value: $dynamicSettings.tapMaximumDuration,
            range: 0.10...0.60, step: 0.01, format: .seconds, defaultValue: 0.18
        )
        DynamicControlSlider(
            title: title("Single-Shot Travel Tolerance", .fire), id: "settings.virtual-pad.tap-tolerance",
            value: $dynamicSettings.tapTravelTolerance,
            range: 4...30, step: 1, format: .points, defaultValue: 12
        )
    }

    @ViewBuilder
    private var automaticFireRows: some View {
        SettingsToggle(
            title("Multiple Taps Enable Automatic Fire", .holdFire), id: "settings.virtual-pad.auto-fire",
            isOn: Binding(
                get: { dynamicSettings.rapidTapFireEnabled && !automaticFireBlockedByHardcore },
                set: { enabled in
                    guard !automaticFireBlockedByHardcore else { return }
                    dynamicSettings.rapidTapFireEnabled = enabled
                }
            ),
            default: automaticFireBlockedByHardcore ? nil : true
        )
        .disabled(automaticFireBlockedByHardcore)
        if !automaticFireBlockedByHardcore && dynamicSettings.rapidTapFireEnabled {
            DynamicControlSlider(
                title: title("Multiple-Tap Window", .holdFire), id: "settings.virtual-pad.auto-fire-window",
                value: $dynamicSettings.rapidTapWindow,
                range: 0.10...0.80, step: 0.01, format: .seconds, defaultValue: 0.28
            )
            DynamicControlSlider(
                title: title("Taps to Activate", .holdFire), id: "settings.virtual-pad.auto-fire-taps",
                value: Binding(
                    get: { Double(dynamicSettings.rapidTapActivationCount) },
                    set: { dynamicSettings.rapidTapActivationCount = Int($0.rounded()) }
                ),
                range: 2...5, step: 1, format: .taps, defaultValue: 2
            )
            DynamicControlSlider(
                title: title("Automatic Fire Interval", .holdFire), id: "settings.virtual-pad.auto-fire-interval",
                value: $dynamicSettings.automaticFireInterval,
                range: 0.06...0.50, step: 0.01, format: .seconds, defaultValue: 0.12
            )
            SettingsToggle(title("Extend Automatic Fire While Dragging", .holdFire),
                           id: "settings.virtual-pad.auto-fire-drag",
                           isOn: $dynamicSettings.extendFireWhileDragging, default: true)
            SettingsToggle(title("Release Fire When Touch Ends", .holdFire),
                           id: "settings.virtual-pad.auto-fire-release",
                           isOn: $dynamicSettings.releaseFireWhenTouchEnds, default: true)
            if !dynamicSettings.releaseFireWhenTouchEnds {
                DynamicControlSlider(
                    title: title("Fire Release Delay", .holdFire), id: "settings.virtual-pad.auto-fire-delay",
                    value: $dynamicSettings.fireReleaseDelay,
                    range: 0...1, step: 0.05, format: .seconds, defaultValue: 0
                )
            }
        }
    }

    /// The row name with the buttons the action presses, such as "Double-Tap Window (R1)".
    private func title(_ baseTitle: String, _ role: DynamicActionRole) -> String {
        var configuredButtons: [VirtualPadActionButton] = []
        if dynamicSettings.rightThumbstickActionsEnabled {
            configuredButtons.append(button(role, side: .right))
        }
        if dynamicSettings.leftThumbstickActionsEnabled {
            configuredButtons.append(button(role, side: .left))
        }
        if configuredButtons.isEmpty {
            configuredButtons.append(button(role, side: .right))
        }

        var seen: Set<VirtualPadActionButton> = []
        let buttonNames = configuredButtons.compactMap { button -> String? in
            guard seen.insert(button).inserted else { return nil }
            return settings.localized(button.title)
        }
        return "\(settings.localized(baseTitle)) (\(buttonNames.joined(separator: " / ")))"
    }

    private func button(_ role: DynamicActionRole, side: VirtualPadThumbstickSide) -> VirtualPadActionButton {
        switch role {
        case .aim: return dynamicSettings.aimButton(for: side)
        case .fire: return dynamicSettings.fireButton(for: side)
        case .holdFire: return dynamicSettings.holdFireButton(for: side)
        }
    }
}
