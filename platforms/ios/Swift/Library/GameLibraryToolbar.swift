// GameLibraryToolbar.swift — the library's Boot BIOS, Import, PS2 Mode (without it: Layout) and More toolbar items
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct GameLibraryToolbar: ToolbarContent {
    let coordinator: GameLibraryControllerCoordinator
    let library: GameLibraryModel
    @Bindable var appearance: GameLibraryAppearance
    let coverStore: CoverStore
    let settings: SettingsStore
    let logoStore: ARMSX2LogoStore
    let useGamesLogo: Bool
    let libraryIsEmpty: Bool
    let accentColour: Color
    let controllerInput: MenuControllerInputRouter?
    let menuTabIsActive: Bool

    // The bar drops a button that does not fit, so the logo and the text give way on a narrow screen.
    private var logoWidth: CGFloat {
        let width = coordinator.libraryContainerSize.width
        return width > 0 ? min(154, max(80, width - 268)) : 154
    }

#if ARMSX2_PS2_MODE
    /// Neighbours share one piece of glass; this gives PS2 Mode its own.
    @ToolbarContentBuilder
    private var glassGap: some ToolbarContent {
        if #available(iOS 26.0, *) {
            ToolbarSpacer(.fixed, placement: .topBarTrailing)
        }
    }
#endif

    var body: some ToolbarContent {
        ToolbarItem(id: "menu.gamesBrand", placement: .topBarLeading) {
            if useGamesLogo, let image = logoStore.image {
                Button(action: coordinator.performBootBIOSAction) {
                    Image(uiImage: image)
                        .resizable()
                        .interpolation(.high)
                        .scaledToFit()
                        .frame(width: logoWidth, height: 22)
                        .padding(.horizontal, 18)
                        .frame(minHeight: 42)
                        .contentShape(Capsule())
                        .modifier(coordinator.controllerToolbarFocus(
                            .bootBIOS,
                            controllerInput: controllerInput,
                            menuTabIsActive: menuTabIsActive,
                            minimumWidth: logoWidth + 36
                        ))
                }
                .buttonStyle(.plain)
                .accessibilityLabel(settings.localized("Boot BIOS"))
            } else {
                Button(action: coordinator.performBootBIOSAction) {
                    Text(settings.localized("Boot BIOS"))
                        .font(.callout.weight(.semibold))
                        .foregroundStyle(accentColour)
                        .lineLimit(1)
                        .fixedSize(horizontal: true, vertical: false)
                        .dynamicTypeSize(...(logoWidth < 154 ? DynamicTypeSize.large : .accessibility5))
                        .modifier(coordinator.controllerToolbarFocus(
                            .bootBIOS,
                            controllerInput: controllerInput,
                            menuTabIsActive: menuTabIsActive,
                            baseHorizontalPadding: 14,
                            minimumWidth: 112
                        ))
                }
                .buttonStyle(.plain)
                .accessibilityLabel(settings.localized("Boot BIOS"))
                .fixedSize()
            }
        }
        ToolbarItem(id: "menu.import", placement: .topBarTrailing) {
            Menu {
                Button(settings.localized("Import Games"), systemImage: "square.and.arrow.down") {
                    coordinator.openGameImporter()
                }
                Button(settings.localized("New Folder"), systemImage: "folder.badge.plus") {
                    library.arrangement.styledFolder = LibraryLayout.Folder()
                }
                .disabled(!library.arrangement.hasLooseGames)
                Button(settings.localized("Edit Library"), systemImage: "rectangle.3.group") {
                    library.arrangement.beginEditing()
                }
                .disabled(libraryIsEmpty)
                Picker(selection: Binding(
                    get: { library.arrangement.sort }, set: { library.arrangement.sort(by: $0) }
                )) {
                    ForEach(library.arrangement.sorts, id: \.title) { Text(settings.localized($0.title)).tag($0.sort) }
                } label: {
                    Label(settings.localized("Sort"), systemImage: "arrow.up.arrow.down")
                }
                .pickerStyle(.menu)
                .disabled(libraryIsEmpty)
            } label: {
                Image(systemName: "plus")
                    .modifier(coordinator.controllerToolbarFocus(
                        .importGames,
                        controllerInput: controllerInput,
                        menuTabIsActive: menuTabIsActive
                    ))
            }
            .buttonStyle(.plain)
            .accessibilityLabel(settings.localized("Add"))
        }
        .prefersVerticalBar()
#if !ARMSX2_PS2_MODE
        ToolbarItem(id: "menu.layout", placement: .topBarTrailing) {
            Menu {
                layoutItems
            } label: {
                Image(systemName: appearance.libraryLayout == "grid" ? "list.bullet" : "square.grid.2x2")
                    .modifier(coordinator.controllerToolbarFocus(
                        .layout,
                        controllerInput: controllerInput,
                        menuTabIsActive: menuTabIsActive
                    ))
            }
            .buttonStyle(.plain)
            .accessibilityLabel(settings.localized("Library Layout"))
        }
#else
        glassGap
        ToolbarItem(id: "menu.ps2Mode", placement: .topBarTrailing) {
            Button {
                PS2Mode.shared.enter()
            } label: {
                PS2OrbsIcon(isPaused: !menuTabIsActive || AppState.shared.currentScreen != .menu)
                    .modifier(coordinator.controllerToolbarFocus(
                        .ps2Mode,
                        controllerInput: controllerInput,
                        menuTabIsActive: menuTabIsActive
                    ))
                    .frame(width: 40)
                    .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .accessibilityLabel(settings.localized("PS2 Mode"))
        }
        glassGap
#endif
        ToolbarItem(id: "menu.more", placement: .topBarTrailing) {
            Menu {
#if ARMSX2_PS2_MODE
                layoutItems
                Divider()
#endif
                Button {
                    coordinator.presentMenuPanel {
                        coordinator.openSearch()
                    }
                } label: {
                    Label(settings.localized("Search Games"), systemImage: "magnifyingglass")
                }
                .disabled(libraryIsEmpty)
                Divider()

                Button {
                    coordinator.presentMenuPanel {
                        coordinator.pendingCoverGameName = nil
                        coordinator.showCoverImporter = true
                    }
                } label: {
                    Label(settings.localized("Import Local Covers"), systemImage: "photo.badge.plus")
                }

                if coverStore.downloadProgress != nil {
                    Button(settings.localized("Stop Download"), systemImage: "xmark.circle", action: library.stopCoverDownload)
                } else {
                    Button {
                        library.downloadMissingCovers()
                    } label: {
                        Label(settings.localized("Download Missing Covers"), systemImage: "icloud.and.arrow.down")
                    }
                    .disabled(coverStore.isDownloadingCovers || libraryIsEmpty)
                }

                Button {
                    coordinator.presentMenuPanel {
                        coordinator.coverTemplateDraft = coverStore.coverURLTemplate
                        coordinator.showCoverTemplateEditor = true
                    }
                } label: {
                    Label(settings.localized("Cover Source"), systemImage: "link")
                }

                Button {
                    coordinator.presentMenuPanel {
                        coordinator.askToResetCoverSource()
                    }
                } label: {
                    Label(settings.localized("Reset Cover Source"), systemImage: "arrow.counterclockwise")
                }
                Divider()
                Button {
                    library.loadGames(forceMetadataRefresh: true)
                } label: {
                    Label(settings.localized("Refresh"), systemImage: "arrow.clockwise")
                }
            } label: {
                Image(systemName: "ellipsis")
                    .modifier(coordinator.controllerToolbarFocus(
                        .more,
                        controllerInput: controllerInput,
                        menuTabIsActive: menuTabIsActive
                    ))
            }
            .buttonStyle(.plain)
            .accessibilityLabel(settings.localized("More"))
        }
    }

    @ViewBuilder
    private var layoutItems: some View {
        Button {
            coordinator.selectAlternateLibraryLayout()
        } label: {
            Label(
                settings.localized(appearance.libraryLayout == "grid" ? "Show List" : "Show Grid"),
                systemImage: appearance.libraryLayout == "grid" ? "list.bullet" : "square.grid.2x2"
            )
        }

        if appearance.libraryLayout == "grid",
           coordinator.usesLandscapeGameCardScale {
            Toggle(isOn: $appearance.landscapeCoverFlowEnabled) {
                Label(settings.localized("Landscape Cover Flow"), systemImage: "rectangle.landscape.rotate")
            }
        }

        Divider()

        Button {
            library.arrangement.beginEditing(showingViewOptions: true)
        } label: {
            Label(
                settings.localized(
                    "Game Library View Options"
                ),
                systemImage: "slider.horizontal.3"
            )
        }
    }
}
