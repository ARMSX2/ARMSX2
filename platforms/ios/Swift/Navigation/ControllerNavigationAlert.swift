// ControllerNavigationAlert.swift — controller navigation alert
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import Foundation

struct ControllerNavigationAlertAction: Identifiable, Equatable {
    let id: String
    let title: String
    var systemImage: String? = nil
    var isDestructive = false
    var activationFeedback: MenuControllerFeedback = .activate
}

/// A stable controller-first confirmation surface. Unlike a system alert, its
/// selected row remains visible while the D-pad moves between actions.
struct ControllerNavigationAlert: View {
    let title: String
    var titleColour: Color? = nil
    var contentColour = Color.white
    var usesClearGlass = false
    var showsActionButtonBackgrounds = false
    var dimsBackground = true
    var bottomMargin: CGFloat = 0
    var stacksActions = false
    var progress: Progress? = nil
    let message: String
    let actions: [ControllerNavigationAlertAction]
    let selectedIndex: Int
    let onSelect: (Int) -> Void
    let onDismiss: () -> Void

    @Environment(\.verticalSizeClass) private var verticalSizeClass
    @Environment(\.controllerAccessibilityNavigationActive) private var sharedNavigationActive
    @Environment(\.menuControllerInputRouter) private var controllerInput
    @Environment(\.uiAccentColour) private var accentColour
    @Environment(\.uiCriticalTextColour) private var criticalTextColour

    private var showsControllerSelection: Bool {
        controllerInput?.hasConnectedController == true
            && controllerInput?.isControllerNavigationEnabled == true
    }

    /// A question's few answers look like buttons. A long menu stays a list.
    private var showsButtonShapes: Bool { showsActionButtonBackgrounds || actions.count < 4 }

    var body: some View {
        GeometryReader { proxy in
            let isCompact = verticalSizeClass == .compact || proxy.size.height < 500
            let panelWidth = min(isCompact ? 390 : 430, max(280, proxy.size.width - 32))

            ZStack {
                Group {
                    if dimsBackground {
                        OverlayTheme.scrimBase.opacity(
                            isCompact
                                ? OverlayTheme.scrimPhoneLandscape
                                : OverlayTheme.scrimPhonePortrait
                        )
                    } else {
                        // Alerts launched from the game context menu retain a
                        // modal hit shield without painting a second tint.
                        Color.clear
                    }
                }
                    .ignoresSafeArea()
                    .contentShape(Rectangle())
                    .onTapGesture {
                        controllerInput?.playFeedback(.back)
                        onDismiss()
                    }
                    .zIndex(0)

                // Keep ordinary confirmations at their intrinsic height; a greedy
                // ScrollView fallback made one-line alerts nearly fullscreen.
                Group {
                    // Eight rows or more can be taller than a phone on its side.
                    if actions.count > 7 {
                        ViewThatFits(in: .vertical) {
                            panel(isCompact: isCompact)
                            panel(isCompact: isCompact, scrolls: true)
                        }
                    } else {
                        panel(isCompact: isCompact)
                    }
                }
                .frame(width: panelWidth)
                .environment(
                    \.clearLiquidGlassUIEnabled,
                    usesClearGlass
                )
                .overlay {
                    RoundedRectangle(cornerRadius: 26, style: .continuous)
                        .stroke(Color.primary.opacity(0.12), lineWidth: 0.7)
                }
                .shadow(color: .black.opacity(0.24), radius: 22, y: 10)
                .padding(.top, 10)
                .padding(.bottom, bottomMargin)
                .zIndex(1)
            }
        }
        .zIndex(20_000)
        .accessibilityElement(children: .contain)
        .accessibilityLabel(title)
        .accessibilityAddTraits(.isModal)
        .accessibilityAction(.escape) {
            controllerInput?.playFeedback(.back)
            onDismiss()
        }
        .onAppear {
            // Every app-owned prompt gets a lightweight presentation pulse;
            // its owner remains responsible for the semantic sound (toast,
            // no-JIT, stop, and so on).
            controllerInput?.playTouchHaptics(.contextMenu)
        }
    }

    private func panel(isCompact: Bool, scrolls: Bool = false) -> some View {
        OverlayPanelScaffold(usesRegularGlass: !usesClearGlass) {
            panelContent(isCompact: isCompact, scrolls: scrolls)
                .padding(isCompact ? 14 : 20)
        }
        .fixedSize(horizontal: false, vertical: !scrolls)
    }

    private func panelContent(isCompact: Bool, scrolls: Bool) -> some View {
        VStack(alignment: .leading, spacing: isCompact ? 8 : 14) {
            Text(title)
                .font(isCompact ? .headline : .title3.weight(.semibold))
                .foregroundStyle(titleColour ?? contentColour)
            if !message.isEmpty {
                Text(message)
                    .font(isCompact ? .caption : .callout)
                    .foregroundStyle(contentColour.opacity(0.84))
                    .fixedSize(horizontal: false, vertical: true)
            }
            if let progress {
                ProgressView(progress)
                    .foregroundStyle(contentColour)
                    .tint(accentColour)
            }
            if actions.count == 2, !stacksActions {
                HStack(spacing: 6) { alertActionButtons(isCompact: isCompact) }
            } else if scrolls {
                ScrollViewReader { reader in
                    ScrollView {
                        VStack(spacing: isCompact ? 3 : 6) { alertActionButtons(isCompact: isCompact) }
                    }
                    // The page's own margins are for the tab bar.
                    .contentMargins(.vertical, 0, for: .scrollContent)
                    .onChange(of: selectedIndex) { _, index in
                        if actions.indices.contains(index) { reader.scrollTo(actions[index].id, anchor: .center) }
                    }
                }
            } else {
                VStack(spacing: isCompact ? 3 : 6) { alertActionButtons(isCompact: isCompact) }
            }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
    }

    @ViewBuilder
    private func alertActionButtons(isCompact: Bool) -> some View {
                ForEach(Array(actions.enumerated()), id: \.element.id) { index, action in
                    let isSelected = !sharedNavigationActive
                        && showsControllerSelection
                        && selectedIndex == index
                    let buttonTint = actionButtonTint(action)
                    Button {
                        controllerInput?.playFeedback(action.activationFeedback)
                        onSelect(index)
                    } label: {
                        HStack(spacing: 10) {
                            if let systemImage = action.systemImage {
                                Image(systemName: systemImage)
                                    .font(.body.weight(.semibold))
                                    .foregroundStyle(
                                        showsButtonShapes && action.isDestructive ? .white
                                            : action.isDestructive ? criticalTextColour : accentColour
                                    )
                                    .frame(width: 22)
                            }
                            Text(action.title)
                            .font(
                                (isCompact ? Font.callout : .body)
                                    .weight(isSelected ? .semibold : .regular)
                            )
                            .controllerFocusedTextColor(
                                normal: action.isDestructive && !showsButtonShapes
                                    ? criticalTextColour
                                    : contentColour,
                                allowsFocusedBlue: false
                            )
                            if action.systemImage != nil
                                || !showsButtonShapes {
                                Spacer(minLength: 0)
                            }
                        }
                            .frame(
                                maxWidth: .infinity,
                                alignment: showsButtonShapes
                                    ? .center
                                    : .leading
                            )
                            .padding(.horizontal, 12)
                            // Keep Apple's 44-point minimum without the oversized panels a
                            // 48/52-point row produced; the Button stays full width.
                            .frame(minHeight: 44)
                            .contentShape(
                                RoundedRectangle(
                                    cornerRadius: 11,
                                    style: .continuous
                                )
                            )
                            .background {
                                RoundedRectangle(cornerRadius: 11, style: .continuous)
                                    .fill(
                                        showsButtonShapes
                                            ? action.isDestructive ? AnyShapeStyle(OverlayTheme.stopRed)
                                                : AnyShapeStyle(isSelected ? .black.opacity(0.24) : buttonTint.opacity(0.14))
                                            : AnyShapeStyle(isSelected ? Color.black.opacity(0.24) : .clear)
                                    )
                            }
                            .overlay {
                                if showsButtonShapes {
                                    RoundedRectangle(
                                        cornerRadius: 11,
                                        style: .continuous
                                    )
                                    .stroke(buttonTint.opacity(0.48), lineWidth: 0.8)
                                }
                            }
                            .controllerFocusBoxPresentation(isVisible: isSelected, cornerRadius: 11)
                    }
                    .buttonStyle(.plain)
                    .frame(maxWidth: .infinity)
                    .controllerAccessibilityActionTarget(
                        id: "alert.action.\(action.id)",
                        label: action.title,
                        focusedColor: action.isDestructive && !showsButtonShapes
                            ? criticalTextColour
                            : contentColour,
                        activationFeedback: action.activationFeedback
                    ) {
                        onSelect(index)
                    }
                    .focusEffectDisabled()
                    .accessibilityAddTraits(isSelected ? .isSelected : [])
                    .controllerNavigationOrbTarget(
                        id: "alert.\(action.id)",
                        isActive: isSelected,
                        palette: action.isDestructive ? .red : .blue,
                        inset: 2,
                        orbScale: 0.78,
                        priority: 200
                    )
                }
    }

    private func actionButtonTint(
        _ action: ControllerNavigationAlertAction
    ) -> Color {
        if action.isDestructive {
            return criticalTextColour
        }
        switch action.id {
        case "apply", "ok":
            return accentColour
        default:
            return contentColour
        }
    }
}
