// GameListView.swift — ROM list with favorites
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import PhotosUI
import UniformTypeIdentifiers
import UIKit
import Observation

struct GameListView: View {
    let embeddedInMenuNavigation: Bool
    let ownsEmbeddedMenuToolbar: Bool
    let controllerInput: MenuControllerInputRouter?
    let onRenamePresentationChanged: (Bool) -> Void

    init(
        embeddedInMenuNavigation: Bool = false,
        ownsEmbeddedMenuToolbar: Bool = true,
        controllerInput: MenuControllerInputRouter? = nil,
        onRenamePresentationChanged: @escaping (Bool) -> Void = { _ in }
    ) {
        self.embeddedInMenuNavigation = embeddedInMenuNavigation
        self.ownsEmbeddedMenuToolbar = ownsEmbeddedMenuToolbar
        self.controllerInput = controllerInput
        self.onRenamePresentationChanged = onRenamePresentationChanged
    }

    @State private var appState = AppState.shared
    @State private var settings = SettingsStore.shared
    @State private var logoStore = ARMSX2LogoStore.shared
    @State private var fileImporter = FileImportHandler.shared
    @State private var coverStore = CoverStore.shared
    @State private var externalLibrary = ExternalGameLibrary.shared
    @Environment(\.menuTabIsActive) private var menuTabIsActive
    // controllerInput is nil under touch; this shared one only arbitrates the L2/R2 backdrop gesture.
    @Environment(\.menuControllerInputRouter)
    private var sharedMenuControllerInput
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    // Card text uses fixed point sizes, so this carries Larger Text into them.
    @ScaledMetric(relativeTo: .body) private var dynamicTypeTextScale: CGFloat = 1
    @Environment(\.dynamicTypeSize) private var dynamicTypeSize
    @Environment(\.layoutDirection) private var layoutDirection
    @Environment(\.verticalSizeClass) private var verticalSizeClass
    @Environment(\.menuTabBarContentMargin) private var tabBarMargin
    @Environment(\.uiAccentColour) private var accentColour
    @State private var stopConfirmationAnchor: StopConfirmationAnchor?
    @State private var appearance = GameLibraryAppearance.shared
    @State private var library = GameLibraryModel.shared
    @State private var controller = GameLibraryControllerCoordinator()
    @AppStorage("ARMSX2iOSGameMenuHintShown") private var menuHintShown = false
    // SettingsStore owns background configuration; the shared container renders it.
    private var hasCustomBackground: Bool { settings.hasCustomBackground }

    private var hideGamesScreenTitle: Bool {
        appearance.activeHideGamesScreenTitleBinding(isLandscape: controller.usesLandscapeGameCardScale).wrappedValue
    }

    private var useGamesLogo: Bool {
        appearance.activeUseGamesLogoBinding(isLandscape: controller.usesLandscapeGameCardScale).wrappedValue && logoStore.hasLogo
    }

    private var resolvedGameLibraryVerticalPosition: CGFloat {
        // The layouts always sat 13 below SwiftUI's zero; the control still reads zero there.
        let calibratedPosition =
            appearance.activeGameLibraryVerticalPositionBinding(isLandscape: controller.usesLandscapeGameCardScale).wrappedValue + 13
        return CGFloat(
            min(
                max(calibratedPosition, -160),
                160
            )
        )
    }

    private var resolvedGameNameTextScale: CGFloat {
        CGFloat(
            min(max(appearance.activeGameNameTextScaleBinding(isLandscape: controller.usesLandscapeGameCardScale).wrappedValue, 0.75), 1.5)
        ) * min(dynamicTypeTextScale, 2.35)
    }

    private var resolvedGameInfoTextScale: CGFloat {
        CGFloat(
            min(max(appearance.activeGameInfoTextScaleBinding(isLandscape: controller.usesLandscapeGameCardScale).wrappedValue, 0.75), 1.5)
        ) * min(dynamicTypeTextScale, 2.35)
    }

    private var resolvedGameCoverCornerRadius: CGFloat {
        CGFloat(min(max(appearance.activeGameCoverCornerRadiusBinding(isLandscape: controller.usesLandscapeGameCardScale).wrappedValue, 0), 28))
    }

    private var resolvedFocusedGameCardScale: CGFloat {
        1.10
    }

    private var resolvedFocusedGameCardLift: CGFloat {
        16
    }

    private var resolvedGameCoverShadowStrength: CGFloat {
        CGFloat(min(max(appearance.activeGameCoverShadowStrengthBinding(isLandscape: controller.usesLandscapeGameCardScale).wrappedValue, 0), 2))
    }

    private var resolvedGameCoverOpacity: Double {
        min(max(appearance.activeGameCoverOpacityBinding(isLandscape: controller.usesLandscapeGameCardScale).wrappedValue, 0.35), 1)
    }

    private var cardStyle: GameLibraryCardStyle {
        let paletteColors = settings.appearance.controllerFocusBoxCustomColor.map {
            [$0.color]
        } ?? settings.appearance.controllerFocusBoxPalette.colors
        let primaryGlow = paletteColors.first ?? accentColour
        return GameLibraryCardStyle(
            resolvedGameCardScale: controller.resolvedGameCardScale,
            resolvedGameCardWidthScale: controller.resolvedGameCardWidthScale,
            resolvedGameCardHeightScale: controller.resolvedGameCardHeightScale,
            resolvedGameCardGapScale: controller.resolvedGameCardGapScale,
            resolvedGameCardContentPaddingScale: controller.resolvedGameCardContentPaddingScale,
            resolvedGameCardVerticalPaddingScale: controller.resolvedGameCardVerticalPaddingScale,
            resolvedGameCardTextSpacingScale: controller.resolvedGameCardTextSpacingScale,
            resolvedGameCardCornerRadius: controller.resolvedGameCardCornerRadius,
            resolvedGameLibraryVerticalPosition: resolvedGameLibraryVerticalPosition,
            resolvedGameNameTextScale: resolvedGameNameTextScale,
            resolvedGameInfoTextScale: resolvedGameInfoTextScale,
            resolvedGameCoverCornerRadius: resolvedGameCoverCornerRadius,
            resolvedGameCoverShadowStrength: resolvedGameCoverShadowStrength,
            resolvedGameCoverOpacity: resolvedGameCoverOpacity,
            resolvedFocusedGameCardScale: resolvedFocusedGameCardScale,
            resolvedFocusedGameCardLift: resolvedFocusedGameCardLift,
            hideGameName: controller.hideGameName,
            hideGameInfo: controller.hideGameInfo,
            hideFavoriteButton: controller.hideFavoriteButton,
            hideRegionFlag: controller.hideRegionFlag,
            hideRunningIndicator: controller.hideRunningIndicator,
            singleLineGameNames: controller.singleLineGameNames,
            isVeryLargeText: dynamicTypeSize.isAccessibilitySize,
            runningLabel: settings.localized("Running"),
            externalLabel: settings.localized("External"),
            ownSettingsLabel: settings.localized("Has its own settings"),
            regionLabel: settings.localized("Region"),
            addToFavoritesLabel: settings.localized("Add to Favourites"),
            removeFromFavoritesLabel: settings.localized("Remove from Favourites"),
            contextMenuLabel: settings.localized("Menu"),
            favoriteGlowEnabled: settings.appearance.favoriteGlowingEffectEnabled,
            glowPrimaryColor: primaryGlow,
            glowSecondaryColor: paletteColors.dropFirst().first ?? primaryGlow
        )
    }

    private var showsPageOwnedLargeTitle: Bool {
        !hideGamesScreenTitle
            && !useGamesLogo
            && embeddedInMenuNavigation
            && verticalSizeClass != .compact
            && UIDevice.current.userInterfaceIdiom == .phone
    }

    private func libraryPresentationIdentity(
        for containerSize: CGSize
    ) -> String {
        let orientation = containerSize.width > containerSize.height
            ? "landscape"
            : "portrait"

        if library.games.isEmpty && controller.displayedRunningGameName == nil {
            return "empty-\(orientation)"
        }
        if appearance.libraryLayout != "grid" {
            return "list-\(orientation)"
        }
        if orientation == "landscape" && appearance.landscapeCoverFlowEnabled {
            return "cover-flow-landscape"
        }
        return "grid-\(orientation)"
    }

    @ViewBuilder
    private func libraryPage(folder: LibraryLayout.Folder?, size: CGSize) -> some View {
        if library.games.isEmpty && controller.displayedRunningGameName == nil {
            GameLibraryEmptyLayout(
                controller: controller,
                containerSize: size,
                controllerInput: controllerInput,
                showsPageOwnedLargeTitle: showsPageOwnedLargeTitle && folder == nil,
                useGamesLogo: useGamesLogo,
                hasCustomBackground: hasCustomBackground
            )
        } else if appearance.libraryLayout == "grid" && size.width > size.height && appearance.landscapeCoverFlowEnabled {
            GameLibraryCoverFlowLayout(
                library: library,
                items: library.arrangement.items,
                controller: controller,
                style: cardStyle,
                containerSize: size,
                controllerInput: controllerInput,
                displayedRunningGameName: folder == nil ? controller.displayedRunningGameName : nil,
                hasCustomBackground: hasCustomBackground
            )
        } else if appearance.libraryLayout == "grid" || controller.usesTwoColumnList {
            GameLibraryGridLayout(
                library: library,
                items: library.arrangement.items,
                controller: controller,
                style: cardStyle,
                containerSize: size,
                controllerInput: controllerInput,
                displayedRunningGameName: folder == nil ? controller.displayedRunningGameName : nil,
                showsPageOwnedLargeTitle: showsPageOwnedLargeTitle && folder == nil,
                useGamesLogo: useGamesLogo,
                hasCustomBackground: hasCustomBackground,
                rows: controller.usesTwoColumnList
            )
        } else {
            GameLibraryListLayout(
                library: library,
                items: library.arrangement.items,
                controller: controller,
                style: cardStyle,
                controllerInput: controllerInput,
                displayedRunningGameName: folder == nil ? controller.displayedRunningGameName : nil,
                showsPageOwnedLargeTitle: showsPageOwnedLargeTitle && folder == nil,
                useGamesLogo: useGamesLogo,
                hasCustomBackground: hasCustomBackground
            )
#if targetEnvironment(macCatalyst)
            .listStyle(.inset)
#endif
        }
    }

    /// Waits for what covers the library, such as the result of the first import.
    private var showsMenuHint: Bool {
        !menuHintShown && menuTabIsActive && !library.games.isEmpty
            && sharedMenuControllerInput?.hasConnectedController != true
            && !fileImporter.showImportAlert && fileImporter.copying == nil
            && GameSession.shared.pendingJITGameBoot == nil && GameSession.shared.bootDisclaimerMessage == nil
            && ControllerPrompt.shared.request == nil
            && library.arrangement.openFolder == nil && !library.arrangement.isEditing
            && !controller.controllerNavigationPresentationActive
    }

    private var menuHint: some View {
        Text(settings.localized("Hold a game in the library to open its menu, with its settings, cover, saves and cheats."))
            .font(.subheadline)
            .foregroundStyle(OverlayTheme.textPrimary)
            .multilineTextAlignment(.center)
            .fixedSize(horizontal: false, vertical: true)
            .padding(.horizontal, 12)
            .padding(.vertical, 8)
            .background(OverlayFrostBackground().clipShape(.rect(cornerRadius: 14, style: .continuous)))
            .frame(maxWidth: 360)
            .padding(.horizontal, 16)
            .padding(.bottom, tabBarMargin + 8)
            .allowsHitTesting(false)
            .transition(.opacity)
            .task {
                try? await Task.sleep(for: .seconds(8))
                if !Task.isCancelled { menuHintShown = true }
            }
    }

    private var isShort: Bool { verticalSizeClass == .compact }

    var body: some View {
        // A concrete type before the modifier chain keeps the Release type-check in budget.
        let presentation = OptionalMenuNavigationStack(
            embedded: embeddedInMenuNavigation
        ) {
            ZStack {
                if hasCustomBackground {
                    MenuBackgroundLayer(isActive: menuTabIsActive)
                        .zIndex(0)
                }

                if controller.renameTarget == nil {
                    GeometryReader { geo in
                        // Before the card settings below read the orientation; onChange runs a pass late.
                        let _ = controller.seedLibraryContainerSize(geo.size)
                        let folder = library.arrangement.openFolder
                        ZStack {
                            libraryPage(folder: folder, size: geo.size)
                                .environment(\.uiAccentColour, folder?.color?.color ?? accentColour)
                                // A stable identity per page, so rotation never reuses the old scroll offset.
                                .id(libraryPresentationIdentity(for: geo.size) + (folder?.id ?? ""))
                                // A list that scales is back at its top once the animation ends.
                                .transition(reduceMotion || appearance.libraryLayout != "grid"
                                    ? .opacity : .scale(scale: 0.88).combined(with: .opacity))
                        }
                        .animation(.smooth(duration: reduceMotion ? 0.15 : 0.3), value: folder?.id)
                        // A game let go between two tiles goes where the tiles already made room.
                        .onDrop(of: [.data], delegate: LibraryDrop(
                            arrangement: library.arrangement,
                            dropped: { controller.dropLibraryItem() }
                        ))
                        .background { LibraryDragWatcher(arrangement: library.arrangement) }
                        .frame(maxWidth: .infinity, maxHeight: .infinity)
                        .onAppear {
                            pushControllerContext()
                            controller.handleLibraryContainerAppear(geo: geo)
                        }
                        .onChange(of: geo.size) { previousSize, size in
                            pushControllerContext()
                            controller.handleLibraryContainerSizeChange(previousSize, size)
                        }
                    }
                    // Otherwise the Cover Source keyboard shortens the library and portrait switches to cover flow.
                    .ignoresSafeArea(.keyboard)
                    // A phone in landscape has room beside the tab bar, and none above it.
                    .overlay(alignment: isShort ? .bottomLeading : .bottom) {
                        if let folder = library.arrangement.openFolder {
                            LibraryFolderBar(folder: folder, controller: controller, isShort: isShort)
                                .frame(maxWidth: isShort ? (controller.libraryContainerSize.width - 320) / 2 : nil, alignment: .leading)
                                .padding(.bottom, isShort ? 0 : tabBarMargin)
                        }
                    }
                    .overlay(alignment: .leading) {
                        if library.arrangement.openFolder != nil {
                            LibraryFolderSwipeBack(controller: controller)
                        }
                    }
                    // One persistent glass sampling group for the cards, outside the orb field.
                    .stableMenuContentGlassContainer()
                    // Outside the group: the cards' glass draws over anything inside it.
                    .overlay(alignment: .bottom) {
                        ZStack {
                            if let progress = coverStore.downloadProgress, !library.arrangement.isEditing {
                                CoverDownloadBar(progress: progress, stop: library.stopCoverDownload)
                                    .padding(.bottom, tabBarMargin + (library.arrangement.openFolder == nil || isShort ? 8 : 60))
                            } else if showsMenuHint {
                                menuHint
                            }
                        }
                        .animation(.easeOut(duration: 0.3), value: showsMenuHint)
                        .animation(.easeOut(duration: 0.3), value: coverStore.downloadProgress == nil)
                    }
                    .overlay {
                        if library.arrangement.isEditing {
                            LibraryViewOptionsPanel(
                                controller: controller, controllerInput: controllerInput, logoAvailable: logoStore.hasLogo
                            )
                            .padding(.bottom, tabBarMargin + (library.arrangement.openFolder == nil || isShort ? 0 : 52))
                            .transition(.opacity)
                        }
                    }
                    .zIndex(10)
                }

            }
            .environment(\.stopConfirmationPresented, controller.showStopAlert)
            .onPreferenceChange(StopConfirmationAnchorKey.self) { stopConfirmationAnchor = $0 }
            .overlay {
                if controller.controllerLayoutMenuPresented {
                    ControllerNavigationAlert(
                        title: settings.localized("Library Layout"),
                        dimsBackground: false,
                        message: "",
                        actions: controller.controllerLayoutMenuActions,
                        selectedIndex: controller.controllerLayoutMenuSelectedIndex,
                        onSelect: controller.performControllerLayoutMenuAction,
                        onDismiss: {
                            controller.dismissControllerLayoutMenu()
                        }
                    )
                    .zIndex(20_000)
                }
                if controller.controllerMoreMenuPresented {
                    ControllerNavigationAlert(
                        title: settings.localized("More"),
                        titleColour: settings.appearance.controllerContextMenuColor,
                        contentColour: settings.appearance.controllerContextMenuColor,
                        usesClearGlass: false,
                        showsActionButtonBackgrounds: true,
                        dimsBackground: false,
                        bottomMargin: tabBarMargin,
                        message: "",
                        actions: controller.controllerMoreMenuActions,
                        selectedIndex: controller.controllerMoreMenuSelectedIndex,
                        onSelect: controller.performControllerMoreMenuAction,
                        onDismiss: {
                            controller.dismissControllerMoreMenu()
                        }
                    )
                    .zIndex(20_000)
                }
            }
            .overlay {
                if controller.activeControllerAlertKind == .stop {
                    StopGameConfirmation(
                        gameTitle: controller.displayTitle(forRunningName: controller.displayedRunningGameName ?? ""),
                        anchor: stopConfirmationAnchor,
                        selectedIndex: controller.controllerAlertSelectedIndex,
                        onSelect: { controller.performControllerAlertAction($0, for: .stop) },
                        onDismiss: { controller.dismissControllerAlert(.stop) }
                    )
                } else if let kind = controller.activeControllerAlertKind {
                    ControllerNavigationAlert(
                        title: controller.controllerAlertTitle(for: kind),
                        titleColour: kind == .restart ? .white : nil,
                        dimsBackground: false,
                        message: controller.controllerAlertMessage(for: kind),
                        actions: controller.controllerAlertActions(for: kind),
                        selectedIndex: controller.controllerAlertSelectedIndex,
                        onSelect: { index in
                            controller.performControllerAlertAction(index, for: kind)
                        },
                        onDismiss: {
                            controller.dismissControllerAlert(kind)
                        }
                    )
                    .zIndex(20_000)
                }
            }
            .overlay {
                if controllerInput != nil {
                    GameLibraryControllerCommandListener(
                        controllerInput: controllerInput,
                        focusState: controller.controllerFocusState,
                        libraryVisible: menuTabIsActive,
                        onCommand: controller.handleControllerCommand,
                        onLibraryEntry: controller.handleControllerLibraryEntry,
                        onFocusRelease: controller.releaseControllerFocus,
                        onRightStickScrollEnded:
                            controller.restoreCenteredControllerFocusAfterRightStickScrolling,
                        onInputAvailabilityChanged:
                            controller.controllerInputAvailabilityDidChange
                    )
                }
            }
            .clearNavigationContainerBackground()
            .optionalMenuNavigationChrome(
                title: hideGamesScreenTitle ? "" : settings.localized("Games"),
                backgroundHidden: hasCustomBackground,
                embedded: embeddedInMenuNavigation
            )
            .toolbar {
                if !embeddedInMenuNavigation || ownsEmbeddedMenuToolbar {
                    if library.arrangement.isEditing || library.arrangement.newFolder != nil {
                        LibraryEditingToolbar(arrangement: library.arrangement)
                    } else {
                        GameLibraryToolbar(
                            coordinator: controller,
                            library: library,
                            appearance: appearance,
                            coverStore: coverStore,
                            settings: settings,
                            logoStore: logoStore,
                            useGamesLogo: useGamesLogo,
                            libraryIsEmpty: library.games.isEmpty,
                            accentColour: accentColour,
                            controllerInput: controllerInput,
                            menuTabIsActive: menuTabIsActive
                        )
                    }
                }
            }
            // Tints UIKit's compact overflow ellipsis like the drawn toolbar symbols.
            .tint(accentColour)
            .alert(settings.localized("Cover Source"), isPresented: $controller.showCoverTemplateEditor) {
                TextField("https://.../${serial}.jpg", text: $controller.coverTemplateDraft)
                    .textInputAutocapitalization(.never)
                    .autocorrectionDisabled()
                Button(settings.localized("Cancel"), role: .cancel) {}
                Button(settings.localized("Save")) {
                    if coverStore.saveCoverURLTemplate(
                        controller.coverTemplateDraft,
                        libraryIsEmpty: library.games.isEmpty
                    ) {
                        library.downloadMissingCovers()
                    }
                }
            } message: {
                Text(settings.localized("The web address covers are downloaded from. ${serial} stands for the game's serial, ${title} for its name and ${filetitle} for its file name. Leave it empty for the built-in source."))
            }
            .alert(settings.localized("Search Games"), isPresented: $controller.showsSearchField) {
                TextField(settings.localized("Search Games"), text: $controller.searchDraft)
                    .autocorrectionDisabled()
                Button(settings.localized("Cancel"), role: .cancel) {}
                Button(settings.localized("OK")) { controller.search(controller.searchDraft) }
            }
            .alert(settings.localized("Rename"), isPresented: Binding(
                get: { controller.touchRenameTarget != nil },
                set: { if !$0 { controller.touchRenameTarget = nil } }
            ), presenting: controller.touchRenameTarget) { game in
                TextField(settings.localized("Name"), text: $controller.renameDraft)
                Button(settings.localized("Cancel"), role: .cancel) {}
                Button(settings.localized("Save")) { library.renameGame(game, to: controller.renameDraft) }
            }
                .sheet(isPresented: $controller.showGameImporter) {
                    ImportDocumentPicker(
                        allowedContentTypes: [.item, .data, .content],
                        allowsMultipleSelection: true,
                        asCopy: false
                    ) { result in
                    controller.showGameImporter = false
                    switch result {
                    case .success(let urls):
                        controller.prepareGameImport(urls)
                    case .failure(let error):
                        if !FileImportHandler.isUserCancelledPickerError(error) {
                            fileImporter.presentImportResult(FileImportHandler.failedGamePickerMessage(errorDescription: error.localizedDescription))
                        }
                    }
                }
            }
            .sheet(isPresented: $controller.showCoverImporter) {
                ImportDocumentPicker(
                    allowedContentTypes: CoverStore.coverContentTypes,
                    allowsMultipleSelection: controller.pendingCoverGameName == nil
                ) { result in
                    controller.showCoverImporter = false
                    switch result {
                    case .success(let urls):
                        coverStore.importCoverURLs(urls, forGameNamed: controller.pendingCoverGameName)
                        controller.pendingCoverGameName = nil
                        library.loadGames()
                    case .failure(let error):
                        if !FileImportHandler.isUserCancelledPickerError(error) {
                            coverStore.lastCoverMessage = settings.localized("The cover could not be saved.") + "\n" + error.localizedDescription
                            coverStore.showCoverAlert = true
                        }
                        controller.pendingCoverGameName = nil
                    }
                }
            }
            .photosPicker(
                isPresented: $controller.showCoverPhotoPicker,
                selection: $controller.selectedCoverPhotoItem,
                matching: .images
            )
            .onChange(of: controller.selectedCoverPhotoItem) { _, photoItem in
                guard let photoItem, let gameName = controller.pendingCoverPhotoGameName else { return }
                controller.selectedCoverPhotoItem = nil
                controller.pendingCoverPhotoGameName = nil
                controller.importCoverPhoto(photoItem, forGameNamed: gameName)
            }
            .fullScreenCover(item: $controller.gameInfoTarget) { game in
                GameLibraryForegroundPanel(
                    maximumWidth: 620,
                    maximumHeight: 700,
                    onDismiss: { controller.gameInfoTarget = nil }
                ) {
                    GameInfoPanel(game: game)
                }
                .presentationBackground(.clear)
                .appStatusBarHidden()
            }
            .sheet(item: $controller.texturePacks) { model in
                TextureBrowserView(model: model, controllerInput: controllerInput, search: model.context ?? model.title ?? "")
            }
            // Scene level, since a page overlay cannot outrank the navigation chrome or tab bar.
            .fullScreenCover(
                isPresented: Binding(
                    get: { controller.controllerContextMenuState.gameID != nil },
                    set: { isPresented in
                        if !isPresented,
                           controller.controllerContextMenuState.gameID != nil {
                            controller.closeControllerContextMenu(playsFeedback: false)
                        }
                    }
                ),
                onDismiss: controller.completeDeferredControllerContextMenuSelection
            ) {
                GameLibraryContextMenuCover(
                    controller: controller,
                    library: library,
                    controllerInput: controllerInput
                )
                .presentationBackground(.clear)
                .appStatusBarHidden()
            }
            // Scene level for the same reason as the context menu.
            .fullScreenCover(
                isPresented: Binding(
                    get: { controller.pendingAutomaticCustomSkinLaunch != nil },
                    set: { isPresented in
                        if !isPresented,
                           controller.pendingAutomaticCustomSkinLaunch != nil {
                            controller.cancelAutomaticCustomSkinLaunch()
                        }
                    }
                )
            ) {
                GameLibrarySkinPickerCover(controller: controller, controllerInput: controllerInput)
                    .presentationBackground(.clear)
                    .appStatusBarHidden()
            }
            .fullScreenCover(
                item: $controller.gameSettingsTarget,
                onDismiss: {
                    controller.gameSettingsStartsInShaders = false
                    controller.releasePreparedGameSettings()
                    library.loadGames()
                }
            ) { game in
                LibraryPerGameSettingsOverlay(
                    game: game,
                    preloadedSettings: controller.preparedGameSettingsID == game.id
                        ? controller.preparedGameSettings
                        : nil,
                    initiallySelectsShaders: controller.gameSettingsStartsInShaders,
                    controllerInput: controllerInput,
                    onDone: {
                        controller.gameSettingsTarget = nil
                        controller.gameSettingsStartsInShaders = false
                        controller.releasePreparedGameSettings()
                    }
                )
                .presentationBackground(.clear)
                .appStatusBarHidden()
            }
            .fullScreenCover(item: $controller.padLayoutEditorTarget) { game in
                let identity = PadLayoutGameIdentity(serial: game.metadata[.serial], crc: game.metadata[.crc])
                let serial = game.metadata[.serial]
                PadEditorView(
                    context: PadLayoutEditorContext.forGame(
                        identity,
                        fallbackSerial: serial,
                        store: .shared,
                        skinDescriptor: PadLayoutPresetStore.shared.effectiveSkinDescriptor(
                            for: identity, fallbackSerial: serial, using: .shared
                        )
                    ),
                    backdrop: .cover(game.coverURL),
                    onDismiss: { controller.padLayoutEditorTarget = nil }
                )
                .environment(\.menuControllerInputRouter, controllerInput)
                .appStatusBarHidden()
            }
            .fullScreenCover(item: $controller.renameTarget) { game in
                OrbitKeysKeyboardView(
                    title: settings.localized("Rename"),
                    initialText: GameDisplayNameStore.shared.givenName(for: game.bootName) ?? game.displayName,
                    game: game,
                    startsInNormalKeyboard: true,
                    onCommit: { name in
                        library.renameGame(game, to: name)
                        controller.renameTarget = nil
                    },
                    onCancel: {
                        controller.renameTarget = nil
                    }
                )
                .presentationBackground(.clear)
                .appStatusBarHidden()
            }
            .fullScreenCover(isPresented: $controller.showsSearchKeyboard) {
                OrbitKeysKeyboardView(
                    title: settings.localized("Search Games"),
                    initialText: controller.searchDraft,
                    startsInNormalKeyboard: true,
                    onCommit: { controller.search($0) },
                    onCancel: { controller.showsSearchKeyboard = false }
                )
                .presentationBackground(.clear)
                .appStatusBarHidden()
            }
            .fullScreenCover(item: $controller.discLinkTarget) { game in
                GameLibraryForegroundPanel(
                    maximumWidth: 620,
                    maximumHeight: 680,
                    onDismiss: { controller.discLinkTarget = nil }
                ) {
                    DiscLinkPicker(
                        discs: library.games.filter { !$0.isELF && $0.id != game.id },
                        linkedPath: ARMSX2Bridge.linkedDiscPath(forELF: game.bootName)
                    ) { selected in
                        library.setLinkedDisc(selected, for: game)
                    }
                }
                .presentationBackground(.clear)
                .appStatusBarHidden()
            }
            .fullScreenCover(item: Bindable(library.arrangement).styledFolder) { folder in
                GameLibraryForegroundPanel(
                    maximumWidth: 620,
                    maximumHeight: 700,
                    onDismiss: { library.arrangement.styledFolder = nil }
                ) {
                    LibraryFolderStylePanel(arrangement: library.arrangement, style: cardStyle, folder: folder)
                }
                .presentationBackground(.clear)
                .appStatusBarHidden()
            }
            .fullScreenCover(item: $controller.compressGamesTarget) { game in
                GameLibraryForegroundPanel(
                    maximumWidth: 620,
                    maximumHeight: 700,
                    onDismiss: { controller.compressGamesTarget = nil }
                ) {
                    NavigationStack {
                        CompressGamesView(focus: game)
                            .navigationBarTitleDisplayMode(.inline)
                            .toolbar {
                                ToolbarItem(placement: .confirmationAction) {
                                    Button(settings.localized("Done")) { controller.compressGamesTarget = nil }
                                }
                            }
                    }
                    .glassSurface(clear: false, cornerRadius: 26)
                    .controllerAccessibilityNavigation(controllerInput: controllerInput, scopeKey: "library.compress", priority: 640) {
                        controller.compressGamesTarget = nil
                        return true
                    }
                }
                .presentationBackground(.clear)
                .appStatusBarHidden()
            }
            .fullScreenCover(item: $controller.savesTarget) { game in
                GameLibraryForegroundPanel(
                    maximumWidth: 620,
                    maximumHeight: 700,
                    onDismiss: { controller.savesTarget = nil }
                ) {
                    NavigationStack {
                        PS2SavesView(game: game)
                            .toolbar {
                                ToolbarItem(placement: .confirmationAction) {
                                    Button(settings.localized("Done")) { controller.savesTarget = nil }
                                }
                            }
                    }
                    .glassSurface(clear: false, cornerRadius: 26)
                    .controllerAccessibilityNavigation(controllerInput: controllerInput, scopeKey: "library.saves", priority: 640) {
                        controller.savesTarget = nil
                        return true
                    }
                }
                .presentationBackground(.clear)
                .appStatusBarHidden()
            }
            .fullScreenCover(item: $controller.cheatsManagerTarget) { game in
                GameLibraryForegroundPanel(
                    maximumWidth: 980,
                    maximumHeight: 700,
                    onDismiss: { controller.cheatsManagerTarget = nil }
                ) {
                    CheatsPatchesManagerView(
                        isoName: game.bootName,
                        gameTitle: game.displayName,
                        launchContext: .library,
                        controllerInput: controllerInput
                    )
                    .glassSurface(clear: false, cornerRadius: 26)
                }
                .presentationBackground(.clear)
                .appStatusBarHidden()
            }
            }
        let contextObservers = presentation
        .onChange(of: controllerInput.map(ObjectIdentifier.init), initial: true) { pushControllerContext() }
        .onChange(of: menuTabIsActive, initial: true) { pushControllerContext() }
        .onChange(of: reduceMotion, initial: true) { pushControllerContext() }
        .onChange(of: layoutDirection, initial: true) { pushControllerContext() }
        .onChange(of: sharedMenuControllerInput.map(ObjectIdentifier.init), initial: true) { pushControllerContext() }
        let libraryObservers = contextObservers
        .onAppear {
            pushControllerContext()
            controller.handleLibraryAppear()
            _ = ChdConverter.shared // removes what a conversion the system ended left behind
        }
        .onChange(of: controller.renameTarget != nil, initial: true) { _, isPresented in
            onRenamePresentationChanged(isPresented)
        }
        .onChange(of: controllerInput?.navigationZone) { _, zone in
            pushControllerContext()
            controller.handleNavigationZoneChange(zone)
        }
        .onChange(of: controller.controllerContextMenuState.gameID) { _, gameID in
            if gameID != nil { menuHintShown = true }
            pushControllerContext()
            controller.handleContextMenuGameChange(gameID)
        }
        .onChange(of: controller.controllerToolbarFocusState.selectedAction) { _, _ in
            pushControllerContext()
            controller.handleToolbarSelectionChange()
        }
        .onReceive(
            NotificationCenter.default.publisher(for: ExternalGameLibrary.didChangeNotification)
        ) { _ in library.handleExternalLibraryDidChange() }
        .onReceive(
            NotificationCenter.default.publisher(for: ChdConverter.didChangeLibraryNotification)
        ) { _ in library.handleInitialContentDidChange() }
        .onReceive(
            NotificationCenter.default.publisher(for: InitialContentBootstrap.didChangeNotification)
        ) { _ in library.handleInitialContentDidChange() }
        .onReceive(
            NotificationCenter.default.publisher(for: .ARMSX2iOSReturnToMenu)
        ) { _ in
            pushControllerContext()
            controller.handleReturnToMenu()
        }

        return libraryObservers
        .onChange(of: library.arrangement.items) { _, updatedGames in
            pushControllerContext()
            controller.handleGamesChange(updatedGames)
        }
        .onChange(of: controller.displayedRunningGameName) { _, runningGame in
            pushControllerContext()
            controller.handleRunningGameChange(runningGame)
        }
        .onChange(of: controllerInput?.hasConnectedController) { _, connected in
            pushControllerContext()
            controller.handleControllerConnectionChange(connected)
        }
        .onChange(of: menuTabIsActive) { _, active in
            pushControllerContext()
            controller.handleMenuTabActiveChange(active)
        }
        .onChange(of: controller.manuallyCapturedControllerPresentationActive) { _, active in
            pushControllerContext()
            controller.handleCapturedPresentationChange(active)
        }
        .onChange(of: controller.controllerNavigationPresentationActive) { _, active in
            pushControllerContext()
            controller.handleNavigationPresentationChange(active)
        }
        .onChange(of: controller.activeControllerAlertKind) { previous, kind in
            pushControllerContext()
            controller.handleAlertKindChange(previous, kind)
        }
        .onDisappear {
            GameCoverThemePreviewStore.shared.clear()
            onRenamePresentationChanged(false)
            pushControllerContext()
            controller.handleLibraryDisappear()
        }
    }

    // The coordinator cannot read the environment, so the view hands it over before each call.
    private func pushControllerContext() {
        controller.controllerInput = controllerInput
        controller.menuTabIsActive = menuTabIsActive
        controller.reduceMotion = reduceMotion
        controller.layoutDirection = layoutDirection
        controller.sharedMenuControllerInput = sharedMenuControllerInput
    }
}

private struct CoverDownloadBar: View {
    let progress: (done: Int, total: Int)
    let stop: () -> Void

    @State private var settings = SettingsStore.shared
    @Environment(\.uiAccentColour) private var accentColour

    var body: some View {
        HStack(spacing: 12) {
            VStack(alignment: .leading, spacing: 4) {
                Text(settings.localized("Downloading Covers"))
                    .font(.subheadline.weight(.semibold))
                    .foregroundStyle(OverlayTheme.textPrimary)
                ProgressView(value: Double(progress.done), total: Double(progress.total)) {
                    Text(String(format: settings.localized("%d of %d"), progress.done, progress.total))
                        .font(.caption.monospacedDigit())
                        .foregroundStyle(OverlayTheme.textSecondary)
                }
                .tint(accentColour)
            }
            .accessibilityElement(children: .combine)
            Button(settings.localized("Stop"), action: stop)
                .font(.subheadline.weight(.semibold))
                .foregroundStyle(accentColour)
                .frame(minWidth: 44, minHeight: 44)
                .contentShape(.rect)
                .buttonStyle(.plain)
        }
        .padding(.leading, 14)
        .padding(.trailing, 10)
        .padding(.vertical, 6)
        .background(OverlayFrostBackground().clipShape(.rect(cornerRadius: 14, style: .continuous)))
        .frame(maxWidth: 360)
        .padding(.horizontal, 16)
        .transition(.opacity)
    }
}
