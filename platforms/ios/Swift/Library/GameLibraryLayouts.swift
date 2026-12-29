// GameLibraryLayouts.swift — the library's list, grid and empty layouts
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct GameLibraryListLayout: View {
    let library: GameLibraryModel
    let items: [LibraryItem]
    let controller: GameLibraryControllerCoordinator
    let style: GameLibraryCardStyle
    let controllerInput: MenuControllerInputRouter?
    let displayedRunningGameName: String?
    let showsPageOwnedLargeTitle: Bool
    let useGamesLogo: Bool
    let hasCustomBackground: Bool

    var body: some View {
        ScrollViewReader { proxy in
            List {
                if controllerInput != nil {
                    ZStack {
                        GameLibraryControllerRightStickTarget(
                            controllerInput: controllerInput,
                            availability: controller.controllerScrollAvailability,
                            axes: .vertical,
                            priority: 10,
                            onReachedLeadingEdge: controller.controllerRightStickReachedTop
                        )
                        Color.clear
                            .id(GameLibraryScrollObserver.topAnchor)
                    }
                    .frame(height: 0)
                    .listRowInsets(EdgeInsets())
                    .listRowSeparator(.hidden)
                    .listRowBackground(Color.clear)
                }
                if showsPageOwnedLargeTitle {
                    EmbeddedMenuLargeTitle(
                        title: controller.settings.localized("Games"),
                        usesARMSX2Logo: useGamesLogo
                    )
                        .listRowInsets(EdgeInsets())
                        .listRowSeparator(.hidden)
                        .listRowBackground(Color.clear)
                }
                if library.games.isEmpty && displayedRunningGameName == nil {
                    GameLibraryEmptyState(controller: controller, controllerInput: controllerInput)
                        .listRowSeparator(.hidden)
                        .listRowBackground(Color.clear)
                }
                if let gameName = displayedRunningGameName {
                    GameLibraryNowRunningSection(
                        controller: controller,
                        title: controller.displayTitle(forRunningName: gameName),
                        coverGame: controller.runningLibraryEntry(for: gameName),
                        controllerInput: controllerInput,
                        opacity: controller.displayedNowRunningCardOpacity,
                        scale: controller.displayedNowRunningCardScale,
                        hasCustomBackground: hasCustomBackground
                    )
                    .id(gameLibraryNowRunningFocusID)
                }
                ForEach(items) { item in
                    GameLibraryControllerFocusScope(
                        focusState: controller.controllerFocusState,
                        gameID: item.id,
                        isEnabled: controllerInput != nil
                    ) { controllerFocused in
                        switch item {
                        case .game(let game):
                            GameLibraryListCard(
                                game: game,
                                library: library,
                                controller: controller,
                                style: style,
                                controllerInput: controllerInput,
                                controllerFocused: controllerFocused
                            )
                        case .folder(let folder, let games):
                            LibraryFolderButton(
                                folder: folder,
                                games: games,
                                controller: controller,
                                style: style,
                                focused: controllerFocused,
                                row: true
                            )
                        }
                    }
                        .modifier(LibraryTileEditing(item: item, controller: controller, style: style, row: true))
                        .id(item.id)
                        .registerGameLibraryFocusScrollTarget(
                            for: item.id,
                            in: controller.focusScrollCoordinator,
                            isEnabled: controllerInput != nil
                        )
                }
                // A list takes every drop itself, so the tiles' own drop targets never hear of one here.
                .onMove(perform: library.arrangement.isEditing ? { rows, place in
                    guard let row = rows.first, place != row, place != row + 1 else { return }
                    let down = place > row
                    library.arrangement.move(items[row].key, beside: items[down ? place - 1 : place].key, after: down)
                } : nil)
            }
            .environment(\.defaultMinListRowHeight, 0)
            // Not an offset on each row: a row's cell cuts off what sticks out of it.
            .contentMargins(.top, style.resolvedGameLibraryVerticalPosition, for: .scrollContent)
            .scrollIndicators(.hidden)
            .modifier(GameLibraryTopEdgeEffectHiddenModifier())
            .scrollContentBackground(.hidden)
            .scrollDisabled(false)
            .scrollBounceBehavior(.always)
            .trackGameLibraryScrollPhase(library.gameLibraryActivity)
            .transaction { transaction in
                if transaction.isContinuous || library.gameLibraryActivity.isScrolling {
                    transaction.animation = nil
                }
            }
            .background {
                if hasCustomBackground {
                    Color.clear
                } else {
                    LinearGradient(
                        colors: [
                            Color(.systemGroupedBackground),
                            Color(.secondarySystemGroupedBackground),
                        ],
                        startPoint: .top,
                        endPoint: .bottom
                    )
                }
            }
            .overlay {
                GameLibraryScrollObserver(
                    focusState: controller.controllerFocusState,
                    proxy: proxy,
                    favoriteScrollRequest: controller.favoriteScrollRequest,
                    restoreState: controller.libraryScrollRestoreState,
                    topAlignment: .top,
                    focusScrollCoordinator: controller.focusScrollCoordinator,
                    focusScrollAxis: .vertical
                )
            }
        }
    }
}

/// One game in the list, also in the two columns of a phone held sideways.
private struct GameLibraryListCard: View {
    let game: ISOEntry
    let library: GameLibraryModel
    let controller: GameLibraryControllerCoordinator
    let style: GameLibraryCardStyle
    let controllerInput: MenuControllerInputRouter?
    let controllerFocused: Bool

    var body: some View {
        row
            .gameCardTintMenuBackgroundListRow(
                true,
                contentPaddingScale: style.resolvedGameCardContentPaddingScale,
                verticalPaddingScale: style.resolvedGameCardVerticalPaddingScale
            )
            // Outside the row's glass, which has no scroll view above it.
            .observeGameLibraryCardLongPress(onTouchBegan: controller.suppressThemeShortcutForGameCardTouch) {
                controller.handleGameContextMenuLongPress(for: game)
            }
            .modifier(
                GameLibraryControllerFocusModifier(
                    isFocused: controllerFocused,
                    cornerRadius: 16,
                    isFavorite: game.isFavorite,
                    favoriteGlowEnabled: style.favoriteGlowEnabled,
                    isEnabled: controllerInput != nil || (game.isFavorite && style.favoriteGlowEnabled)
                )
            )
    }

    @ViewBuilder
    private var row: some View {
        let running = library.isRunning(game)
        if controllerInput == nil {
            GameLibraryTouchRow(
                game: game,
                running: running,
                stopping: running && controller.nowRunningRemovalAnimationActive,
                style: style,
                favoriteBounce: controller.favoriteAnimationValues[game.id] ?? 0,
                glowAllowed: !controller.controllerNavigationPresentationActive,
                registry: controller.gameplayLaunchCardRegistry,
                actions: controller
            )
        } else {
            GameLibraryControllerRow(
                game: game,
                running: running,
                stopping: running && controller.nowRunningRemovalAnimationActive,
                style: style,
                favoriteBounce: controller.favoriteAnimationValues[game.id] ?? 0,
                glowAllowed: !controller.controllerNavigationPresentationActive,
                registry: controller.gameplayLaunchCardRegistry,
                actions: controller,
                controllerFocused: controllerFocused,
                visualEffectsEnabled: true
            )
        }
    }
}

struct GameLibraryGridLayout: View {
    let library: GameLibraryModel
    let items: [LibraryItem]
    let controller: GameLibraryControllerCoordinator
    let style: GameLibraryCardStyle
    let containerSize: CGSize
    let controllerInput: MenuControllerInputRouter?
    let displayedRunningGameName: String?
    let showsPageOwnedLargeTitle: Bool
    let useGamesLogo: Bool
    let hasCustomBackground: Bool
    /// The list of a phone held sideways: the same rows, in two columns.
    var rows = false

    var body: some View {
        ScrollViewReader { proxy in
            ScrollView {
                LazyVStack(spacing: 16) {
                    if showsPageOwnedLargeTitle {
                        EmbeddedMenuLargeTitle(
                            title: controller.settings.localized("Games"),
                            usesARMSX2Logo: useGamesLogo
                        )
                    }

                    if library.games.isEmpty && displayedRunningGameName == nil {
                        GameLibraryEmptyState(controller: controller, controllerInput: controllerInput)
                            .frame(minHeight: 300)
                    }

                    if let gameName = displayedRunningGameName {
                        GameLibraryNowRunningCard(
                            controller: controller,
                            title: controller.displayTitle(forRunningName: gameName),
                            coverGame: controller.runningLibraryEntry(for: gameName),
                            controllerInput: controllerInput
                        )
                            .id(gameLibraryNowRunningFocusID)
                            .offset(y: style.resolvedGameLibraryVerticalPosition)
                            .isolatedMenuGlassContainer()
                            .padding(.horizontal)
                            .compositingGroup()
                            .scaleEffect(controller.displayedNowRunningCardScale)
                            .opacity(controller.displayedNowRunningCardOpacity)
                            .animation(
                                .smooth(duration: 0.65, extraBounce: 0.04),
                                value: controller.displayedNowRunningCardScale
                            )
                            .animation(.linear(duration: 0.65), value: controller.displayedNowRunningCardOpacity)
                            .transition(.scale(scale: 0.86).combined(with: .opacity))
                    }

                    LazyVGrid(
                        columns: gameGridColumns(for: containerSize.width),
                        spacing: rows ? 12 : 18 * style.resolvedGameCardGapScale
                    ) {
                        ForEach(items) { item in
                            GameLibraryControllerFocusScope(
                                focusState: controller.controllerFocusState,
                                gameID: item.id,
                                isEnabled: controllerInput != nil
                            ) { controllerFocused in
                                switch item {
                                case .game(let game) where rows:
                                    GameLibraryListCard(
                                        game: game,
                                        library: library,
                                        controller: controller,
                                        style: style,
                                        controllerInput: controllerInput,
                                        controllerFocused: controllerFocused
                                    )
                                case .game(let game):
                                    gameGridCard(
                                        game,
                                        controllerFocused: controllerFocused,
                                        visualEffectsEnabled: true
                                    )
                                case .folder(let folder, let games):
                                    LibraryFolderButton(
                                        folder: folder,
                                        games: games,
                                        controller: controller,
                                        style: style,
                                        focused: controllerFocused,
                                        row: rows,
                                        height: style.gameGridCardHeight(controllerOptimized: controllerInput != nil)
                                    )
                                }
                            }
                                .modifier(LibraryTileEditing(item: item, controller: controller, style: style, row: rows))
                                .id(item.id)
                                .offset(y: rows ? 0 : style.resolvedGameLibraryVerticalPosition)
                                .registerGameLibraryFocusScrollTarget(
                                    for: item.id,
                                    in: controller.focusScrollCoordinator,
                                    isEnabled: controllerInput != nil
                                )
                        }
                    }
                    .padding(.horizontal)
                    .padding(.bottom, 20)
                }
                .background(alignment: .top) {
                    if controllerInput == nil && !rows {
                        GameLibraryTouchLongPressLayer(library: library, controller: controller)
                    }
                    if controllerInput != nil {
                        ZStack {
                            GameLibraryControllerRightStickTarget(
                                controllerInput: controllerInput,
                                availability: controller.controllerScrollAvailability,
                                axes: .vertical,
                                priority: 10,
                                onReachedLeadingEdge:
                                    controller.controllerRightStickReachedTop
                            )
                            Color.clear
                                .id(GameLibraryScrollObserver.topAnchor)
                        }
                        .frame(height: 0)
                    }
                }
                .padding(.top, showsPageOwnedLargeTitle || rows ? 0 : 12)
            }
            .contentMargins(.top, 0, for: .scrollContent)
            .scrollIndicators(.hidden)
            .softTopEdge()
            .scrollDisabled(false)
            .scrollBounceBehavior(.always)
            .trackGameLibraryScrollPhase(library.gameLibraryActivity)
            .transaction { transaction in
                if transaction.isContinuous || library.gameLibraryActivity.isScrolling {
                    transaction.animation = nil
                }
            }
            .background(
                Group {
                    if hasCustomBackground {
                        Color.clear
                    } else {
                        LinearGradient(
                            colors: [Color(.systemGroupedBackground), Color(.secondarySystemGroupedBackground)],
                            startPoint: .top,
                            endPoint: .bottom
                        )
                    }
                }
            )
            .overlay {
                GameLibraryScrollObserver(
                    focusState: controller.controllerFocusState,
                    proxy: proxy,
                    favoriteScrollRequest: controller.favoriteScrollRequest,
                    restoreState: controller.libraryScrollRestoreState,
                    topAlignment: .top,
                    focusScrollCoordinator: controller.focusScrollCoordinator,
                    focusScrollAxis: .vertical
                )
            }
        }
    }

    private func gameGridColumns(for containerWidth: CGFloat) -> [GridItem] {
        let minimumCardWidth = rows ? 0 : 142 * style.resolvedGameCardScale
            * style.resolvedGameCardWidthScale
        return Array(
            repeating: GridItem(
                .flexible(minimum: minimumCardWidth),
                spacing: 14 * style.resolvedGameCardGapScale,
                alignment: .top
            ),
            count: rows ? 2 : Self.gameGridColumnCount(
                for: containerWidth,
                cardScale: style.resolvedGameCardScale,
                widthScale: style.resolvedGameCardWidthScale,
                gapScale: style.resolvedGameCardGapScale
            )
        )
    }

    static func gameGridColumnCount(
        for containerWidth: CGFloat,
        cardScale: CGFloat,
        widthScale: CGFloat,
        gapScale: CGFloat
    ) -> Int {
        let availableWidth = max(0, containerWidth - 32)
        let minimumCardWidth = 142 * cardScale
            * widthScale
        return max(
            1,
            Int(
                (availableWidth + 14 * gapScale)
                    / (minimumCardWidth + 14 * gapScale)
            )
        )
    }

    @ViewBuilder
    private func gameGridCard(
        _ game: ISOEntry,
        controllerFocused: Bool,
        visualEffectsEnabled: Bool
    ) -> some View {
        let running = library.isRunning(game)
        if controllerInput == nil {
            GameLibraryTouchGridCard(
                game: game,
                running: running,
                stopping: running && controller.nowRunningRemovalAnimationActive,
                style: style,
                favoriteBounce: controller.favoriteAnimationValues[game.id] ?? 0,
                glowAllowed: !controller.controllerNavigationPresentationActive,
                registry: controller.gameplayLaunchCardRegistry,
                actions: controller
            )
        } else {
            GameLibraryControllerGridCard(
                game: game,
                running: running,
                stopping: running && controller.nowRunningRemovalAnimationActive,
                style: style,
                favoriteBounce: controller.favoriteAnimationValues[game.id] ?? 0,
                glowAllowed: !controller.controllerNavigationPresentationActive,
                registry: controller.gameplayLaunchCardRegistry,
                actions: controller,
                controllerFocused: controllerFocused,
                visualEffectsEnabled: visualEffectsEnabled
            )
        }
    }
}

struct GameLibraryEmptyLayout: View {
    let controller: GameLibraryControllerCoordinator
    let containerSize: CGSize
    let controllerInput: MenuControllerInputRouter?
    let showsPageOwnedLargeTitle: Bool
    let useGamesLogo: Bool
    let hasCustomBackground: Bool

    var body: some View {
        ScrollView {
            VStack(spacing: 0) {
                if controllerInput != nil {
                    GameLibraryControllerRightStickTarget(
                        controllerInput: controllerInput,
                        availability: controller.controllerScrollAvailability,
                        axes: .vertical,
                        priority: 10,
                        onReachedLeadingEdge: controller.controllerRightStickReachedTop
                    )
                    .frame(height: 0)
                }
                if showsPageOwnedLargeTitle {
                    EmbeddedMenuLargeTitle(
                        title: controller.settings.localized("Games"),
                        usesARMSX2Logo: useGamesLogo
                    )
                }

                GameLibraryEmptyState(controller: controller, controllerInput: controllerInput)
                    .frame(
                        maxWidth: .infinity,
                        minHeight: max(
                            300,
                            containerSize.height
                                - (showsPageOwnedLargeTitle ? 64 : 0)
                        ),
                        alignment: .center
                    )
            }
        }
        .contentMargins(.top, 0, for: .scrollContent)
        .scrollIndicators(.hidden)
        .softTopEdge()
        .scrollDisabled(false)
        .scrollBounceBehavior(.always)
        .background(
            Group {
                if hasCustomBackground {
                    Color.clear
                } else {
                    LinearGradient(
                        colors: [
                            Color(.systemGroupedBackground),
                            Color(.secondarySystemGroupedBackground),
                        ],
                        startPoint: .top,
                        endPoint: .bottom
                    )
                }
            }
        )
    }
}

struct GameLibraryEmptyState: View {
    let controller: GameLibraryControllerCoordinator
    let controllerInput: MenuControllerInputRouter?

    @Environment(\.menuTabIsActive) private var menuTabIsActive

    var body: some View {
        let controllerFocused = menuTabIsActive
            && controllerInput?.isControllerNavigationEnabled == true
            && !controller.controllerFocusReleased
            && controllerInput?.navigationZone == .library

        if !controller.library.hasLoaded {
            ProgressView(controller.settings.localized("Loading"))
                .controlSize(.large)
                .frame(maxWidth: .infinity, minHeight: 240)
                .centredInLeadingPaneOnFold()
        } else {
            let hasBIOS = BIOSLibraryState.shared.hasBootableBIOS
            VStack(spacing: 16) {
                Text(controller.settings.localized("Get Started"))
                    .font(.title2.weight(.semibold))
                    .accessibilityAddTraits(.isHeader)
                step(
                    1, "Import BIOS",
                    text: hasBIOS ? "Your BIOS is ready." : "Import a PS2 BIOS dump to enable booting.",
                    done: hasBIOS,
                    focused: controllerFocused && !controller.startCardFocusesGames,
                    action: controller.openBIOSImporter
                )
                step(
                    2, "Import Games",
                    text: "Import PS2 disc images to add them here.",
                    done: false,
                    focused: controllerFocused && controller.startCardFocusesGames,
                    action: controller.openGameImporter
                )
                Label(controller.settings.localized("External Games are in Settings > Storage"), systemImage: "externaldrive")
                    .font(.caption)
                    .foregroundStyle(.secondary)
                Text("\(controller.settings.localized("Supported Formats")): ISO, CHD, BIN, CSO, ZSO, GZ, ELF")
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .multilineTextAlignment(.center)
            }
            .frame(maxWidth: 420)
            .padding()
            .frame(maxWidth: .infinity, minHeight: 240)
            .centredInLeadingPaneOnFold()
            .task { BIOSLibraryState.shared.refreshIfNeeded() }
        }
    }

    private func step(
        _ number: Int, _ title: String, text: String, done: Bool, focused: Bool, action: @escaping () -> Void
    ) -> some View {
        HStack(alignment: .firstTextBaseline, spacing: 14) {
            Image(systemName: done ? "checkmark.circle.fill" : "\(number).circle")
                .font(.title2)
                .foregroundStyle(done ? .green : .secondary)
                .accessibilityHidden(true)
            VStack(alignment: .leading, spacing: 10) {
                Text(controller.settings.localized(text))
                    .foregroundStyle(.secondary)
                if !done {
                    Button(action: action) {
                        MenuImportActionLabel(title: controller.settings.localized(title), explicitlyFocused: focused)
                    }
                    .buttonStyle(.plain)
                    .focusEffectDisabled()
                    .accessibilityAddTraits(focused ? .isSelected : [])
                    .modifier(
                        GameLibraryControllerFocusModifier(
                            isFocused: focused,
                            cornerRadius: 12,
                            isEnabled: controllerInput != nil,
                            performanceOptimized: true,
                            focusedScale: 1
                        )
                    )
                    .controllerNavigationOrbTarget(
                        id: "library.start.\(number)",
                        isActive: focused,
                        palette: .blue,
                        inset: 2,
                        orbScale: 0.9,
                        priority: 10
                    )
                }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
    }
}

struct GameLibraryTouchLongPressLayer: View {
    let library: GameLibraryModel
    let controller: GameLibraryControllerCoordinator

    var body: some View {
        GameLibraryTouchLongPressObserver(
            registry: controller.gameplayLaunchCardRegistry,
            onTouchBegan: controller.suppressThemeShortcutForGameCardTouch
        ) { gameID in
            guard let game = library.games.first(where: { $0.id == gameID }) else {
                return
            }
            controller.handleGameContextMenuLongPress(for: game)
        }
        .frame(width: 0, height: 0)
    }
}

private struct GameLibraryScrollPhaseModifier: ViewModifier {
    let activity: GameLibraryActivityState

    @ViewBuilder
    func body(content: Content) -> some View {
        if #available(iOS 18.0, *) {
            content.onScrollPhaseChange { _, newPhase in
                activity.isScrolling = newPhase.isScrolling
            }
        } else {
            content
        }
    }
}

extension View {
    /// The PS2 Mode button has no glass of its own, which turns the system's top edge into a hard-edged strip.
    @ViewBuilder
    func softTopEdge() -> some View {
        if #available(iOS 26.0, *) {
            scrollEdgeEffectStyle(.soft, for: .top)
        } else {
            self
        }
    }

    func trackGameLibraryScrollPhase(
        _ activity: GameLibraryActivityState
    ) -> some View {
        modifier(GameLibraryScrollPhaseModifier(activity: activity))
    }
}

struct GameLibraryTopEdgeEffectHiddenModifier: ViewModifier {
    @ViewBuilder
    func body(content: Content) -> some View {
        if #available(iOS 26.0, *) {
            content.scrollEdgeEffectHidden(true, for: .top)
        } else {
            content
        }
    }
}
