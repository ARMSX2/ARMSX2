// PS2Covers.swift — what stands for a game or a save: its 3D icon, its cover, or a disc
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation
import ImageIO
import simd
import UIKit

/// The pictures of PS2 Mode's lists, loaded off the main thread as they are first drawn. A game shows
/// the icon of its own save on a memory card, as the console shows a game by it, else its cover, else
/// a disc in its case.
@MainActor
final class PS2Covers {
    struct Save {
        let sys: PS2IconSys?
        let icon: PS2Icon?
        let modified: Date
        let sizeKB: Int
        let isProtected, isPS1: Bool
    }

    private struct Picture {
        let image: PS2Renderer.Image
        let aspect: Float
    }

    private static let keptPictures = 48, keptSaves = 120
    private static let retries = 15

    private let gl: PS2Renderer
    private let icons: PS2IconRenderer
    /// What was asked for; nil inside is asked and not (yet) there.
    private var pictures: [String: Picture?] = [:], saves: [String: Save?] = [:]
    private var discIcons: [String: PS2Icon?] = [:], webIcons: [String: (icon: PS2Icon, sys: PS2IconSys?)?] = [:]
    private var discModels: [PS2Disc: PS2Icon] = [:]
    private var discSearch: Task<Void, Never>?
    private var order: [String] = []
    private var shownSince: (key: String, time: CFTimeInterval) = ("", 0)
    /// Each game's save, by the serial in its folder's name.
    private var savesBySerial: [String: (card: URL, folder: String)] = [:]

    init(_ gl: PS2Renderer, _ bios: PS2Bios) {
        self.gl = gl
        for disc in [PS2Disc.audio, .dvd] { discModels[disc] = bios.resource("ICOIMAGE", disc.rawValue).flatMap { PS2Icon($0) } }
        icons = PS2IconRenderer(gl)
    }

    /// Reads the cards in the slots again: their saves stand for the games they are of.
    func cardsChanged(_ cards: [URL]) {
        saves.removeAll()
        Task {
            let found = await Task.detached(priority: .utility) {
                cards.flatMap { card in PS2MemoryCard.saveNames(card).map { (card, $0) } }
            }.value
            savesBySerial.removeAll()
            for (card, folder) in found.reversed() {
                guard let serial = Self.serial(ofFolder: folder) else { continue }
                savesBySerial[serial] = (card, folder)
            }
        }
    }

    /// "SLUS20312" of "BASLUS-20312GAME0".
    nonisolated static func serial(ofFolder folder: String) -> String? {
        guard folder.count >= 12 else { return nil }
        let serial = folder.dropFirst(2).prefix(10).filter { $0 != "-" }.uppercased()
        return serial.count == 9 && serial.suffix(5).allSatisfy(\.isNumber) ? serial : nil
    }

    func save(card: URL, folder: String) -> Save? {
        let key = "\(card.path)/\(folder)"
        if let known = saves[key] { return known }
        if saves.count >= Self.keptSaves { saves.removeAll() }
        saves[key] = .some(nil)
        Task {
            let save = await Task.detached(priority: .userInitiated) { PS2MemoryCard.save(card, folder) }.value
            if saves[key] != nil { saves[key] = .some(save) }
        }
        return nil
    }

    /// What an item's save icon says of its colours; nil without one, or until it is read.
    func sys(of art: PS2Art?) -> PS2IconSys? {
        switch art {
        case .game(let game):
            if let own = saveOf(game) { return save(card: own.card, folder: own.folder)?.sys }
            return onlineIcon(game)?.sys
        case .save(let card, let folder): return save(card: card, folder: folder)?.sys
        case .icon(let key, let load): return icon(key, load)?.sys
        default: return nil
        }
    }

    // MARK: Drawing

    /// One item of the Browser's grid.
    func draw(_ node: PS2Node, at centre: SIMD2<Float>, scale: Float, isTall: Bool, isChosen: Bool, ui: PS2Ui) {
        switch node.art {
        case .game(let game): draw(game, node.title, at: centre, scale: scale, isTall: isTall, isChosen: isChosen, ui: ui)
        case .save(let card, let folder):
            drawSave(card: card, folder: folder, at: centre, size: 80 * scale, isChosen: isChosen, ui: ui)
        case .picture(let key, let load):
            let half = SIMD2<Float>(29, 40) * scale
            if let picture = picture(key, load) { ui.picture(picture.image, centre - half, centre + half, aspect: picture.aspect) }
        case .video(let key, let load):
            // It stands on the icons' floor.
            let from = SIMD2(centre.x - 40 * scale, centre.y + 30 - 46 * scale)
            if let picture = picture(key, load) { ui.picture(picture.image, from, from + SIMD2(80, 46) * scale, aspect: picture.aspect) }
        case .icon(let key, let load):
            guard let shown = icon(key, load) else { break }
            draw(shown.icon, key: key, sys: shown.sys, at: centre, size: 80 * scale, isChosen: isChosen, ui: ui)
        case .disc(let kind): disc(kind, at: centre, size: 70 * scale / PS2IconRenderer.cellHeight, isChosen: isChosen, alpha: ui.pageAlpha, ui: ui)
        // The scene draws these, in their room.
        case .card: break
        // A game the library no longer has.
        case nil:
            let half = SIMD2<Float>(23, 22) * scale
            disc(node.title, centre - half, centre + half, isChosen, ui)
        }
    }

    private func draw(_ game: ISOEntry, _ title: String, at centre: SIMD2<Float>, scale: Float, isTall: Bool, isChosen: Bool, ui: PS2Ui) {
        let half = (isTall || scale > 1 ? SIMD2<Float>(35, 44) : [29, 28]) * scale
        if PS2Choices.browserArt == .icons, let save = saveOf(game) {
            return drawSave(card: save.card, folder: save.folder, at: centre, size: 80 * scale, isChosen: isChosen, ui: ui)
        }
        if PS2Choices.browserArt == .icons, let icon = discIcon(game) {
            return draw(icon, key: game.id, sys: nil, at: centre, size: 80 * scale, isChosen: isChosen, ui: ui)
        }
        if PS2Choices.browserArt == .icons, let shown = onlineIcon(game) {
            return draw(shown.icon, key: shown.key, sys: shown.sys, at: centre, size: 80 * scale, isChosen: isChosen, ui: ui)
        }
        if let cover = cover(game) {
            // The chosen one comes a little forward, as a chosen icon turns.
            let lift = isChosen ? 1 + 0.08 * min(sinceChosen(game.id) / 0.18, 1) : 1
            return ui.picture(cover.image, centre - half * lift, centre + half * lift, aspect: cover.aspect, alpha: ui.pageAlpha * (isChosen ? 1 : 0.75))
        }
        disc(title, centre - half * SIMD2(0.8, 0.8), centre + half * SIMD2(0.8, 0.8), isChosen, ui)
    }

    /// What a page is about, large at its left.
    func drawLarge(_ art: PS2Art?, title: String, from: SIMD2<Float>, to: SIMD2<Float>, ui: PS2Ui) {
        switch art {
        case .game(let game):
            if PS2Choices.browserArt == .icons, let save = saveOf(game) {
                drawSave(card: save.card, folder: save.folder, at: (from + to) / 2, size: to.y - from.y, isChosen: true, ui: ui)
            } else if PS2Choices.browserArt == .icons, let icon = discIcon(game) {
                draw(icon, key: game.id, sys: nil, at: (from + to) / 2, size: to.y - from.y, isChosen: true, ui: ui)
            } else if PS2Choices.browserArt == .icons, let shown = onlineIcon(game) {
                draw(shown.icon, key: shown.key, sys: shown.sys, at: (from + to) / 2, size: to.y - from.y, isChosen: true, ui: ui)
            } else if let cover = cover(game) {
                ui.picture(cover.image, from, to, aspect: cover.aspect)
            } else {
                disc(title, from + [50, 40], to - [50, 40], true, ui)
            }
        case .picture(let key, let load):
            if let picture = picture(key, load) { ui.picture(picture.image, from - [10, 0], to + [20, 0], aspect: picture.aspect) }
        case .save(let card, let folder):
            drawSave(card: card, folder: folder, at: (from + to) / 2, size: to.y - from.y, isChosen: true, ui: ui)
        case .icon(let key, let load):
            guard let shown = icon(key, load) else { break }
            draw(shown.icon, key: key, sys: shown.sys, at: (from + to) / 2, size: to.y - from.y, isChosen: true, ui: ui)
        case .card, .disc, .video, nil: break
        }
    }

    /// The BIOS's own model of a disc, lying as the cards do.
    func disc(_ kind: PS2Disc, at centre: SIMD2<Float>, size: Float, isChosen: Bool, alpha: Float, ui: PS2Ui) {
        guard let icon = discModels[kind] else { return }
        icons.draw(icon, key: kind.rawValue, sys: nil, at: centre, size: size, time: ui.frame / PS2Scene.fields, turns: isChosen, alpha: alpha, lies: true)
    }

    /// A picture in a page of text; false while it loads.
    func drawPicture(_ art: PS2Art?, from: SIMD2<Float>, to: SIMD2<Float>, ui: PS2Ui) {
        guard case .picture(let key, let load)? = art, let picture = picture(key, load) else { return }
        ui.picture(picture.image, from, to, aspect: picture.aspect)
    }

    func drawSave(card: URL, folder: String, at centre: SIMD2<Float>, size: Float, isChosen: Bool, ui: PS2Ui) {
        guard let save = save(card: card, folder: folder), let icon = save.icon else { return }
        draw(icon, key: "\(card.path)/\(folder)", sys: save.sys, at: centre, size: size, isChosen: isChosen, ui: ui)
    }

    private func draw(_ icon: PS2Icon, key: String, sys: PS2IconSys?, at centre: SIMD2<Float>, size: Float, isChosen: Bool, ui: PS2Ui) {
        guard ui.pageAlpha > 0.02 else { return }
        icons.draw(icon, key: key, sys: sys, at: centre, size: size, time: isChosen ? sinceChosen(key) : 0,
                   turns: isChosen && PS2Choices.iconsSpin, alpha: ui.pageAlpha)
    }

    private func sinceChosen(_ key: String) -> Float {
        let now = CACurrentMediaTime()
        if shownSince.key != key { shownSince = (key, now) }
        return Float(now - shownSince.time)
    }

    /// A disc in its case, with the first letters of the game's name.
    private func disc(_ title: String, _ from: SIMD2<Float>, _ to: SIMD2<Float>, _ isChosen: Bool, _ ui: PS2Ui) {
        let centre = (from + to) / 2, size = to - from, radius = min(size.x, size.y) * 0.36
        ui.box(from, to, isChosen ? [0x1E, 0x2A, 0x5A] : [0x14, 0x1C, 0x3C], ui.pageAlpha)
        func circle(_ r: Float, _ ink: SIMD3<Float>) {
            ui.shape((0..<24).map { centre + SIMD2(cos(Float($0) * .pi / 12), sin(Float($0) * .pi / 12)) * r }, ink)
        }
        circle(radius, [0xB8, 0xC0, 0xD0])
        circle(radius * 0.23, [0x14, 0x1C, 0x3C])
        let initials = title.split(separator: " ").prefix(2).compactMap(\.first).map { String($0).uppercased() }.joined()
        ui.text(initials, centre.x, from.y - 2, SIMD3(repeating: 255), 0.45 * size.x / 47, .centre, room: size.x - 4)
    }

    // MARK: Loading

    private func saveOf(_ game: ISOEntry) -> (card: URL, folder: String)? {
        game.metadata[.serial].flatMap { savesBySerial[$0.uppercased().filter { $0.isLetter || $0.isNumber }] }
    }

    /// The save icon on the game's own disc; nil while it is looked for, one disc at a time.
    private func discIcon(_ game: ISOEntry) -> PS2Icon? {
        if let known = discIcons[game.id] { return known }
        guard let url = game.fileURL, AppState.shared.currentScreen != .playing else { return nil }
        discIcons[game.id] = .some(nil)
        let before = discSearch, serial = game.metadata[.serial]
        discSearch = Task {
            await before?.value
            // Not while a game plays; looked for again when it is next shown.
            guard AppState.shared.currentScreen != .playing else { return discIcons[game.id] = nil }
            let icon = await Task.detached(priority: .utility) { PS2DiscIcons.cached(url, serial: serial) }.value
            if let icon { discIcons[game.id] = icon }
        }
        return nil
    }

    /// The game's icon from Online Icons, if the player got it; by a key of its own, as the disc's may follow.
    private func onlineIcon(_ game: ISOEntry) -> (key: String, icon: PS2Icon, sys: PS2IconSys?)? {
        guard let hash = game.metadata[.serial].flatMap({ PS2OnlineIcons.shared.installedHash(for: $0) }) else { return nil }
        let key = "installed:\(hash)"
        return icon(key) { PS2OnlineIcons.read(hash) }.map { (key, $0.icon, $0.sys) }
    }

    private func cover(_ game: ISOEntry) -> Picture? {
        if PS2Choices.browserArt == .covers3D, let cover = cover3D(game) { return cover }
        guard let url = game.coverURL else {
            // Not in the library's folder: shown from the cover source, as the 3D ones are.
            let store = CoverStore.shared, key = "flat:\(game.id):\(store.coverURLTemplate)"
            if let known = pictures[key] { return known }
            let web = store.buildCoverCandidateURLs(forGameName: game.name, metadata: game.metadata)
            return picture(key) { try await Self.first(of: web) }
        }
        return picture("cover:\(url.path):\(game.coverSignature ?? "")") { PS2Art.thumbnail(CGImageSourceCreateWithURL(url as CFURL, nil)) }
    }

    /// The cover as a case: the player's own picture, its name ending in _3d, else the cover source's.
    private func cover3D(_ game: ISOEntry) -> Picture? {
        let store = CoverStore.shared, key = "3d:\(game.id):\(store.coverURLTemplate)"
        if let known = pictures[key] { return known }
        let names = [game.metadata[.serial], game.metadata[.title], game.displayName, game.metadata[.fileTitle]].compactMap(\.self)
        let own = names.flatMap { name in
            CoverStore.imageExtensions.map { store.primaryCoverDirectory.appendingPathComponent("\(name)_3d").appendingPathExtension($0) }
        }
        let web = store.buildCoverCandidateURLs(forGameName: game.name, metadata: game.metadata, template: Self.template3D(store.coverURLTemplate))
        return picture(key) {
            for file in own {
                if let image = PS2Art.thumbnail(CGImageSourceCreateWithURL(file as CFURL, nil)) { return image }
            }
            return try await Self.first(of: web)
        }
    }

    private nonisolated static func first(of web: [URL]) async throws -> UIImage {
        for url in web {
            if let image = try await PS2Art.find(url) { return image }
        }
        throw NoPicture()
    }

    /// The covers' address for what the player typed: a repository laid out like the default one as
    /// owner/repo or owner/repo@branch, or an address with the serial's place in it; nil for neither.
    static func template(_ typed: String) -> String? {
        let typed = typed.trimmingCharacters(in: .whitespacesAndNewlines)
        if typed.isEmpty { return CoverStore.defaultCoverURLTemplate }
        if let match = typed.wholeMatch(of: /([A-Za-z0-9_.-]+\/[A-Za-z0-9_.-]+)(?:@([A-Za-z0-9_.\/-]+))?/) {
            return "https://raw.githubusercontent.com/\(match.1)/\(match.2 ?? "main")/covers/default/${serial}.jpg"
        }
        guard typed.hasPrefix("https://") || typed.hasPrefix("http://") else { return nil }
        let template = typed.replacingOccurrences(of: "${serial}", with: "{serial}").replacingOccurrences(of: "{serial}", with: "${serial}")
        return ["${serial}", "${title}", "${filetitle}"].contains { template.contains($0) } ? template : nil
    }

    /// The same source's 3D cases; the default one's if it keeps none.
    static func template3D(_ template: String) -> String {
        let flat = "/covers/default/"
        guard template.contains(flat) else { return template3D(CoverStore.defaultCoverURLTemplate) }
        return template.replacingOccurrences(of: flat, with: "/covers/3d/").replacingOccurrences(of: ".jpg", with: ".png")
    }

    private func icon(_ key: String, _ load: @escaping @Sendable () async -> (icon: PS2Icon, sys: PS2IconSys?)?) -> (icon: PS2Icon, sys: PS2IconSys?)? {
        if let known = webIcons[key] { return known }
        if webIcons.count >= Self.keptSaves { webIcons.removeAll() }
        webIcons[key] = .some(nil)
        Task {
            let icon = await Task.detached(priority: .userInitiated, operation: load).value
            if webIcons[key] != nil { webIcons[key] = .some(icon) }
            guard icon == nil else { return }
            // Looked for again after a while: the network may be back.
            try? await Task.sleep(for: .seconds(Self.retries))
            if case .some(.none) = webIcons[key] { webIcons[key] = nil }
        }
        return nil
    }

    /// There is none, so it isn't looked for again.
    private struct NoPicture: Error {}

    private func picture(_ key: String, _ load: @escaping @Sendable () async throws -> UIImage?) -> Picture? {
        if let known = pictures[key] { return known }
        if order.count >= Self.keptPictures { pictures[order.removeFirst()] = nil }
        order.append(key)
        pictures[key] = .some(nil)
        Task {
            let loading = await Task.detached(priority: .userInitiated) { try await load()?.cgImage.flatMap { PS2Texture($0) } }.result
            if case .failure(is NoPicture) = loading { return }
            guard let made = try? loading.get(), let image = gl.image(made, mipmapped: true) else {
                try? await Task.sleep(for: .seconds(Self.retries))
                if case .some(.none) = pictures[key] {
                    pictures[key] = nil
                    order.removeAll { $0 == key }
                }
                return
            }
            guard pictures[key] != nil else { return }
            pictures[key] = Picture(image: image, aspect: Float(made.width) / Float(made.height))
        }
        return nil
    }
}

extension PS2Texture {
    /// A picture's pixels, no more than 512 across.
    init?(_ source: CGImage) {
        let shrink = min(1, 512 / CGFloat(max(source.width, source.height)))
        let width = max(Int(CGFloat(source.width) * shrink), 1), height = max(Int(CGFloat(source.height) * shrink), 1)
        var rgba = [UInt8](repeating: 0, count: width * height * 4)
        let isDrawn = rgba.withUnsafeMutableBytes { bytes -> Bool in
            guard let context = CGContext(data: bytes.baseAddress, width: width, height: height, bitsPerComponent: 8, bytesPerRow: width * 4,
                                          space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)
            else { return false }
            context.draw(source, in: CGRect(x: 0, y: 0, width: width, height: height))
            return true
        }
        guard isDrawn else { return nil }
        self.init(width: width, height: height, rgba: rgba)
    }
}
#endif
