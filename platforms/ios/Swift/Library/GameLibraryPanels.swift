// GameLibraryPanels.swift — The library's floating panels: per-game settings, Game Info and Disc Path
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

/// Uses the same bounded command-deck presentation as the in-emulation Quick
/// Menu route. Keeping this in a full-screen presentation removes the sheet's
/// detent scroll view and isolates the retained Game Library from touch and
/// right-stick scrolling while per-game controls are active.
struct LibraryPerGameSettingsOverlay: View {
    let game: ISOEntry
    let preloadedSettings: [ARMSX2PerGameKey: Any]?
    let initiallySelectsShaders: Bool
    let controllerInput: MenuControllerInputRouter?
    let onDone: () -> Void

    var body: some View {
        GameOverlayContainer(
            frameMode: .landscapePanel,
            dimsBackground: false
        ) { _ in
            PerGameSettingsPanel(
                game: game,
                preloadedSettings: preloadedSettings,
                initiallySelectsShaders: initiallySelectsShaders,
                controllerInput: controllerInput,
                onDone: onDone
            )
        }
        .background(Color.clear)
        .lightweightLiveWallpaperWhilePresented()
    }
}

/// Library destinations use a transparent full-screen presentation so the
/// system sheet dimmer cannot darken the game library. The invisible outer
/// surface still blocks and dismisses touch input; only the destination window
/// is visible.
struct GameLibraryForegroundPanel<Content: View>: View {
    let maximumWidth: CGFloat
    let maximumHeight: CGFloat
    let onDismiss: () -> Void
    private let content: Content

    init(
        maximumWidth: CGFloat,
        maximumHeight: CGFloat,
        onDismiss: @escaping () -> Void,
        @ViewBuilder content: () -> Content
    ) {
        self.maximumWidth = maximumWidth
        self.maximumHeight = maximumHeight
        self.onDismiss = onDismiss
        self.content = content()
    }

    var body: some View {
        GeometryReader { proxy in
            let width = min(maximumWidth, max(280, proxy.size.width - 32))
            let height = min(maximumHeight, max(300, proxy.size.height - 32))

            ZStack {
                Color.clear
                    .ignoresSafeArea()
                    .contentShape(Rectangle())
                    .onTapGesture(perform: onDismiss)

                content
                    .contextMenuPanelTextAppearance(text: .white)
                    .frame(width: width, height: height)
                    .clipShape(
                        RoundedRectangle(cornerRadius: 26, style: .continuous)
                    )
                    .overlay {
                        RoundedRectangle(
                            cornerRadius: 26,
                            style: .continuous
                        )
                        .stroke(Color.primary.opacity(0.12), lineWidth: 0.7)
                    }
                    .shadow(color: .black.opacity(0.24), radius: 22, y: 10)
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity)
        }
        .ignoresSafeArea(.container, edges: .all)
    }
}

struct GameInfoPanel: View {
    @Environment(\.dismiss) private var dismiss
    @State private var settings = SettingsStore.shared

    let game: ISOEntry
    @State private var achievements: [ARMSX2RAStateKey: Any]?
    @State private var achievementsLoaded = false
    @State private var linkCopied = false
    private let achievementsEnabled =
        (ARMSX2Bridge.retroAchievementsState()[.enabled] as? NSNumber)?.boolValue ?? false

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    HStack(spacing: 14) {
                        CoverThumbnailView(
                            gameName: game.name,
                            coverURL: game.coverURL,
                            coverSignature: game.coverSignature,
                            width: 84,
                            height: 126
                        )

                        VStack(alignment: .leading, spacing: 6) {
                            Text(game.displayName.keepingDashes)
                                .font(.headline)
                            Text(game.name)
                                .font(.caption)
                                .panelSmallPrint()
                                .textSelection(.enabled)
                        }
                    }
                    .padding(.vertical, 4)
                }

                Section(settings.localized("Disc")) {
                    LabeledContent(settings.localized("Region")) {
                        Text(regionDisplay).panelSmallPrint()
                    }
                    LabeledContent(settings.localized("Serial")) {
                        Text(metadataValue(.serial)).panelSmallPrint()
                            .textSelection(.enabled)
                    }
                    LabeledContent(settings.localized("CRC")) {
                        Text(metadataValue(.crc)).panelSmallPrint()
                            .textSelection(.enabled)
                    }
                    LabeledContent(settings.localized("Format")) {
                        Text(game.name.pathExtensionLabel).panelSmallPrint()
                    }
                    LabeledContent(settings.localized("Size")) {
                        Text(game.sizeLabel).panelSmallPrint()
                    }
                }

                if achievementsEnabled, game.fileURL != nil {
                    Section("RetroAchievements") {
                        LabeledContent(settings.localized("Progress")) {
                            if achievementsLoaded {
                                Text(achievementsText)
                            } else {
                                ProgressView()
                            }
                        }
                    }
                }

                Section {
                    Button {
                        UIPasteboard.general.string = ARMSX2DeepLinkHandler.launchURL(forISO: game.name)
                        linkCopied = true
                    } label: {
                        Label(settings.localized(linkCopied ? "Launch Link Copied" : "Copy Launch Link"),
                              systemImage: linkCopied ? "checkmark" : "doc.on.doc")
                    }
                }

                Section(settings.localized("File")) {
                    Text(game.fileURL?.path ?? settings.localized("File path unavailable"))
                        .font(.caption)
                        .panelSmallPrint()
                        .textSelection(.enabled)
                }
            }
            .scrollContentBackground(.hidden)
            .navigationTitle(settings.localized("Game Info"))
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button(settings.localized("Done")) {
                        dismiss()
                    }
                }
            }
        }
        .clipShape(.rect(cornerRadius: 26, style: .continuous))
        .overlayPanelSurface()
        .task {
            guard achievementsEnabled, let path = game.fileURL?.path else { return }
            ARMSX2Bridge.fetchRetroAchievementsProgress(forImage: path) { progress in
                achievements = progress
                achievementsLoaded = true
            }
        }
    }

    private var achievementsText: String {
        guard let achievements else { return settings.localized("Unavailable") }
        let number = { (key: ARMSX2RAStateKey) in (achievements[key] as? NSNumber)?.intValue }
        guard number(.gameId) != 0 else { return settings.localized("No achievements for this disc") }
        guard let unlocked = number(.unlockedAchievements) else {
            return settings.localized("Log in to see your progress")
        }
        guard let total = number(.totalAchievements) else { return settings.localized("Not started") }
        let hardcore = number(.unlockedHardcore) ?? 0
        let text = String(format: settings.localized("%d of %d"), unlocked, total)
        return hardcore > 0 ? text + " · " + String(format: settings.localized("%d in Hardcore"), hardcore) : text
    }

    private var regionDisplay: String {
        let region = metadataValue(.region)
        let flag = RegionFlag.emoji(for: region)
        return flag.isEmpty ? region : "\(flag) \(region)"
    }

    private func metadataValue(_ key: ARMSX2GameLibraryKey) -> String {
        let value = game.metadata[key]?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        return value.isEmpty ? settings.localized("Unknown") : value
    }
}

struct DiscLinkPicker: View {
    @Environment(\.dismiss) private var dismiss
    @State private var settings = SettingsStore.shared

    let discs: [ISOEntry]
    let linkedPath: String?
    let onSelect: (ISOEntry?) -> Void

    var body: some View {
        NavigationStack {
            List {
                if linkedPath != nil {
                    Button(settings.localized("Remove Disc Link"), role: .destructive) {
                        onSelect(nil)
                        dismiss()
                    }
                }
                if discs.isEmpty {
                    Text(settings.localized("No disc images found. Import an ISO first, then link it here."))
                        .panelSmallPrint()
                } else {
                    ForEach(discs) { disc in
                        Button {
                            onSelect(disc)
                            dismiss()
                        } label: {
                            HStack {
                                VStack(alignment: .leading, spacing: 2) {
                                    Text(disc.displayName)
                                    if disc.displayName != disc.name {
                                        Text(disc.name)
                                            .font(.caption)
                                            .panelSmallPrint()
                                    }
                                }
                                Spacer(minLength: 8)
                                if isLinked(disc) {
                                    Image(systemName: "checkmark").foregroundStyle(.tint)
                                }
                            }
                            .contentShape(Rectangle())
                        }
                        .buttonStyle(.plain)
                        .accessibilityAddTraits(isLinked(disc) ? .isSelected : [])
                    }
                }
            }
            .scrollContentBackground(.hidden)
            .navigationTitle(settings.localized("Disc Path"))
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button(settings.localized("Cancel")) { dismiss() }
                }
            }
        }
        .clipShape(.rect(cornerRadius: 26, style: .continuous))
        .overlayPanelSurface()
    }

    /// Linking a playlist stores its first disc.
    private func isLinked(_ disc: ISOEntry) -> Bool {
        guard let linkedPath else { return false }
        let linked = URL(fileURLWithPath: linkedPath).standardizedFileURL
        return disc.fileURL?.standardizedFileURL == linked
            || disc.discs.count > 1 && (disc.discs[0] as NSString).lastPathComponent == linked.lastPathComponent
    }
}
