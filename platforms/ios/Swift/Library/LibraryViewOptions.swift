// LibraryViewOptions.swift — The View Options that float over the library while it is edited
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

private struct LibraryViewSlider: Identifiable {
    let id: String
    let title: String
    let value: Binding<Double>
    let range: ClosedRange<Double>
    var step = 0.01
    var points = false

    var text: String {
        points ? "\(Int(value.wrappedValue.rounded())) pt" : "\(Int((value.wrappedValue * 100).rounded()))%"
    }

    func move(_ direction: Double) {
        let next = ((value.wrappedValue + direction * step) * 100).rounded() / 100
        value.wrappedValue = min(range.upperBound, max(range.lowerBound, next))
    }
}

private struct LibraryViewToggle: Identifiable {
    let id: String
    let title: String
    let value: Binding<Bool>
    var isEnabled = true
}

private enum LibraryViewPage: String, CaseIterable, Identifiable {
    case content = "Visible Content"
    case cards = "Card Layout"
    case cover = "Cover Appearance"
    case text = "Text Size"
    case tabBar = "Bottom Navigation Tab Bar"

    var id: Self { self }

    var symbol: String {
        switch self {
        case .content: "eye"
        case .cards: "rectangle.grid.2x2"
        case .cover: "photo"
        case .text: "textformat.size"
        case .tabBar: "dock.rectangle"
        }
    }

    @MainActor
    func sliders(landscape: Bool) -> [LibraryViewSlider] {
        let library = GameLibraryAppearance.shared, tabBar = MenuTabBarAppearance.shared
        return switch self {
        case .content: []
        case .cards: [
            .init(id: "card-size", title: "Card Size", value: library.activeGameCardScaleBinding(isLandscape: landscape),
                  range: LibraryArrangement.cardSizes),
            .init(id: "card-width", title: "Card Width",
                  value: library.activeGameCardWidthScaleBinding(isLandscape: landscape), range: 0.7...1.4),
            .init(id: "card-height", title: "Card Height",
                  value: library.activeGameCardHeightScaleBinding(isLandscape: landscape), range: 0.7...1.4),
            .init(id: "vertical-position", title: "Game Library Vertical Position",
                  value: library.activeGameLibraryVerticalPositionBinding(isLandscape: landscape),
                  range: -160...160, step: 1, points: true),
            .init(id: "spacing", title: "Card Spacing",
                  value: library.activeGameCardGapScaleBinding(isLandscape: landscape), range: 0.65...2),
            .init(id: "glass-padding", title: "Glass Padding Width",
                  value: library.activeGameCardContentPaddingScaleBinding(isLandscape: landscape), range: 0...2),
            .init(id: "glass-padding-height", title: "Glass Padding Height",
                  value: library.activeGameCardVerticalPaddingScaleBinding(isLandscape: landscape), range: 0...2),
            .init(id: "content-spacing", title: "Content Spacing",
                  value: library.activeGameCardTextSpacingScaleBinding(isLandscape: landscape), range: 0...2),
            .init(id: "card-corners", title: "Card Corners",
                  value: library.activeGameCardCornerRadiusBinding(isLandscape: landscape),
                  range: 6...34, step: 1, points: true),
            .init(id: "cover-corners", title: "Cover Corners",
                  value: library.activeGameCoverCornerRadiusBinding(isLandscape: landscape),
                  range: 0...28, step: 1, points: true),
        ]
        case .cover: [
            .init(id: "cover-shadow", title: "Cover Shadow",
                  value: library.activeGameCoverShadowStrengthBinding(isLandscape: landscape), range: 0...2, step: 0.02),
            .init(id: "cover-opacity", title: "Cover Opacity",
                  value: library.activeGameCoverOpacityBinding(isLandscape: landscape), range: 0.35...1),
        ]
        case .text: [
            .init(id: "game-name-size", title: "Game Name Size",
                  value: library.activeGameNameTextScaleBinding(isLandscape: landscape), range: 0.75...1.5),
            .init(id: "game-info-size", title: "Game Info Size",
                  value: library.activeGameInfoTextScaleBinding(isLandscape: landscape), range: 0.75...1.5),
        ]
        case .tabBar: [
            .init(id: "tab-bar-height", title: "Bottom Navigation Tab Bar Height",
                  value: tabBar.activeBottomNavigationTabBarHeightBinding(isLandscape: landscape),
                  range: 42...100, step: 1, points: true),
            .init(id: "tab-bar-icon-size", title: "Tab Bar Icon Size",
                  value: tabBar.activeBottomNavigationTabBarIconScaleBinding(isLandscape: landscape), range: 0.75...1.5),
            .init(id: "tab-bar-label-size", title: "Tab Bar Label Size",
                  value: tabBar.activeBottomNavigationTabBarLabelScaleBinding(isLandscape: landscape), range: 0.75...1.5),
            .init(id: "tab-bar-clearance", title: "Tab Bar Bottom Clearance",
                  value: tabBar.activeBottomNavigationTabBarClearanceBinding(isLandscape: landscape),
                  range: -32...32, step: 1, points: true),
        ]
        }
    }

    @MainActor
    func toggles(landscape: Bool, logoAvailable: Bool) -> [LibraryViewToggle] {
        let library = GameLibraryAppearance.shared
        return switch self {
        case .content: [
            .init(id: "hide-title", title: "Hide Games Screen Title",
                  value: library.activeHideGamesScreenTitleBinding(isLandscape: landscape)),
            .init(id: "use-logo", title: "Use Logo",
                  value: library.activeUseGamesLogoBinding(isLandscape: landscape), isEnabled: logoAvailable),
            .init(id: "hide-name", title: "Hide Game Name",
                  value: library.activeHideGameNameBinding(isLandscape: landscape)),
            .init(id: "hide-info", title: "Hide Game Info",
                  value: library.activeHideGameInfoBinding(isLandscape: landscape)),
            .init(id: "hide-favorite", title: "Hide Favourite Button",
                  value: library.activeHideFavoriteButtonBinding(isLandscape: landscape)),
            .init(id: "hide-region", title: "Hide Region Flag",
                  value: library.activeHideRegionFlagBinding(isLandscape: landscape)),
            .init(id: "single-line", title: "Single-Line Game Names",
                  value: library.activeSingleLineGameNamesBinding(isLandscape: landscape)),
            .init(id: "hide-running", title: "Hide Running Indicator",
                  value: library.activeHideRunningIndicatorBinding(isLandscape: landscape)),
        ]
        case .tabBar: [
            .init(id: "tab-bar-labels", title: "Show Tab Labels",
                  value: MenuTabBarAppearance.shared.activeBottomNavigationTabBarShowsLabelsBinding(isLandscape: landscape)),
        ]
        default: []
        }
    }
}

/// Drag the title to move the panel and the corner to resize it.
struct LibraryViewOptionsPanel: View {
    let controller: GameLibraryControllerCoordinator
    let controllerInput: MenuControllerInputRouter?
    let logoAvailable: Bool

    @Environment(\.uiAccentColour) private var accentColour
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.layoutDirection) private var layoutDirection
    @State private var page: LibraryViewPage?
    @State private var openSize = CGSize(width: 364, height: 400)
    /// Where the panel is in the room it has left, so it stays in its corner after a rotation.
    @State private var place = UnitPoint.bottom
    @State private var resizeStart: CGRect?
    @GestureState private var moved = CGSize.zero

    private var arrangement: LibraryArrangement { controller.library.arrangement }
    private var settings: SettingsStore { controller.settings }
    private var appearance: GameLibraryAppearance { controller.appearance }
    private var landscape: Bool { controller.usesLandscapeGameCardScale }

    var body: some View {
        GeometryReader { proxy in
            let isOpen = arrangement.showsViewOptions
            let size = isOpen ? clamped(openSize, in: proxy.size) : CGSize(width: min(260, proxy.size.width), height: 48)
            let room = CGSize(width: proxy.size.width - size.width, height: max(0, proxy.size.height - size.height))
            VStack(spacing: 0) {
                header(isOpen: isOpen, room: room, size: size, bounds: proxy.size)
                if isOpen { options }
            }
            .environment(\.layoutDirection, layoutDirection)
            .frame(width: size.width, height: size.height)
            .glassSurface(clear: false, cornerRadius: 24)
            .contextMenuPanelTextAppearance(focusedText: .white)
            .offset(
                x: min(room.width, max(0, place.x * room.width + moved.width)),
                y: min(room.height, max(0, place.y * room.height + moved.height))
            )
        }
        // The panel moves with the finger, also when the language runs right to left.
        .environment(\.layoutDirection, .leftToRight)
        .padding(8)
        // Out of the way while a tile is dragged.
        .opacity(arrangement.dragged == nil ? 1 : 0)
        .allowsHitTesting(arrangement.dragged == nil)
        .animation(reduceMotion ? nil : .snappy(duration: 0.25), value: arrangement.showsViewOptions)
        .animation(.easeOut(duration: 0.15), value: arrangement.dragged == nil)
        .controllerAccessibilityNavigation(
            controllerInput: controllerInput,
            isActive: arrangement.showsViewOptions,
            scopeKey: "game-library.view-options.\(page?.rawValue ?? "")",
            priority: 420,
            onBack: {
                if page == nil { arrangement.endEditing(keepingChanges: true) } else { page = nil }
                return true
            },
            usesExplicitTargetGeometryOnly: true,
            focusScrollBehavior: .maintainWithinViewport,
            scrollAnimationDuration: 0.16,
            focusTopAlignmentMargin: 60,
            focusBottomAlignmentMargin: 60
        )
    }

    private func header(isOpen: Bool, room: CGSize, size: CGSize, bounds: CGSize) -> some View {
        HStack(spacing: 0) {
            if isOpen {
                Image(systemName: "arrow.up.left.and.arrow.down.right")
                    .flipsForRightToLeftLayoutDirection(true)
                    .font(.footnote.bold())
                    .foregroundStyle(.secondary)
                    .frame(width: 44, height: 48)
                    .contentShape(.rect)
                    .gesture(resizing(from: CGRect(
                        x: place.x * room.width, y: place.y * room.height, width: size.width, height: size.height
                    ), in: bounds))
                    .accessibilityHidden(true)
                if page != nil {
                    Button { page = nil } label: {
                        Image(systemName: "chevron.backward").frame(width: 36, height: 48)
                    }
                    .accessibilityLabel(settings.localized("Back"))
                }
            }
            VStack(spacing: 0) {
                Text(settings.localized(page?.rawValue ?? "Edit Library")).font(.headline)
                if isOpen {
                    Text(settings.localized(landscape ? "Landscape" : "Portrait"))
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
            }
            .lineLimit(1)
            .minimumScaleFactor(0.7)
            .frame(maxWidth: .infinity, minHeight: 48)
            .contentShape(.rect)
            .gesture(moving(in: room))
            .onTapGesture { arrangement.showsViewOptions = true }
            Button {
                page = nil
                arrangement.showsViewOptions.toggle()
            } label: {
                Image(systemName: isOpen ? "chevron.down" : "slider.horizontal.3")
                    .frame(width: 48, height: 48)
                    .contentShape(.rect)
            }
            .accessibilityLabel(settings.localized(isOpen ? "Close" : "Edit Library"))
        }
        .buttonStyle(.plain)
    }

    private var options: some View {
        ScrollView {
            VStack(spacing: 8) {
                if let page {
                    ForEach(page.toggles(landscape: landscape, logoAvailable: logoAvailable), content: toggle)
                    ForEach(page.sliders(landscape: landscape), content: slider)
                } else {
                    pages
                }
            }
            .buttonStyle(.plain)
            .padding([.horizontal, .bottom], 12)
        }
        .id(page)
        .clipShape(.rect(bottomLeadingRadius: 24, bottomTrailingRadius: 24))
        .background {
            ControllerRightStickScrollTarget(
                controllerInput: controllerInput, axes: .vertical, priority: 430, searchesNearbyScrollViews: true
            )
            .allowsHitTesting(false)
        }
    }

    @ViewBuilder
    private var pages: some View {
        let isGrid = appearance.libraryLayout == "grid"
        action(isGrid ? "Show List" : "Show Grid", symbol: isGrid ? "list.bullet" : "square.grid.2x2") {
            controller.selectAlternateLibraryLayout()
            arrangement.recordChange()
        }
        if isGrid, landscape {
            toggle(.init(id: "cover-flow", title: "Landscape Cover Flow",
                         value: Bindable(appearance).landscapeCoverFlowEnabled))
        }
        ForEach(LibraryViewPage.allCases) { page in
            action(page.rawValue, symbol: page.symbol, opensPage: true) { self.page = page }
        }
        if arrangement.hasLooseGames {
            action("New Folder", symbol: "folder.badge.plus") {
                arrangement.showsViewOptions = false
                arrangement.styledFolder = LibraryLayout.Folder()
            }
        }
        if arrangement.sort != .name {
            action("Sort by Name", symbol: "arrow.up.arrow.down") { arrangement.sort(by: .name) }
        }
        action("Reset", symbol: "arrow.counterclockwise") {
            appearance.resetActiveGameLibraryViewOptions(isLandscape: landscape)
            arrangement.recordChange()
        }
        // The toolbar's Cancel and Done are out of a controller's reach here.
        if controllerInput != nil {
            action("Cancel", symbol: "xmark") { arrangement.endEditing(keepingChanges: false) }
            action("Done", symbol: "checkmark") { arrangement.endEditing(keepingChanges: true) }
        }
    }

    private func action(
        _ title: String, symbol: String, opensPage: Bool = false, run: @escaping () -> Void
    ) -> some View {
        Button(action: run) {
            HStack(spacing: 12) {
                Image(systemName: symbol).foregroundStyle(accentColour).frame(width: 24)
                Text(settings.localized(title)).frame(maxWidth: .infinity, alignment: .leading)
                if opensPage {
                    Image(systemName: "chevron.forward").font(.footnote.bold()).foregroundStyle(.secondary)
                }
            }
            .modifier(LibraryViewRow())
        }
        .controllerAccessibilityActionTarget(
            id: "library.options.\(title)", label: settings.localized(title), action: run
        )
    }

    private func toggle(_ item: LibraryViewToggle) -> some View {
        let value = Binding(get: { item.value.wrappedValue }, set: {
            item.value.wrappedValue = $0
            arrangement.recordChange()
        })
        return Toggle(settings.localized(item.title), isOn: value)
            .modifier(LibraryViewRow())
            .controllerAccessibilityToggleTarget(
                id: "library.options.\(item.id)", label: settings.localized(item.title), isOn: value
            )
            .disabled(!item.isEnabled)
    }

    private func slider(_ item: LibraryViewSlider) -> some View {
        let step = { (direction: Double) in
            item.move(direction)
            arrangement.recordChange(repeating: item.id)
        }
        return VStack(spacing: 0) {
            HStack {
                Text(settings.localized(item.title)).frame(maxWidth: .infinity, alignment: .leading)
                Text(item.text).foregroundStyle(.secondary).monospacedDigit()
            }
            HStack(spacing: 4) {
                stepButton("minus.circle") { step(-1) }
                Slider(value: item.value, in: item.range, step: item.step) { editing in
                    if !editing { arrangement.recordChange() }
                }
                .accessibilityLabel(settings.localized(item.title))
                .accessibilityValue(item.text)
                stepButton("plus.circle") { step(1) }
            }
        }
        .modifier(LibraryViewRow())
        .controllerAccessibilityAdjustableTarget(
            id: "library.options.\(item.id)",
            label: settings.localized(item.title),
            value: item.text,
            onActivate: {},
            onIncrement: { step(1) },
            onDecrement: { step(-1) }
        )
    }

    private func stepButton(_ symbol: String, run: @escaping () -> Void) -> some View {
        Button(action: run) {
            Image(systemName: symbol).font(.title3).frame(width: 36, height: 44).contentShape(.rect)
        }
        .buttonRepeatBehavior(.enabled)
        .accessibilityHidden(true)
    }

    private func clamped(_ size: CGSize, in bounds: CGSize) -> CGSize {
        CGSize(width: min(bounds.width, max(300, size.width)), height: min(bounds.height, max(210, size.height)))
    }

    private func moving(in room: CGSize) -> some Gesture {
        DragGesture(minimumDistance: 3, coordinateSpace: .global)
            .updating($moved) { value, moved, _ in moved = value.translation }
            .onEnded { value in
                place = position(CGPoint(x: place.x * room.width + value.translation.width,
                                         y: place.y * room.height + value.translation.height), in: room)
            }
    }

    /// The corner across from the handle stays where it is.
    private func resizing(from frame: CGRect, in bounds: CGSize) -> some Gesture {
        DragGesture(minimumDistance: 2, coordinateSpace: .global)
            .onChanged { value in
                let start = resizeStart ?? frame
                resizeStart = start
                let mirrored = layoutDirection == .rightToLeft
                let across = mirrored ? -value.translation.width : value.translation.width
                openSize = clamped(CGSize(width: start.width - across,
                                          height: start.height - value.translation.height), in: bounds)
                place = position(CGPoint(x: mirrored ? start.minX : start.maxX - openSize.width, y: start.maxY - openSize.height),
                                 in: CGSize(width: bounds.width - openSize.width, height: bounds.height - openSize.height))
            }
            .onEnded { _ in resizeStart = nil }
    }

    private func position(_ origin: CGPoint, in room: CGSize) -> UnitPoint {
        UnitPoint(x: room.width > 0 ? min(1, max(0, origin.x / room.width)) : 0.5,
                  y: room.height > 0 ? min(1, max(0, origin.y / room.height)) : 1)
    }
}

private struct LibraryViewRow: ViewModifier {
    func body(content: Content) -> some View {
        content
            .frame(minHeight: 44)
            .padding(.horizontal, 12)
            .background(Color.primary.opacity(0.07), in: .rect(cornerRadius: 14))
            .contentShape(.rect)
    }
}

/// Lies on the corner of a tile. Dragging it resizes all cards.
struct LibraryResizeHandle: View {
    let controller: GameLibraryControllerCoordinator

    @Environment(\.layoutDirection) private var layoutDirection
    @GestureState private var isResizing = false
    @State private var start: Double?

    var body: some View {
        let scale = controller.appearance.activeGameCardScaleBinding(isLandscape: controller.usesLandscapeGameCardScale)
        Image(systemName: "arrow.up.left.and.arrow.down.right")
            .flipsForRightToLeftLayoutDirection(true)
            .font(.footnote.bold())
            .frame(width: 32, height: 32)
            .background(.regularMaterial, in: .circle)
            .frame(width: 44, height: 44)
            .contentShape(.rect)
            .highPriorityGesture(
                // Global, since the tile itself moves when the number of columns changes.
                DragGesture(minimumDistance: 2, coordinateSpace: .global)
                    .updating($isResizing) { _, isResizing, _ in isResizing = true }
                    .onChanged { value in
                        let from = start ?? scale.wrappedValue
                        start = from
                        let across = layoutDirection == .rightToLeft ? -value.translation.width : value.translation.width
                        let next = ((from + (across + value.translation.height) / 320) * 100).rounded() / 100
                        let sizes = LibraryArrangement.cardSizes
                        scale.wrappedValue = min(sizes.upperBound, max(sizes.lowerBound, next))
                    }
            )
            .onChange(of: isResizing) { _, isResizing in
                guard !isResizing else { return }
                start = nil
                controller.library.arrangement.recordChange()
            }
            .accessibilityHidden(true)
    }
}
