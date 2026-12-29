// LibraryEditing.swift — Dragging the library's tiles around and ticking the games of a new folder
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct LibraryDrop: DropDelegate {
    let arrangement: LibraryArrangement
    var hovered: (CGPoint) -> Void = { _ in }
    var exited: () -> Void = {}
    let dropped: () -> Bool

    func validateDrop(info: DropInfo) -> Bool { arrangement.lifted != nil }
    func dropEntered(info: DropInfo) { _ = dropUpdated(info: info) }
    func performDrop(info: DropInfo) -> Bool { dropped() }

    func dropUpdated(info: DropInfo) -> DropProposal? {
        arrangement.dragEntered()
        hovered(info.location)
        return DropProposal(operation: .move)
    }

    func dropExited(info: DropInfo) {
        arrangement.dragExited()
        exited()
    }
}

/// Lies over a tile while the library is edited or a new folder's games are picked.
struct LibraryTileEditing: ViewModifier {
    let item: LibraryItem
    let controller: GameLibraryControllerCoordinator
    let style: GameLibraryCardStyle
    var row = false

    @Environment(\.uiAccentColour) private var accentColour
    @Environment(\.layoutDirection) private var layoutDirection

    private var arrangement: LibraryArrangement { controller.library.arrangement }

    func body(content: Content) -> some View {
        let picking = arrangement.newFolder != nil
        Group {
            if picking || arrangement.isEditing {
                // Glass is drawn over what lies on it, so an edited tile gets a glass group of its own.
                content.isolatedMenuGlassContainer()
            } else {
                content
            }
        }
            .opacity(arrangement.dragged == item.key ? 0.3 : picking && item.game == nil ? 0.35 : 1)
            .allowsHitTesting(!picking && !arrangement.isEditing)
            .accessibilityHidden(picking)
            .overlay {
                if let folder = arrangement.newFolder {
                    if let game = item.game { tick(game, in: folder) }
                } else if arrangement.isEditing {
                    handle
                }
            }
            // A folder's context menu does not pass these on from the row inside.
            .listRowInsets(row ? EdgeInsets(top: 6, leading: 12, bottom: 6, trailing: 12) : nil)
            .listRowSeparator(row ? .hidden : .automatic)
            .listRowBackground(row ? Color.clear : nil)
    }

    /// Two columns have their neighbours at the sides, as the grid has.
    private var stacked: Bool { row && !controller.usesTwoColumnList }

    private func outline(_ opacity: Double, fill: Double) -> some View {
        RoundedRectangle(cornerRadius: row ? 16 : style.resolvedGameCardCornerRadius)
            .fill(accentColour.opacity(fill))
            .strokeBorder(accentColour.opacity(opacity), lineWidth: 2)
            .contentShape(.rect)
    }

    private func tick(_ game: ISOEntry, in folder: LibraryLayout.Folder) -> some View {
        let picked = folder.members.contains(game.libraryKey)
        return Button {
            controller.toggleNewFolderGame(game)
        } label: {
            outline(picked ? 1 : 0, fill: picked ? 0.15 : 0)
                .overlay(alignment: .topLeading) {
                    Image(systemName: picked ? "checkmark.circle.fill" : "circle")
                        .font(.title2)
                        .foregroundStyle(picked ? accentColour : .white)
                        .shadow(radius: 3)
                        .padding(10)
                }
        }
        .buttonStyle(.plain)
        .accessibilityLabel(game.displayName)
        .accessibilityAddTraits(picked ? .isSelected : [])
    }

    private var handle: some View {
        GeometryReader { proxy in
            let takesGame = arrangement.groupTarget == item.key
            outline(takesGame ? 1 : 0.35, fill: takesGame ? 0.35 : 0)
                .overlay {
                    if takesGame { Image(systemName: "folder.badge.plus").font(.largeTitle.bold()) }
                }
                .onTapGesture {
                    if item.game == nil { controller.openFolder(item.id, at: proxy.scrollAnchor) }
                }
                .onDrag {
                    arrangement.beginDrag(item.key)
                } preview: {
                    dragPreview
                }
                .onDrop(of: [.data], delegate: LibraryDrop(arrangement: arrangement) { location in
                    let x = location.x / proxy.size.width, y = location.y / proxy.size.height
                    arrangement.hover(
                        over: item.key,
                        middle: (stacked || abs(x - 0.5) < 0.28) && abs(y - 0.5) < 0.3,
                        after: stacked ? y > 0.5 : (x > 0.5) != (layoutDirection == .rightToLeft)
                    )
                } dropped: {
                    controller.dropLibraryItem()
                })
        }
        .overlay(alignment: .topLeading) {
            LibraryTileMenu(item: item, arrangement: arrangement, stacked: stacked)
        }
        .overlay(alignment: .bottomTrailing) {
            // On the corner, clear of a long title.
            if !row { LibraryResizeHandle(controller: controller).padding([.trailing, .bottom], -12) }
        }
    }

    @ViewBuilder
    private var dragPreview: some View {
        let width = 126 * style.resolvedGameCardScale * style.resolvedGameCardWidthScale
        let height = 189 * style.resolvedGameCardScale * style.resolvedGameCardHeightScale
        if !row, let game = item.game, let url = game.coverURL,
           let cover = CoverThumbnailCache.shared.cachedImage(
               for: url, signature: game.coverSignature, width: width, height: height,
               scale: UIApplication.shared.appScreen.scale
           ) {
            Image(uiImage: cover)
                .resizable()
                .scaledToFill()
                .frame(width: width, height: height)
                .clipShape(.rect(cornerRadius: style.resolvedGameCoverCornerRadius))
        } else {
            Label(arrangement.title(of: item.key), systemImage: item.game == nil ? "folder.fill" : "opticaldisc")
                .font(.headline)
                .padding()
        }
    }
}

/// The same moves without dragging, for VoiceOver and for a long way through a big library.
private struct LibraryTileMenu: View {
    let item: LibraryItem
    let arrangement: LibraryArrangement
    let stacked: Bool

    @Environment(\.layoutDirection) private var layoutDirection

    var body: some View {
        let settings = SettingsStore.shared
        let keys = arrangement.items.map(\.key)
        let forward = stacked ? "Move Down" : layoutDirection == .rightToLeft ? "Move Left" : "Move Right"
        let backward = stacked ? "Move Up" : layoutDirection == .rightToLeft ? "Move Right" : "Move Left"
        Menu {
            if case .folder(let folder, _) = item {
                Button(settings.localized("Customize Folder"), systemImage: "paintpalette") {
                    arrangement.styledFolder = folder
                }
            } else if arrangement.openFolderID != nil {
                Button(settings.localized("Take Out of Folder"), systemImage: "folder.badge.minus") {
                    arrangement.takeOut(item.key)
                }
            } else {
                Menu(settings.localized("Group With"), systemImage: "folder.badge.plus") {
                    ForEach(keys.filter { $0 != item.key }, id: \.self) { key in
                        Button(arrangement.title(of: key)) { arrangement.group(item.key, with: key) }
                    }
                }
            }
            if let index = keys.firstIndex(of: item.key) {
                if index > 0 {
                    Button(settings.localized(backward)) {
                        arrangement.move(item.key, beside: keys[index - 1], after: false)
                    }
                    Button(settings.localized("Move to Start")) {
                        arrangement.move(item.key, beside: keys[0], after: false)
                    }
                }
                if index < keys.count - 1 {
                    Button(settings.localized(forward)) {
                        arrangement.move(item.key, beside: keys[index + 1], after: true)
                    }
                    Button(settings.localized("Move to End")) {
                        arrangement.move(item.key, beside: keys[keys.count - 1], after: true)
                    }
                }
            }
        } label: {
            Image(systemName: "ellipsis")
                .font(.headline)
                .frame(width: 32, height: 32)
                .background(.regularMaterial, in: .circle)
                .frame(width: 44, height: 44)
        }
        .buttonStyle(.plain)
        .accessibilityLabel(arrangement.title(of: item.key))
    }
}

/// Replaces the library's toolbar while it is edited or a new folder's games are picked.
struct LibraryEditingToolbar: ToolbarContent {
    let arrangement: LibraryArrangement
    private var settings: SettingsStore { .shared }

    var body: some ToolbarContent {
        ToolbarItem(placement: .topBarLeading) {
            Button(settings.localized("Cancel")) {
                if arrangement.newFolder != nil {
                    arrangement.newFolder = nil
                } else {
                    arrangement.endEditing(keepingChanges: false)
                }
            }
        }
        if let folder = arrangement.newFolder {
            ToolbarItem(placement: .principal) {
                Label(folder.name, systemImage: folder.symbol).font(.headline)
            }
            ToolbarItem(placement: .topBarTrailing) {
                Button("\(settings.localized("Create")) (\(folder.members.count))", action: arrangement.createNewFolder)
                    .disabled(folder.members.isEmpty)
            }
        } else {
            ToolbarItemGroup(placement: .topBarTrailing) {
                Button(settings.localized("Undo"), systemImage: "arrow.uturn.backward", action: arrangement.undo)
                    .disabled(!arrangement.canUndo)
                Button(settings.localized("Redo"), systemImage: "arrow.uturn.forward", action: arrangement.redo)
                    .disabled(!arrangement.canRedo)
                Button(settings.localized("Done")) { arrangement.endEditing(keepingChanges: true) }
                    .bold()
            }
        }
    }
}

/// Over a bar the library hears nothing more of a drag. The window behind it all does.
struct LibraryDragWatcher: UIViewRepresentable {
    let arrangement: LibraryArrangement

    func makeCoordinator() -> Coordinator { Coordinator(arrangement: arrangement) }

    func makeUIView(context: Context) -> Marker {
        let view = Marker()
        view.isUserInteractionEnabled = false
        view.interaction = UIDropInteraction(delegate: context.coordinator)
        return view
    }

    func updateUIView(_ view: Marker, context: Context) {}

    final class Marker: UIView {
        var interaction: UIDropInteraction?

        override func didMoveToWindow() {
            super.didMoveToWindow()
            guard let interaction else { return }
            interaction.view?.removeInteraction(interaction)
            window?.addInteraction(interaction)
        }
    }

    final class Coordinator: NSObject, UIDropInteractionDelegate {
        let arrangement: LibraryArrangement

        init(arrangement: LibraryArrangement) { self.arrangement = arrangement }

        func dropInteraction(_ interaction: UIDropInteraction, canHandle session: any UIDropSession) -> Bool {
            arrangement.lifted != nil
        }

        func dropInteraction(_ interaction: UIDropInteraction, sessionDidEnter session: any UIDropSession) {
            arrangement.dragExited()
        }

        func dropInteraction(_ interaction: UIDropInteraction, sessionDidEnd session: any UIDropSession) {
            arrangement.dragExited()
        }
    }
}
