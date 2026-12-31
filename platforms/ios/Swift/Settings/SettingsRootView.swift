// SettingsRootView.swift — Settings navigation root
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
#if canImport(UIKit)
import UIKit
#endif

enum SettingsStaticInfo {
    static let buildVersion = ARMSX2Bridge.buildVersion()
}

private extension View {
    /// NavigationStack keeps the pages under the top one, so a controller must not reach them.
    func controllerNavigation(covered: Bool) -> some View {
        transformEnvironment(\.controllerAccessibilityNavigationActive) { isActive in
            if covered { isActive = false }
        }
    }
}

struct SettingsRootView: View {
    let resetToRootRequest: Int
    let onNavigationPathActivityChanged: (Bool) -> Void
    let controllerInput: MenuControllerInputRouter?
    let onPreviousControllerTab: @MainActor () -> Bool
    let onNextControllerTab: @MainActor () -> Bool
    let onControllerBoundary: @MainActor (MenuControllerCommand) -> Bool
    @State private var settings = SettingsStore.shared
    @State private var controllerDestinationEntryTask: Task<Void, Never>?
    @State private var rootNeedsControllerReentry = false
    @State private var jitAvailable = false
    @State private var noJITFallbackActive = false
    @State private var searchQuery = ""
    @State private var searchResults: [SettingsSearchEntry] = []
    @Binding private var navigationPath: [SettingsPane]
    // Remembered for this launch only, so Settings opens at the top after a relaunch.
    @State private var rememberedRootPaneRawValue = ""
    @Environment(\.menuTabIsActive) private var menuTabIsActive
    /// Clearance above RootView's tab bar, the same for the root List and every pushed page.
    @Environment(\.menuTabBarContentMargin) private var tabBarContentMargin
    @Environment(\.verticalSizeClass) private var verticalSizeClass
    @Environment(\.dynamicTypeSize) private var dynamicTypeSize
    @Environment(\.layoutDirection) private var layoutDirection
    @Environment(\.isBackgroundDarkened) private var isBackgroundDarkened
#if targetEnvironment(macCatalyst)
    @State private var selectedPane: SettingsPane? = .emulator
#endif

    init(
        navigationPath: Binding<[SettingsPane]>,
        resetToRootRequest: Int = 0,
        onNavigationPathActivityChanged: @escaping (Bool) -> Void = { _ in },
        controllerInput: MenuControllerInputRouter? = nil,
        onPreviousControllerTab: @escaping @MainActor () -> Bool = { false },
        onNextControllerTab: @escaping @MainActor () -> Bool = { false },
        onControllerBoundary: @escaping @MainActor (MenuControllerCommand) -> Bool = { _ in false }
    ) {
        self._navigationPath = navigationPath
        self.resetToRootRequest = resetToRootRequest
        self.onNavigationPathActivityChanged = onNavigationPathActivityChanged
        self.controllerInput = controllerInput
        self.onPreviousControllerTab = onPreviousControllerTab
        self.onNextControllerTab = onNextControllerTab
        self.onControllerBoundary = onControllerBoundary
    }

    private var backgroundConfigured: Bool {
        settings.hasCustomBackground && settings.appearance.backgroundEnabledInSettings
    }

    private var backgroundActive: Bool {
        backgroundConfigured
    }

    private var showsPageOwnedLargeTitle: Bool {
        verticalSizeClass != .compact
            && UIDevice.current.userInterfaceIdiom == .phone
    }

    private var rememberedRootPane: SettingsPane? {
        SettingsPane(rawValue: rememberedRootPaneRawValue)
    }

    var body: some View {
#if targetEnvironment(macCatalyst)
        NavigationSplitView {
            List(SettingsPane.rootCases, selection: $selectedPane) { pane in
                Label(settings.localized(pane.title), systemImage: pane.icon)
                    .tag(pane)
            }
            .navigationTitle(settings.localized("Settings"))
            .listStyle(.sidebar)
        } detail: {
            presentedSettingsDetail(for: selectedPane)
                .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        }
        .navigationSplitViewStyle(.balanced)
        .containerBackground(backgroundActive ? Color.clear : Color(uiColor: .systemGroupedBackground), for: .navigation)
#else
        NavigationStack(path: $navigationPath) {
        ZStack {
            // Always in the tree, isActive or not: inserting it ahead of the List under a pushed
            // page could invalidate the NavigationStack and detach its controller session.
            MenuBackgroundLayer(
                isActive: menuTabIsActive && backgroundConfigured
            )
            .opacity(backgroundConfigured ? 1 : 0)

            // Stays mounted under a pushed page, so Back returns to the same spot.
            List {
            if showsPageOwnedLargeTitle {
                EmbeddedMenuLargeTitle(title: settings.localized("Settings"))
                    .listRowInsets(EdgeInsets())
                    .listRowSeparator(.hidden)
                    .listRowBackground(Color.clear)
            }

            SettingsGroup {
                SettingsSearchField(query: $searchQuery)
            }

            if isSearching {
                SettingsSearchResults(results: searchResults)
            } else {
                ForEach(SettingsPane.rootGroups, id: \.panes) { group in
                    SettingsGroup(group.title) {
                        ForEach(rows(of: group.panes), id: \.self) { row in
                            if row.count > 1 {
                                HStack(spacing: SettingsCardBackground.rowSpacing) { ForEach(row, content: paneLink) }
                                    .settingsRowsSideBySide()
                            } else {
                                ForEach(row, content: paneLink)
                            }
                        }
                        if group.panes.contains(.licenses) {
                            versionRow
                        }
                    }
                }
                SettingsGroup {
                    SettingsNote("A dot beside a setting means you changed it.")
                }
            }

            // A real row, not a margin UIKit could absorb, so the last row settles above the tab bar.
            Color.clear
                .frame(height: tabBarContentMargin)
                .listRowInsets(EdgeInsets())
                .listRowSeparator(.hidden)
                .listRowBackground(Color.clear)
                .accessibilityHidden(true)
        }
        // The tail row clears the tab bar. Zero keeps RootView's library margin
        // from adding a second, empty scroll range below it.
        // The bar above the list is empty on a portrait phone, so the title takes its place.
        .contentMargins(.top, showsPageOwnedLargeTitle ? -22 : verticalSizeClass == .compact ? 0 : nil, for: .scrollContent)
        .listSectionSpacing(16)
        .listRowSpacing(SettingsCardBackground.rowSpacing)
        .contentMargins(.bottom, 0, for: .scrollContent)
        .scrollDisabled(false)
        .scrollBounceBehavior(.always)
        .scrollDismissesKeyboard(.immediately)
        .onChange(of: searchQuery) { _, query in
            searchResults = SettingsSearch.results(for: query)
        }
        .environment(\.openSettingsPane, openPane)
        .controllerNavigation(covered: !navigationPath.isEmpty)
        .scrollContentBackground(backgroundActive ? .hidden : .automatic)
        .background {
            settingsRightStickScrollTarget(
                id: "settings.root-scroll",
                isEnabled: menuTabIsActive && navigationPath.isEmpty
            )
        }
        .onAppear {
            if menuTabIsActive {
                refreshJITStatus()
            }
            // The path change can precede registration of the row probes, so
            // enter again once the List is back on screen.
            if rootNeedsControllerReentry && navigationPath.isEmpty {
                rootNeedsControllerReentry = false
                scheduleControllerDestinationEntry()
            }
        }
#if canImport(UIKit)
        .onReceive(
            NotificationCenter.default.publisher(
                for: UIApplication.didBecomeActiveNotification
            )
        ) { _ in
            if menuTabIsActive {
                refreshJITStatus()
            }
        }
#endif
        }
        .stableMenuContentGlassContainer()
        .clearNavigationContainerBackground()
        .navigationTitle(
            (showsPageOwnedLargeTitle && navigationPath.isEmpty) || verticalSizeClass == .compact
                ? ""
                : settings.localized("Settings")
        )
        .toolbar {
            // Not tied to the path: an item put back during the Back animation
            // never shows, and the next page then opens too high.
            if verticalSizeClass == .compact {
                ToolbarItem(id: "menu.settingsCollapsedTitle", placement: .principal) {
                    EmbeddedMenuCompactTitle(
                        title: settings.localized("Settings")
                    )
                }
            }
        }
        .toolbarBackground(
            backgroundActive ? .hidden : .automatic,
            for: .navigationBar
        )
        .navigationBarTitleDisplayMode(.inline)
        .modifier(TopSpacer())
        .navigationDestination(for: SettingsPane.self) { pane in
            presentedSettingsDetail(for: pane)
                // The safe area spacer already clears the tab bar.
                .contentMargins(.bottom, 0, for: .scrollContent)
                .background {
                    if pane != .appearance {
                        settingsRightStickScrollTarget(
                            id: "settings.detail-scroll.\(pane.rawValue)",
                            isEnabled: menuTabIsActive
                                && navigationPath.last == pane
                        )
                    }
                }
                // A page sliding out counts as covered too.
                .controllerNavigation(covered: navigationPath.last != pane)
        }
        }
        .onChange(of: resetToRootRequest) { _, _ in
            guard !navigationPath.isEmpty else { return }
            var transaction = Transaction(animation: nil)
            transaction.disablesAnimations = true
            withTransaction(transaction) {
                navigationPath.removeAll()
            }
        }
        .onChange(of: navigationPath) { previousPath, currentPath in
            // Read from the route: the List can drop its focused probe before the session sees
            // the scope change, which could leave Language remembered instead of the pane.
            if previousPath.isEmpty, let selectedPane = currentPath.first {
                rememberedRootPaneRawValue = selectedPane.rawValue
                rootNeedsControllerReentry = true
            }
            if currentPath.isEmpty, menuTabIsActive {
                refreshJITStatus()
            }
            onNavigationPathActivityChanged(!currentPath.isEmpty)
            scheduleControllerDestinationEntry()
        }
        .onAppear {
            onNavigationPathActivityChanged(!navigationPath.isEmpty)
            if !navigationPath.isEmpty {
                scheduleControllerDestinationEntry()
            }
        }
        .onDisappear {
            controllerDestinationEntryTask?.cancel()
            controllerDestinationEntryTask = nil
        }
        .controllerAccessibilityNavigation(
            controllerInput: controllerInput,
            isActive: menuTabIsActive,
            scopeKey: settingsControllerScopeKey,
            priority: 80,
            orbStyle: .plain,
            onBack: handleControllerBack,
            onContextMenu: SettingsNavigator.shared.showFocusedInfo,
            onPreviousTab: onPreviousControllerTab,
            onNextTab: onNextControllerTab,
            onBoundary: onControllerBoundary,
            boundaryRules: [
                ControllerAccessibilityBoundaryRule(
                    direction: .up,
                    fromLabel: rootControllerTargetOrder[0],
                    requiresFreshPress: navigationPath.isEmpty
                ),
                ControllerAccessibilityBoundaryRule(
                    direction: .down,
                    fromLabel: rootControllerTargetOrder.last ?? "",
                    requiresFreshPress: navigationPath.isEmpty
                ),
            ],
            // Wrap only after a fresh Up press at the search field. Held traversal
            // stops at both endpoints; Down on the last row enters the tab bar.
            directionalLinks: navigationPath.isEmpty && rootControllerTargetOrder.count > 1 ? [
                ControllerAccessibilityDirectionalLink(
                    fromLabel: rootControllerTargetOrder[0],
                    direction: .up,
                    toLabel: rootControllerTargetOrder.last ?? ""
                ),
            ] + twoColumnLinks : [],
            wrapsAtListEnds: !navigationPath.isEmpty,
            // Long lazy Lists use the ordered target graph; each root row has one full-row
            // target, so no second focusable control comes from the Button style.
            usesExplicitTargetGeometryOnly: navigationPath.isEmpty
                || navigationPath.last == .menuSounds,
            // Root Settings and every destination use the Emulator-style
            // direct UIKit scroll path. Focus travels naturally between a
            // guarded top edge and the tab-bar-safe bottom edge.
            preservesFocusDuringRightStickScrolling: false,
            focusScrollBehavior: .maintainWithinViewport,
            scrollAnimationDuration: 0.16,
            focusTopAlignmentMargin: 84,
            focusBottomAlignmentMargin: 84,
            preferredInitialFocusLabel: settingsPreferredInitialFocusLabel,
            declaredTargetOrder: settingsControllerTargetOrder
        )
#endif
    }

    private var settingsControllerScopeKey: String {
        if let pane = navigationPath.last {
            return "settings.detail.\(pane.rawValue)"
        }
        return "settings.root"
    }

    private var settingsPreferredInitialFocusLabel: String? {
        guard navigationPath.isEmpty else { return nil }
        let order = rootControllerTargetOrder
        // The remembered row can be gone: a search result, after the search was cleared.
        return [
            controllerInput?.rememberedNavigationFocusKey(forScope: "settings.root")
                .map(ControllerAccessibilityNavigationSession.navigationID),
            rememberedRootPane.map(Self.rootControllerID),
        ]
        .compactMap { $0 }
        .first(where: order.contains)
            ?? order.first { $0 != SettingsSearchField.controllerID }
    }

    /// Settings Lists and destination Forms are implemented by private UIKit
    /// collection views which sit beside SwiftUI backgrounds rather than inside
    /// them. A full-surface local marker provides deterministic ownership and
    /// outranks the navigation-wide fallback without adding timers.
    private func settingsRightStickScrollTarget(
        id: String,
        isEnabled: Bool
    ) -> some View {
        ControllerRightStickScrollTarget(
            controllerInput: controllerInput,
            axes: .vertical,
            priority: 240,
            isEnabled: isEnabled,
            searchesNearbyScrollViews: true
        )
        .id(id)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .allowsHitTesting(false)
        .accessibilityHidden(true)
    }

    /// Each page publishes its own order through SettingsForm.
    private var settingsControllerTargetOrder: [String]? {
        navigationPath.isEmpty ? rootControllerTargetOrder : nil
    }

    private func scheduleControllerDestinationEntry() {
        guard let controllerInput,
              controllerInput.isControllerNavigationEnabled else { return }
        controllerDestinationEntryTask?.cancel()
        let destinationScope = settingsControllerScopeKey
        controllerDestinationEntryTask = Task { @MainActor in
            await Task.yield()
            guard !Task.isCancelled else { return }
            _ = controllerInput.requestNavigationSessionEntry(
                preferLast: false,
                matchingScopePrefix: destinationScope
            )
            controllerDestinationEntryTask = nil
        }
    }

    private var isSearching: Bool {
        !searchQuery.trimmingCharacters(in: .whitespaces).isEmpty
    }

    private static func rootControllerID(_ pane: SettingsPane) -> String {
        "settings.root.\(pane.rawValue)"
    }

    private var rootControllerTargetOrder: [String] {
        [SettingsSearchField.controllerID] + (isSearching
            ? searchResults.indices.map(SettingsSearchResults.controllerID)
            : SettingsPane.rootCases.map(Self.rootControllerID))
    }

    /// Pairs on a phone held sideways, where one long column shows two rows.
    private var usesTwoColumns: Bool {
        verticalSizeClass == .compact && !dynamicTypeSize.isAccessibilitySize
    }

    private func rows(of panes: [SettingsPane]) -> [[SettingsPane]] {
        let size = usesTwoColumns ? 2 : 1
        return stride(from: 0, to: panes.count, by: size).map { Array(panes[$0..<min($0 + size, panes.count)]) }
    }

    @ViewBuilder
    private func paneLink(_ pane: SettingsPane) -> some View {
        if pane == .language {
            SettingsPicker(pane.title, id: Self.rootControllerID(pane), selection: Bindable(settings).appLanguage,
                           options: AppLanguage.options, icon: pane.icon)
        } else {
            SettingsLink(pane, id: Self.rootControllerID(pane), value: rootValue(for: pane), icon: pane.icon)
        }
    }

    private var twoColumnLinks: [ControllerAccessibilityDirectionalLink] {
        guard usesTwoColumns, !isSearching else { return [] }
        let rows = [[SettingsSearchField.controllerID]]
            + SettingsPane.rootGroups.flatMap { self.rows(of: $0.panes) }.map { $0.map(Self.rootControllerID) }
        let sideways: (MenuControllerCommand, MenuControllerCommand) =
            layoutDirection == .rightToLeft ? (.left, .right) : (.right, .left)
        var links: [ControllerAccessibilityDirectionalLink] = []
        for row in rows where row.count > 1 {
            links.append(.init(fromLabel: row[0], direction: sideways.0, toLabel: row[1]))
            links.append(.init(fromLabel: row[1], direction: sideways.1, toLabel: row[0]))
        }
        for (upper, lower) in zip(rows, rows.dropFirst()) {
            for (column, id) in upper.enumerated() {
                links.append(.init(fromLabel: id, direction: .down, toLabel: lower[min(column, lower.count - 1)]))
            }
            for (column, id) in lower.enumerated() {
                links.append(.init(fromLabel: id, direction: .up, toLabel: upper[min(column, upper.count - 1)]))
            }
        }
        return links
    }

    private func rootValue(for pane: SettingsPane) -> String? {
        switch pane {
        case .settingsPresets:
            return BuiltInSettingsPreset.active(settings: settings)?.rawValue ?? "Custom"
        case .framePacing:
            return settings.framePacingPreset.label
        case .jitStatus:
            if noJITFallbackActive { return "Off" }
            return jitAvailable ? "On" : "Not detected"
        default:
            return nil
        }
    }

    private var versionRow: some View {
        HStack(spacing: 10) {
            SettingsRowIcon(name: "info.circle")
            SettingsRowStack {
                SettingsLabel("Version")
                Text(SettingsStaticInfo.buildVersion)
                    .font(.caption)
                    .opacity(SettingsCardBackground.quietText)
            }
        }
        .accessibilityElement(children: .combine)
    }

    @MainActor
    private func handleControllerBack() -> Bool {
        if navigationPath.isEmpty {
            guard isSearching else { return false }
            searchQuery = ""
            return true
        }
        navigationPath.removeLast()
        return true
    }

    private func refreshJITStatus() {
        jitAvailable = ARMSX2Bridge.isJITAvailable()
        noJITFallbackActive = ARMSX2Bridge.isNoJITFallbackActive()
    }

    @ViewBuilder
    private func presentedSettingsDetail(
        for pane: SettingsPane?
    ) -> some View {
        SettingsDestination(pane: pane)
            // One inset for every page instead of a spacer in each; the nested scroll view
            // reads it, so the last row settles above the tab bar.
            .safeAreaInset(edge: .bottom, spacing: 0) {
                Color.clear
                    .frame(height: tabBarContentMargin)
                    .allowsHitTesting(false)
                    .accessibilityHidden(true)
            }
            .settingsPageSurface()
            .toolbar {
                // The bar's own title is always white.
                if let pane, backgroundActive, settings.appearance.usesDarkText, !isBackgroundDarkened {
                    ToolbarItem(placement: .principal) {
                        Text(settings.localized(pane.title))
                            .font(.headline)
                            .foregroundStyle(settings.appearance.controllerTextAppearance.contentColor ?? .primary)
                            .accessibilityAddTraits(.isHeader)
                    }
                }
            }
            .environment(\.openSettingsPane, openPane)
    }

    private func openPane(_ pane: SettingsPane, at row: String?) {
        if let row {
            SettingsNavigator.shared.jump(to: row)
            controllerInput?.rememberNavigationFocusKey(
                ControllerAccessibilityNavigationSession.explicitKey(row),
                forScope: "settings.detail.\(pane.rawValue)"
            )
        }
#if targetEnvironment(macCatalyst)
        selectedPane = pane
#else
        if let index = navigationPath.firstIndex(of: pane) {
            navigationPath.removeSubrange((index + 1)...)
        } else {
            navigationPath.append(pane)
        }
#endif
    }
}

/// Room above the list. On iOS 26 it also blurs what scrolls under the status bar, as the sub pages do.
private struct TopSpacer: ViewModifier {
    func body(content: Content) -> some View {
        if #available(iOS 26.0, *) {
            // With the clock hidden, a bar without text blurs nothing.
            content.safeAreaBar(edge: .top, spacing: 8) {
                Text(verbatim: " ").font(.system(size: 1)).frame(height: 6).accessibilityHidden(true)
            }
        } else {
            content.safeAreaInset(edge: .top) { Color.clear.frame(height: 6) }
        }
    }
}
