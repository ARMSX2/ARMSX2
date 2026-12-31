// SkinPickerPanel.swift — picks a game's controller skin from a grid, in the library and in the game
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct SkinPickerPanel: View {
    let controllerInput: MenuControllerInputRouter?
    let gameName: String
    var message: String?
    let proposals: [AutomaticCustomSkinProposal]
    @Binding var selection: Int
    @Binding var setsLayout: Bool
    /// Set when a launch waits for the answer, where Cancel starts the game with the skin it has.
    var doNotShowAgain: Binding<Bool>?
    let onApply: () -> Void
    let onCancel: () -> Void
    let onDismiss: () -> Void
    @State private var settings = SettingsStore.shared

    var body: some View {
        GameLibraryForegroundPanel(maximumWidth: 720, maximumHeight: 720, onDismiss: onDismiss) {
            NavigationStack {
                ScrollView {
                    VStack(alignment: .leading, spacing: 12) {
                        // Between the two buttons of the bar the title would be cut off.
                        Text(settings.localized("Per-Game Custom Skin"))
                            .font(.title2.bold())
                            .accessibilityAddTraits(.isHeader)
                        Text(gameName)
                            .font(.headline)
                        if let message {
                            Text(settings.localized(message))
                                .font(.subheadline)
                                .panelSmallPrint()
                        }
                        toggle("Set custom layout", id: "layout", isOn: $setsLayout)
                            .disabled(!canSetLayout)
                        if let doNotShowAgain {
                            toggle("Do not show this again", id: "do-not-show", isOn: doNotShowAgain)
                        }
                        LazyVGrid(columns: [GridItem(.adaptive(minimum: 150), spacing: 12)], spacing: 12) {
                            ForEach(Array(proposals.enumerated()), id: \.element.skinID) { index, proposal in
                                tile(proposal, index: index)
                            }
                        }
                    }
                    .padding(16)
                }
                .toolbarBackground(.hidden, for: .navigationBar)
                .navigationBarTitleDisplayMode(.inline)
                .toolbar {
                    ToolbarItem(placement: .cancellationAction) {
                        button(doNotShowAgain == nil ? "Cancel" : "Cancel and Launch", id: "cancel", action: onCancel)
                    }
                    ToolbarItem(placement: .confirmationAction) {
                        button("Apply", id: "apply", action: onApply)
                    }
                }
            }
            .clearNavigationContainerBackground()
            .overlayPanelSurface()
            .controllerAccessibilityNavigation(
                controllerInput: controllerInput,
                scopeKey: "skin-picker",
                priority: 640,
                onBack: {
                    onDismiss()
                    return true
                },
                preferredInitialFocusLabel: proposals.indices.contains(selection) ? tileID(proposals[selection]) : nil
            )
        }
        .preferredColorScheme(.dark)
    }

    /// A skin from the catalog brings its layout with the download.
    private var canSetLayout: Bool {
        proposals.indices.contains(selection) && (proposals[selection].layoutPresetID != nil || proposals[selection].isCatalogListing)
    }

    private func toggle(_ title: String, id: String, isOn: Binding<Bool>) -> some View {
        Toggle(settings.localized(title), isOn: isOn)
            .controllerAccessibilityToggleTarget(id: "skin-picker.\(id)", label: settings.localized(title), isOn: isOn)
    }

    private func button(_ title: String, id: String, action: @escaping () -> Void) -> some View {
        Button(settings.localized(title), action: action)
            .controllerAccessibilityActionTarget(id: "skin-picker.\(id)", label: settings.localized(title), action: action)
    }

    private func tileID(_ proposal: AutomaticCustomSkinProposal) -> String { "skin-picker.skin.\(proposal.skinID)" }

    private func tile(_ proposal: AutomaticCustomSkinProposal, index: Int) -> some View {
        let isSelected = index == selection
        let name = settings.localized(proposal.skinName)
        return SkinTile(name: name, isSelected: isSelected, isDownload: proposal.isCatalogListing, artwork: { artwork(proposal) }) {
            selection = index
        }
        .controllerAccessibilityActionTarget(id: tileID(proposal), label: name) { selection = index }
    }

    /// An installed skin draws itself, so only a skin that still has to download needs its picture.
    @ViewBuilder private func artwork(_ proposal: AutomaticCustomSkinProposal) -> some View {
        if let descriptor = VPadSkinLibraryStore.shared.descriptor(id: proposal.skinID) {
            ControllerSkinArtworkPreview(descriptor: descriptor)
        } else {
            AsyncImage(url: AutomaticCustomSkinManager.shared.previewURL(for: proposal)) { image in
                image.resizable().scaledToFit()
            } placeholder: {
                Image(systemName: "gamecontroller").font(.title2)
            }
        }
    }
}

/// A skin's picture with its name, and a check mark on the chosen one.
struct SkinTile<Artwork: View>: View {
    let name: String
    let isSelected: Bool
    var isDownload = false
    var cornerRadius: CGFloat = 14
    @ViewBuilder let artwork: Artwork
    let onSelect: () -> Void
    @Environment(\.uiAccentColour) private var accent

    var body: some View {
        Button(action: onSelect) {
            VStack(spacing: 6) {
                artwork
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                    .aspectRatio(2, contentMode: .fit)
                    .clipped()
                    .accessibilityHidden(true)
                HStack {
                    Text(name)
                        .font(.subheadline.weight(.semibold))
                        .lineLimit(2, reservesSpace: true)
                        .frame(maxWidth: .infinity, alignment: .leading)
                    if isSelected {
                        Image(systemName: "checkmark.circle.fill").foregroundStyle(accent)
                    } else if isDownload {
                        Image(systemName: "icloud.and.arrow.down").panelSmallPrint()
                    }
                }
            }
            .padding(8)
            .background(.primary.opacity(0.07), in: .rect(cornerRadius: cornerRadius))
            .overlay {
                RoundedRectangle(cornerRadius: cornerRadius).strokeBorder(isSelected ? accent : .clear, lineWidth: 2)
            }
            .contentShape(.rect)
        }
        .buttonStyle(.plain)
        .accessibilityAddTraits(isSelected ? .isSelected : [])
    }
}
