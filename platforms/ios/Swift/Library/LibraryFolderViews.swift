// LibraryFolderViews.swift — A folder's tile, its bar while open, and the panel that styles it
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import PhotosUI
import ImageIO

extension LibraryLayout.Folder {
    /// The tile's background: strong at the top left, fading out to the bottom right.
    func fill(accent: Color) -> LinearGradient {
        let color = color?.color ?? accent
        return LinearGradient(
            colors: [color.opacity(1 - transparency), color.opacity((1 - transparency) * 0.3)],
            startPoint: .topLeading,
            endPoint: .bottomTrailing
        )
    }
}

struct LibraryFolderTile: View {
    let folder: LibraryLayout.Folder
    let games: [ISOEntry]
    let style: GameLibraryCardStyle
    var row = false
    var metrics: GameLibraryCoverFlowMetrics?
    var focused = false

    @Environment(\.uiAccentColour) private var accentColour
    @Environment(\.uiCardTitleColour) private var titleColour
    @Environment(\.uiCardSubtitleColour) private var subtitleColour

    private var coverSize: CGSize {
        if let metrics { return CGSize(width: metrics.coverWidth, height: metrics.coverHeight) }
        let base = row ? CGSize(width: 58, height: 87) : CGSize(width: 126, height: 189)
        return CGSize(
            width: base.width * style.resolvedGameCardScale * style.resolvedGameCardWidthScale,
            height: base.height * style.resolvedGameCardScale * style.resolvedGameCardHeightScale
        )
    }

    var body: some View {
        if row {
            HStack(spacing: 12 * style.resolvedGameCardTextSpacingScale) {
                cover
                labels(alignment: .leading)
                Spacer()
                Image(systemName: "chevron.forward")
                    .font(.caption)
                    .foregroundStyle(subtitleColour)
                    .accessibilityHidden(true)
            }
        } else {
            VStack(spacing: metrics?.cardSpacing ?? 10 * style.resolvedGameCardTextSpacingScale) {
                cover
                labels(alignment: .center)
            }
            .padding(.horizontal, metrics?.cardHorizontalPadding ?? 12 * style.resolvedGameCardContentPaddingScale)
            .padding(.vertical, metrics?.cardVerticalPadding ?? 12 * style.resolvedGameCardVerticalPaddingScale)
        }
    }

    private var cover: some View {
        ZStack {
            if let photo = folder.photo {
                thumbnail(LibraryFolderPhotos.url(photo), signature: photo.uuidString, size: coverSize)
            } else if let game = games.first(where: { $0.libraryKey == folder.coverGame }) {
                thumbnail(game.coverURL, signature: game.coverSignature, size: coverSize)
            } else if games.isEmpty {
                Image(systemName: folder.symbol)
                    .font(.system(size: coverSize.width * 0.5))
                    .foregroundStyle(folder.color?.color ?? accentColour)
            } else {
                let fan = games.prefix(3)
                let scale: CGFloat = fan.count > 1 ? 0.76 : 1
                let size = CGSize(width: coverSize.width * scale, height: coverSize.height * scale)
                ForEach(Array(fan.enumerated().reversed()), id: \.element.id) { index, game in
                    let side: CGFloat = fan.count == 2 ? [0.5, -0.5][index] : [0, -1, 1][index]
                    thumbnail(game.coverURL, signature: game.coverSignature, size: size)
                        .shadow(color: .black.opacity(0.4), radius: 4, y: 3)
                        .rotationEffect(.degrees(side * 9))
                        .offset(x: side * coverSize.width * 0.17, y: abs(side) * 4)
                }
            }
        }
        .frame(width: coverSize.width, height: coverSize.height)
        .opacity(style.resolvedGameCoverOpacity)
        .accessibilityHidden(true)
    }

    private func thumbnail(_ url: URL?, signature: String?, size: CGSize) -> some View {
        CoverThumbnailView(
            gameName: folder.name,
            coverURL: url,
            coverSignature: signature,
            width: size.width,
            height: size.height,
            cornerRadius: style.resolvedGameCoverCornerRadius
        )
    }

    @ViewBuilder
    private func labels(alignment: HorizontalAlignment) -> some View {
        VStack(alignment: alignment, spacing: 4 * style.resolvedGameCardTextSpacingScale) {
            if !style.hideGameName {
                Label(folder.name, systemImage: folder.symbol)
                    .font(.system(size: (row ? 17 : 15) * style.resolvedGameNameTextScale, weight: .semibold))
                    .foregroundStyle(focused ? accentColour : titleColour)
                    .lineLimit(style.gameNameLineLimit)
                    .multilineTextAlignment(row ? .leading : .center)
            }
            if !style.hideGameInfo {
                // The marks keep the number on the right side in Arabic and Kurdish.
                Text(verbatim: "\u{2068}\(SettingsStore.shared.localized("Games")): \(games.count)\u{2069}")
                    .font(.system(size: (row ? 13 : 11) * style.resolvedGameInfoTextScale))
                    .foregroundStyle(subtitleColour)
                    .lineLimit(1)
            }
        }
    }
}

extension GeometryProxy {
    /// Where this view is in the scroll view, for scrolling back to it.
    var scrollAnchor: UnitPoint {
        guard let viewport = bounds(of: .scrollView) else { return .center }
        let x = viewport.width - size.width, y = viewport.height - size.height
        return UnitPoint(x: x > 0 ? -viewport.minX / x : 0.5, y: y > 0 ? -viewport.minY / y : 0.5)
    }
}

struct LibraryFolderButton: View {
    let folder: LibraryLayout.Folder
    let games: [ISOEntry]
    let controller: GameLibraryControllerCoordinator
    let style: GameLibraryCardStyle
    let focused: Bool
    var row = false
    var height: CGFloat?
    var metrics: GameLibraryCoverFlowMetrics?

    @Environment(\.uiAccentColour) private var accentColour
    @State private var place = Place()

    /// Written on every scroll step, so it must not redraw anything.
    private final class Place { var anchor = UnitPoint.center }

    var body: some View {
        let radius = row ? 16 : metrics?.cornerRadius ?? style.resolvedGameCardCornerRadius
        Button {
            controller.openFolder(folder.id, at: place.anchor)
        } label: {
            let tile = LibraryFolderTile(folder: folder, games: games, style: style, row: row, metrics: metrics, focused: focused)
            let fill = folder.fill(accent: accentColour)
            if row {
                tile.contentShape(.rect)
            } else {
                tile
                    .frame(maxWidth: .infinity, minHeight: height, alignment: .top)
                    .background(fill, in: .rect(cornerRadius: radius))
                    .glassSurface(clear: true, cornerRadius: radius)
            }
        }
        .buttonStyle(.plain)
        .gameCardTintMenuBackgroundListRow(
            row,
            contentPaddingScale: style.resolvedGameCardContentPaddingScale,
            verticalPaddingScale: style.resolvedGameCardVerticalPaddingScale
        )
        .background {
            if row { RoundedRectangle(cornerRadius: radius).fill(folder.fill(accent: accentColour)) }
        }
        .modifier(GameLibraryControllerFocusModifier(isFocused: focused, cornerRadius: radius))
        .contextMenu {
            Button(controller.settings.localized("Customize Folder"), systemImage: "paintpalette") {
                controller.library.arrangement.styledFolder = folder
            }
            Button(controller.settings.localized("Edit Library"), systemImage: "rectangle.3.group") {
                controller.library.arrangement.beginEditing()
            }
        }
        .onGeometryChange(for: UnitPoint.self, of: \.scrollAnchor) { [place] in
            place.anchor = $0
        }
        .accessibilityLabel(folder.name)
        .accessibilityValue("\(controller.settings.localized("Games")): \(games.count)")
    }
}

/// Shown under an open folder: the way back, the folder's style, and where a game is dropped to take it out.
struct LibraryFolderBar: View {
    let folder: LibraryLayout.Folder
    let controller: GameLibraryControllerCoordinator
    /// Beside the tab bar only the arrow and the folder's name fit.
    let isShort: Bool

    @Environment(\.uiAccentColour) private var accentColour
    @State private var takesGame = false

    var body: some View {
        let arrangement = controller.library.arrangement
        HStack(spacing: isShort ? 0 : 12) {
            Button {
                controller.closeFolder()
            } label: {
                HStack {
                    Image(systemName: "chevron.backward")
                    if !isShort { Text(controller.settings.localized("Games")) }
                }
                .frame(minWidth: 44, minHeight: 44)
                .contentShape(.rect)
            }
            .accessibilityLabel(controller.settings.localized("Games"))
            Button {
                arrangement.styledFolder = folder
            } label: {
                // The width is rounded down for some names, which cut "Racing" to "Raci...".
                Label(folder.name, systemImage: folder.symbol)
                    .lineLimit(1)
                    .minimumScaleFactor(0.9)
                    .frame(minHeight: 44)
            }
            .accessibilityHint(controller.settings.localized("Customize Folder"))
        }
        .buttonStyle(.plain)
        .font(.subheadline.bold())
        .padding(.leading, isShort ? 4 : 18)
        .padding(.trailing, 18)
        .background(accentColour.opacity(takesGame ? 0.5 : 0.2), in: .capsule)
        .glassSurface(interactive: true, clear: true, cornerRadius: 22)
        .onDrop(of: [.data], delegate: LibraryDrop(arrangement: arrangement) { _ in
            takesGame = true
        } exited: {
            takesGame = false
        } dropped: {
            takesGame = false
            return controller.dropLibraryItem(outOfFolder: true)
        })
        .padding(.leading, 16)
        .padding(.trailing, isShort ? 4 : 16)
        .padding(.bottom, isShort ? -5 : 8)
    }
}

/// The strip along the leading edge where a swipe closes the folder.
struct LibraryFolderSwipeBack: View {
    let controller: GameLibraryControllerCoordinator

    @Environment(\.layoutDirection) private var layoutDirection

    var body: some View {
        Color.clear
            .frame(width: 24)
            .contentShape(.rect)
            .gesture(DragGesture(minimumDistance: 10, coordinateSpace: .global).onEnded { value in
                let across = layoutDirection == .rightToLeft ? -value.translation.width : value.translation.width
                if across > 60, across > abs(value.translation.height) { controller.closeFolder() }
            })
            .ignoresSafeArea()
            .accessibilityHidden(true)
    }
}

struct LibraryFolderStylePanel: View {
    let arrangement: LibraryArrangement
    let style: GameLibraryCardStyle
    @State var folder: LibraryLayout.Folder

    @Environment(\.uiAccentColour) private var accentColour
    @State private var settings = SettingsStore.shared
    @State private var pickedPhoto: PhotosPickerItem?
    @State private var photoFailed = false

    private static let symbols = [
        "folder.fill", "gamecontroller.fill", "star.fill", "heart.fill", "bolt.fill",
        "flame.fill", "trophy.fill", "flag.checkered", "car.fill", "moon.stars.fill",
    ]

    private var isNew: Bool { folder.members.isEmpty }
    private var games: [ISOEntry] { folder.members.compactMap { arrangement.games[$0] } }

    private struct Swatch: Hashable {
        let title: String
        let color: SavedPaletteColor?
    }

    /// The app's own colour, then the colours of the themes that look different, ordered like a rainbow.
    private var colors: [Swatch] {
        let gallery = ThemeGalleryStore.shared
        var seen: [[CGFloat]] = []
        let themes = gallery.orderedSelections.compactMap { selection -> Swatch? in
            let color: Color?
            switch selection {
            case .saved(let id):
                let snapshot = gallery.themes.first { $0.id == id }?.snapshot
                color = snapshot?.controllerNavigationCustomAccentColor?.color
                    ?? snapshot?.controllerNavigationAccentPalette.semanticAccentColor
            case .preset(let preset):
                color = preset.configuration?.accentPalette.semanticAccentColor
            }
            guard let color = color.flatMap(SavedPaletteColor.init(color:)),
                  let parts = UIColor(color.color).cgColor.components,
                  !seen.contains(where: { zip($0, parts).allSatisfy { abs($0 - $1) < 0.1 } }) else { return nil }
            seen.append(parts)
            return Swatch(title: gallery.title(for: selection), color: color)
        }
        return [Swatch(title: settings.localized("Automatic"), color: nil)] + themes.sorted { hue($0) < hue($1) }
    }

    private func hue(_ swatch: Swatch) -> CGFloat {
        var hue: CGFloat = 0, saturation: CGFloat = 0, brightness: CGFloat = 0
        UIColor(swatch.color?.color ?? .clear).getHue(&hue, saturation: &saturation, brightness: &brightness, alpha: nil)
        return saturation < 0.1 ? 1 + brightness : hue
    }

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    LibraryFolderTile(folder: folder, games: games, style: style)
                        .background(folder.fill(accent: accentColour), in: .rect(cornerRadius: style.resolvedGameCardCornerRadius))
                        .frame(maxWidth: .infinity)
                        .listRowBackground(Color.clear)
                }
                Section {
                    TextField(settings.localized("Folder Name"), text: $folder.name)
                        .submitLabel(.done)
                    swatches(Self.symbols, isSelected: { $0 == folder.symbol }) { symbol in
                        folder.symbol = symbol
                    } label: { symbol in
                        Image(systemName: symbol).font(.title3)
                    }
                }
                Section(settings.localized("Colour")) {
                    swatches(colors, isSelected: { $0.color == folder.color }) { swatch in
                        folder.color = swatch.color
                    } label: { swatch in
                        Circle().fill(swatch.color?.color ?? accentColour).padding(7)
                            .overlay {
                                if swatch.color == nil { Image(systemName: "wand.and.stars").font(.caption).foregroundStyle(.white) }
                            }
                            .accessibilityLabel(swatch.title)
                    }
                    ColorPicker(settings.localized("Custom Colour"), selection: Binding {
                        folder.color?.color ?? accentColour
                    } set: {
                        folder.color = SavedPaletteColor(color: $0)
                    }, supportsOpacity: false)
                    LabeledContent(
                        settings.localized("Transparency"),
                        value: folder.transparency.formatted(.percent.precision(.fractionLength(0)))
                    )
                    Slider(value: $folder.transparency, in: 0...1) { Text(settings.localized("Transparency")) }
                }
                Section {
                    let photosTitle = settings.localized("Choose from Photos")
                    PhotosPicker(selection: $pickedPhoto, matching: .images) {
                        Label(photosTitle, systemImage: "photo.on.rectangle")
                    }
                    if photoFailed {
                        Text(settings.localized("This picture could not be used. Choose another one."))
                            .foregroundStyle(.red)
                    }
                    Picker(settings.localized("Cover"), selection: Binding {
                        folder.photo == nil ? folder.coverGame ?? "" : "photo"
                    } set: {
                        folder.photo = nil
                        folder.coverGame = $0.isEmpty ? nil : $0
                    }) {
                        Text(settings.localized("Automatic")).tag("")
                        if folder.photo != nil { Text(settings.localized("Photo")).tag("photo") }
                        ForEach(games) { Text($0.displayName).tag($0.libraryKey) }
                    }
                }
                if !isNew {
                    Section {
                        Button(settings.localized("Remove Folder"), role: .destructive) {
                            arrangement.styledFolder = nil
                            arrangement.dissolve(folder.id)
                        }
                    } footer: {
                        Text(settings.localized("The games stay in the library."))
                    }
                }
            }
            .scrollContentBackground(.hidden)
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button(settings.localized("Cancel")) { arrangement.styledFolder = nil }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button(settings.localized(isNew ? "Next" : "Save"), action: save)
                }
            }
        }
        .glassSurface(clear: false, cornerRadius: 26)
        .task(id: pickedPhoto) { await usePickedPhoto() }
    }

    private func swatches<Value: Hashable>(
        _ values: [Value],
        isSelected: @escaping (Value) -> Bool,
        select: @escaping (Value) -> Void,
        @ViewBuilder label: @escaping (Value) -> some View
    ) -> some View {
        LazyVGrid(columns: [GridItem(.adaptive(minimum: 44))]) {
            ForEach(values, id: \.self) { value in
                Button {
                    select(value)
                } label: {
                    label(value)
                        .frame(width: 44, height: 44)
                        .overlay {
                            if isSelected(value) { Circle().strokeBorder(.primary, lineWidth: 2) }
                        }
                        .contentShape(.circle)
                }
                .buttonStyle(.plain)
                .accessibilityAddTraits(isSelected(value) ? .isSelected : [])
            }
        }
    }

    private func usePickedPhoto() async {
        guard let pickedPhoto else { return }
        photoFailed = false
        let options: [CFString: Any] = [
            kCGImageSourceCreateThumbnailFromImageAlways: true,
            kCGImageSourceCreateThumbnailWithTransform: true,
            kCGImageSourceThumbnailMaxPixelSize: 900,
        ]
        guard let data = try? await pickedPhoto.loadTransferable(type: Data.self),
              let source = CGImageSourceCreateWithData(data as CFData, nil),
              let image = CGImageSourceCreateThumbnailAtIndex(source, 0, options as CFDictionary),
              let jpeg = UIImage(cgImage: image).jpegData(compressionQuality: 0.86),
              let photo = try? LibraryFolderPhotos.save(jpeg) else {
            photoFailed = !Task.isCancelled
            return
        }
        folder.photo = photo
        folder.coverGame = nil
    }

    private func save() {
        folder.name = folder.name.trimmingCharacters(in: .whitespacesAndNewlines)
        if folder.name.isEmpty { folder.name = settings.localized("New Folder") }
        if isNew {
            arrangement.open(nil)
            arrangement.newFolder = folder
        } else {
            arrangement.saveStyle(of: folder)
        }
        arrangement.styledFolder = nil
    }
}
