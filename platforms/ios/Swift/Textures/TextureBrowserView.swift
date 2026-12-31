// TextureBrowserView.swift — the catalogue as a grid of game covers, as Android shows it
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct TextureBrowserView: View {
    private enum Item: Identifiable {
        case pack(TextureCatalogPack)
        case creator(TextureCreatorGroup)

        var id: String {
            switch self {
            case .pack(let pack): "texture-browser.pack.\(pack.id)"
            case .creator(let group): "texture-browser.creator.\(group.key)"
            }
        }
    }

    let model: TextureCatalogModel
    let controllerInput: MenuControllerInputRouter?
    @Environment(\.dismiss) private var dismiss
    @Environment(\.openURL) private var openURL
    @State private var settings = SettingsStore.shared
    @State private var sort = TextureSort.game
    @State private var filter: TextureFilter
    @State private var query: String
    @State private var creator: String?
    @State private var shuffles = false
    @State private var seed: UInt64 = 0
    @State private var width: CGFloat = 0
    @State private var openPack: TextureCatalogPack?
    @State private var showsSearchKeyboard = false

    init(model: TextureCatalogModel, controllerInput: MenuControllerInputRouter?, search: String? = nil) {
        self.model = model
        self.controllerInput = controllerInput
        _filter = State(initialValue: model.context == nil || search != nil ? .all : .mine)
        _query = State(initialValue: search ?? "")
    }

    private var usesController: Bool { controllerInput?.isControllerNavigationEnabled == true }

    var body: some View {
        let shown = items
        let columns = TextureCatalog.columns(width: Double(width))
        NavigationStack {
            ScrollView {
                VStack(alignment: .leading, spacing: 14) {
                    header(shown.group)
                    if model.packs == nil && !model.failed {
                        ProgressView()
                            .frame(maxWidth: .infinity)
                            .padding(.top, 40)
                    } else if shown.items.isEmpty {
                        Text(settings.localized(model.failed
                            ? "Could not reach the texture catalogue. Check your connection and try again." : "No packs match."))
                            .foregroundStyle(.secondary)
                            .frame(maxWidth: .infinity)
                            .padding(.top, 40)
                    } else {
                        grid(shown.items, columns: columns)
                    }
                }
                .padding(.horizontal, 16)
                .padding(.bottom, 20)
            }
            // A scroll view is as wide as its content, so without minWidth 0 the grid never shrinks after a rotation.
            .frame(minWidth: 0, maxWidth: .infinity)
            .onGeometryChange(for: CGFloat.self) { $0.size.width - 32 } action: { width = $0 }
            // Automatic in controller mode, where the Search Packs row stands in for it.
            .searchable(
                text: $query,
                placement: .navigationBarDrawer(displayMode: usesController ? .automatic : .always),
                prompt: Text(settings.localized("Search packs…"))
            )
            .navigationTitle(settings.localized("Download Texture Packs"))
            .navigationBarTitleDisplayMode(.inline)
            .toolbar { toolbar }
        }
        .controllerAccessibilityNavigation(
            controllerInput: controllerInput,
            scopeKey: "texture-browser",
            priority: 650,
            onBack: {
                if creator != nil {
                    creator = nil
                } else if model.active == nil {
                    dismiss()
                }
                return true
            },
            directionalLinks: links(shown.items, columns: columns, inCreator: shown.group != nil),
            usesExplicitTargetGeometryOnly: true,
            focusScrollBehavior: .maintainWithinViewport,
            focusTopAlignmentMargin: 20,
            focusBottomAlignmentMargin: 20,
            preferredInitialFocusLabel: shown.items.first?.id ?? "texture-browser.filter",
            declaredTargetOrder: headerTargets(inCreator: shown.group != nil, toolbar: true) + shown.items.map(\.id)
        )
        .task {
            guard model.packs == nil else { return }
            await model.refreshInstalled()
            await model.load()
            if let title = model.title, query == model.context, items.items.isEmpty { query = title }
        }
        // Closing mid-install would hide the only place that shows the install and can cancel it.
        .interactiveDismissDisabled(model.active != nil)
        .modifier(PageSizedOnPad())
        .sheet(item: $openPack) { pack in
            TexturePackPage(pack: pack, model: model, controllerInput: controllerInput)
        }
        .fullScreenCover(isPresented: $showsSearchKeyboard) {
            OrbitKeysKeyboardView(
                title: settings.localized("Search packs…"),
                initialText: query,
                startsInNormalKeyboard: true,
                onCommit: { text in
                    query = text
                    showsSearchKeyboard = false
                },
                onCancel: { showsSearchKeyboard = false }
            )
            .presentationBackground(.clear)
            .appStatusBarHidden()
        }
        .onChange(of: query) { listChanged() }
        .onChange(of: filter) { listChanged() }
        .onChange(of: sort) {
            creator = nil
            listChanged()
        }
        .onChange(of: shuffles) { if shuffles { seed = .random(in: 0...UInt64.max) } }
        .contextMenuPanelTextAppearance(text: .white)
    }

    @ToolbarContentBuilder private var toolbar: some ToolbarContent {
        ToolbarItem(placement: .topBarLeading) {
            Button(settings.localized("Done")) {
                if model.active == nil { dismiss() }
            }
            .opacity(model.active == nil ? 1 : 0.4)
            .controllerAccessibilityActionTarget(id: "texture-browser.done", label: settings.localized("Done")) {
                if model.active == nil { dismiss() }
            }
        }
        ToolbarItem(placement: .topBarTrailing) {
            Picker(settings.localized("Sort"), selection: $sort) {
                ForEach(TextureSort.allCases, id: \.self) { Text(title($0)).tag($0) }
            }
            .pickerStyle(.menu)
            .controllerAccessibilityOptionsPickerTarget(
                id: "texture-browser.sort", label: settings.localized("Sort"), selection: $sort,
                options: TextureSort.allCases.map { (id: $0, title: title($0)) })
        }
    }

    @ViewBuilder private func header(_ group: TextureCreatorGroup?) -> some View {
        if usesController {
            Button {
                showsSearchKeyboard = true
            } label: {
                Label(query.isEmpty ? settings.localized("Search packs…") : query, systemImage: "magnifyingglass")
            }
            .controllerAccessibilityActionTarget(id: "texture-browser.search", label: settings.localized("Search packs…")) {
                showsSearchKeyboard = true
            }
        }
        HStack(spacing: 10) {
            Picker(settings.localized("Show"), selection: $filter) {
                ForEach(TextureFilter.allCases, id: \.self) { Text(title($0)).tag($0) }
            }
            .pickerStyle(.segmented)
            .labelsHidden()
            .controllerAccessibilityOptionsPickerTarget(
                id: "texture-browser.filter", label: settings.localized("Show"), selection: $filter,
                options: TextureFilter.allCases.map { (id: $0, title: title($0)) })
            if filter == .all {
                Toggle(isOn: $shuffles) {
                    Label(settings.localized("Shuffle"), systemImage: "shuffle")
                }
                .toggleStyle(.button)
                .labelStyle(.iconOnly)
                .controllerAccessibilityToggleTarget(
                    id: "texture-browser.shuffle", label: settings.localized("Shuffle"), isOn: $shuffles)
            }
        }
        Text(counts)
            .font(.caption)
            .foregroundStyle(.secondary)
        if !model.hidden.isEmpty {
            Button(settings.localized("Show Hidden Packs")) { model.showHidden() }
                .font(.caption)
                .controllerAccessibilityActionTarget(id: "texture-browser.hidden", label: settings.localized("Show Hidden Packs")) {
                    model.showHidden()
                }
        }
        if let group {
            creatorHeader(group)
        }
    }

    private var counts: String {
        String(format: settings.localized("%@ packs · %@ creators"), (model.packs?.count ?? 0).formatted(),
               model.creatorCount.formatted())
            + " · " + settings.localized("Links from the Texture Packs Archive by Sad Origami")
    }

    private func creatorHeader(_ group: TextureCreatorGroup) -> some View {
        HStack(spacing: 12) {
            CreatorAvatar(name: group.key, avatar: group.avatar, size: 40)
            VStack(alignment: .leading, spacing: 2) {
                Text(verbatim: group.key.isEmpty ? settings.localized("Unknown creator") : group.key)
                    .font(.headline)
                Text(packCount(group.packs.count))
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
            Spacer()
            Button {
                creator = nil
            } label: {
                Label(settings.localized("All Creators"), systemImage: "chevron.backward")
            }
            .controllerAccessibilityActionTarget(id: "texture-browser.creators", label: settings.localized("All Creators")) {
                creator = nil
            }
        }
        .padding(14)
        .background(SettingsCardBackground().clipShape(RoundedRectangle(cornerRadius: 26, style: .continuous)))
    }

    private var cellWidth: CGFloat {
        let columns = CGFloat(TextureCatalog.columns(width: Double(width)))
        return max(1, (width - 10 * (columns - 1)) / columns)
    }

    private func grid(_ items: [Item], columns: Int) -> some View {
        let cell = cellWidth
        return LazyVGrid(columns: Array(repeating: GridItem(.fixed(cell), spacing: 10), count: columns),
                         alignment: .leading, spacing: 10) {
            ForEach(items) { item in
                switch item {
                case .pack(let pack): packCell(pack, width: cell)
                case .creator(let group): creatorCell(group, width: cell)
                }
            }
        }
    }

    private func packCell(_ pack: TextureCatalogPack, width: CGFloat) -> some View {
        let action = model.action(for: pack)
        let installing = model.active == pack.id
        let ring: Color = installing ? Color(red: 0.31, green: 0.56, blue: 0.97)
            : action == .installed ? Color(red: 0.36, green: 0.89, blue: 0.61).opacity(0.85)
            : action == .update ? Color(red: 1, green: 0.78, blue: 0.34) : .white.opacity(0.1)
        return Button {
            openPack = pack
        } label: {
            ZStack(alignment: .bottomLeading) {
                TexturePackCover(title: pack.gameTitle.isEmpty ? pack.name : pack.gameTitle,
                                 serial: model.installSerial(for: pack), width: width, height: width * 1.1,
                                 cornerRadius: 14)
                LinearGradient(stops: [.init(color: .clear, location: 0.35), .init(color: .black.opacity(0.6), location: 0.6),
                                       .init(color: .black.opacity(0.9), location: 1)],
                               startPoint: .top, endPoint: .bottom)
                VStack(alignment: .leading, spacing: 4) {
                    Text(verbatim: pack.name)
                        .font(.subheadline.weight(.bold))
                        .lineLimit(2)
                    HStack(spacing: 6) {
                        CreatorAvatar(name: pack.lead?.name ?? "", avatar: pack.lead?.avatar, size: 18)
                        Text(verbatim: pack.creatorText.isEmpty ? settings.localized("Unknown creator") : pack.creatorText)
                            .font(.caption)
                            .lineLimit(1)
                    }
                }
                .foregroundStyle(.white)
                .multilineTextAlignment(.leading)
                .padding(8)
            }
            .frame(width: width, height: width * 1.1)
            .clipShape(RoundedRectangle(cornerRadius: 14, style: .continuous))
            .overlay(RoundedRectangle(cornerRadius: 14, style: .continuous).strokeBorder(ring, lineWidth: 1.5))
            .overlay(alignment: .topTrailing) { badge(action) }
            .overlay {
                if installing {
                    ProgressView()
                        .controlSize(.large)
                        .tint(.white)
                        .padding(12)
                        .background(.black.opacity(0.55), in: Circle())
                }
            }
        }
        .buttonStyle(.plain)
        .contextMenu { menu(pack, action: action) }
        .controllerAccessibilityActionTarget(id: Item.pack(pack).id, label: pack.name) { openPack = pack }
    }

    @ViewBuilder private func badge(_ action: TextureInstallAction) -> some View {
        if action != .download {
            Image(systemName: action == .installed ? "checkmark" : "arrow.up")
                .font(.caption.weight(.bold))
                .foregroundStyle(.white)
                .frame(width: 24, height: 24)
                .background(action == .installed ? Color(red: 0.18, green: 0.62, blue: 0.39)
                            : Color(red: 0.79, green: 0.54, blue: 0.07), in: Circle())
                .padding(6)
                .accessibilityLabel(settings.localized(action == .installed ? "Installed" : "Update"))
        }
    }

    // Touch only: a controller reaches the same actions on the pack page.
    @ViewBuilder private func menu(_ pack: TextureCatalogPack, action: TextureInstallAction) -> some View {
        if action != .installed && model.active == nil {
            Button {
                model.start(pack)
            } label: {
                Label(settings.localized(action == .update ? "Update" : "Download"), systemImage: "arrow.down.circle")
            }
        }
        if let source = pack.source {
            Button { openURL(source) } label: { Label(settings.localized("Source ↗"), systemImage: "link") }
        }
#if !ARMSX2_APP_STORE
        // App Review wants a tip to a creator to be an in-app purchase.
        if let tip = pack.lead?.tip {
            Button { openURL(tip) } label: { Label(settings.localized("Tip the creator ↗"), systemImage: "heart") }
        }
#endif
        if let socials = pack.lead?.socials {
            Button { openURL(socials) } label: { Label(settings.localized("Socials ↗"), systemImage: "person.2") }
        }
        Button { openURL(ReportSheet.contact) } label: {
            Label(settings.localized("Report This Pack"), systemImage: "exclamationmark.bubble")
        }
        Button { model.hide(pack) } label: { Label(settings.localized("Hide This Pack"), systemImage: "eye.slash") }
    }

    private func creatorCell(_ group: TextureCreatorGroup, width: CGFloat) -> some View {
        let colour = Color.creator(group.key)
        return Button {
            creator = group.key
        } label: {
            ZStack(alignment: .bottomLeading) {
                LinearGradient(colors: [colour, colour.opacity(0.5)], startPoint: .topLeading, endPoint: .bottomTrailing)
                    .background(.black)
                Text(verbatim: TextureCatalog.initials(group.key))
                    .font(.system(size: width * 0.32, weight: .black))
                    .foregroundStyle(.white.opacity(0.85))
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                if let avatar = group.avatar {
                    AsyncImage(url: avatar) { $0.resizable().scaledToFill() } placeholder: { Color.clear }
                        .frame(width: width, height: width * 1.1)
                }
                LinearGradient(colors: [.clear, .black.opacity(0.8)], startPoint: .center, endPoint: .bottom)
                VStack(alignment: .leading, spacing: 2) {
                    Text(verbatim: group.key.isEmpty ? settings.localized("Unknown creator") : group.key)
                        .font(.subheadline.weight(.bold))
                        .lineLimit(2)
                    Text(packCount(group.packs.count))
                        .font(.caption)
                }
                .foregroundStyle(.white)
                .padding(8)
            }
            .frame(width: width, height: width * 1.1)
            .clipShape(RoundedRectangle(cornerRadius: 14, style: .continuous))
        }
        .buttonStyle(.plain)
        .controllerAccessibilityActionTarget(
            id: Item.creator(group).id, label: group.key.isEmpty ? settings.localized("Unknown creator") : group.key
        ) {
            creator = group.key
        }
    }

    private func packCount(_ count: Int) -> String {
        count == 1 ? settings.localized("1 pack") : String(format: settings.localized("%@ packs"), count.formatted())
    }

    private func title(_ sort: TextureSort) -> String {
        switch sort {
        case .game: settings.localized("Game")
        case .serial: settings.localized("Serial")
        case .creator: settings.localized("Creator")
        }
    }

    private func title(_ filter: TextureFilter) -> String {
        switch filter {
        case .all: settings.localized("All")
        case .mine: settings.localized("My Games")
        case .installed: settings.localized("Installed")
        }
    }

    /// What the grid shows, and the creator it is narrowed to, if any.
    private var items: (items: [Item], group: TextureCreatorGroup?) {
        let filtered = (model.packs ?? []).filter { pack in
            guard TextureCatalog.matches(pack, query: query),
                  filter == .installed || !model.hidden.contains(pack.id) else { return false }
            switch filter {
            case .all: return true
            case .mine: return model.isMine(pack)
            case .installed: return model.marks[pack.id] != nil
            }
        }
        var group: TextureCreatorGroup?
        var items: [Item]
        if sort == .creator {
            let groups = TextureCatalog.creatorGroups(filtered)
            group = creator.flatMap { key in groups.first { $0.key == key } }
            items = group.map { $0.packs.map(Item.pack) } ?? groups.map(Item.creator)
        } else {
            items = TextureCatalog.contextFirst(TextureCatalog.sorted(filtered, by: sort), context: model.context)
                .map(Item.pack)
        }
        if shuffles && filter == .all {
            items = TextureCatalog.shuffleOrder(count: items.count, seed: seed).map { items[$0] }
        }
        return (items, group)
    }

    private func headerTargets(inCreator: Bool, toolbar: Bool) -> [String] {
        (toolbar ? ["texture-browser.done", "texture-browser.sort"] : [])
            + (usesController ? ["texture-browser.search"] : []) + ["texture-browser.filter"]
            + (filter == .all ? ["texture-browser.shuffle"] : []) + (model.hidden.isEmpty ? [] : ["texture-browser.hidden"])
            + (inCreator ? ["texture-browser.creators"] : [])
    }

    /// Down and Up move by a whole row; Up from the top row goes back to the controls above the grid.
    private func links(_ items: [Item], columns: Int, inCreator: Bool) -> [ControllerAccessibilityDirectionalLink] {
        let header = ControllerAccessibilityDirectionalLink.nearest(of: headerTargets(inCreator: inCreator, toolbar: false))
        return items.indices.flatMap { index -> [ControllerAccessibilityDirectionalLink] in
            let next = TextureCatalog.gridNeighbours(of: index, count: items.count, columns: columns)
            let down = next.down == index ? ControllerAccessibilityDirectionalLink.navigationBoundary : items[next.down].id
            return [.init(fromLabel: items[index].id, direction: .up, toLabel: next.up.map { items[$0].id } ?? header),
                    .init(fromLabel: items[index].id, direction: .down, toLabel: down)]
        }
    }

    // A search or filter that empties the creator shown goes back to all creators.
    private func listChanged() {
        if shuffles { seed = .random(in: 0...UInt64.max) }
        if creator != nil && items.group == nil { creator = nil }
    }
}

private struct PageSizedOnPad: ViewModifier {
    func body(content: Content) -> some View {
        if #available(iOS 18.0, *) {
            content.presentationSizing(.page)
        } else {
            content
        }
    }
}
