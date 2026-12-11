// TextureCovers.swift — covers and creator pictures for packs of games the player may not own
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

// Caches, not Documents/armsx2_covers: the library scans that folder, and these games aren't the player's.
@MainActor
final class TextureCoverCache {
    static let shared = TextureCoverCache()
    private var loads: [String: Task<URL?, Never>] = [:]
    private let folder = URL.cachesDirectory.appendingPathComponent("texture-covers", isDirectory: true)

    func cover(serial: String, title: String) async -> URL? {
        let file = folder.appendingPathComponent("\(serial).jpg")
        if FileManager.default.fileExists(atPath: file.path) { return file }
        if let load = loads[serial] { return await load.value }
        guard CoverThumbnailCache.shared.acceptsImages,
              let remote = CoverStore.shared.buildCoverCandidateURLs(
                forGameName: title, metadata: [.serial: serial, .title: title]).first else { return nil }
        let folder = folder
        // Kept after a miss, so a game without a cover is asked for once per launch.
        let load = Task.detached(priority: .utility) { () -> URL? in
            guard let result = try? await URLSession.shared.download(from: remote),
                  (result.1 as? HTTPURLResponse)?.statusCode == 200 else { return nil }
            try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            try? FileManager.default.moveItem(at: result.0, to: file)
            return FileManager.default.fileExists(atPath: file.path) ? file : nil
        }
        loads[serial] = load
        return await load.value
    }
}

/// A pack's game cover; while a game runs, or with no cover, its title and serial.
struct TexturePackCover: View {
    let title: String
    let serial: String
    let width: CGFloat
    let height: CGFloat
    var cornerRadius: CGFloat = 10
    @State private var file: URL?
    @State private var signature: String?

    var body: some View {
        Group {
            if let file, CoverThumbnailCache.shared.acceptsImages {
                CoverThumbnailView(gameName: title, coverURL: file, coverSignature: signature,
                                   width: width, height: height, cornerRadius: cornerRadius)
            } else {
                placeholder
            }
        }
        .task(id: serial) {
            file = nil
            file = await TextureCoverCache.shared.cover(serial: serial, title: title)
            signature = CoverThumbnailCache.signature(for: file)
        }
    }

    private var placeholder: some View {
        VStack(spacing: 4) {
            Text(verbatim: title)
                .font(.caption.weight(.bold))
                .lineLimit(4)
            Text(verbatim: serial)
                .font(.caption2)
                .opacity(0.68)
                .lineLimit(1)
        }
        .multilineTextAlignment(.center)
        .minimumScaleFactor(0.5)
        .padding(6)
        .frame(width: width, height: height)
        .background(
            LinearGradient(colors: [Color(.tertiarySystemFill), Color(.secondarySystemGroupedBackground)],
                           startPoint: .top, endPoint: .bottom),
            in: RoundedRectangle(cornerRadius: cornerRadius, style: .continuous))
    }
}

extension Color {
    static func creator(_ name: String) -> Color {
        let colour = TextureCatalog.nameColour(name.isEmpty ? "?" : name)
        return Color(red: colour.red, green: colour.green, blue: colour.blue)
    }
}

/// A creator's picture over their initials, so a picture that fails to load leaves the initials.
struct CreatorAvatar: View {
    let name: String
    let avatar: URL?
    let size: CGFloat
    var letters = 1

    var body: some View {
        ZStack {
            Color.creator(name)
            Text(verbatim: String(TextureCatalog.initials(name.isEmpty ? "?" : name).prefix(letters)))
                .font(.system(size: size * (letters == 1 ? 0.5 : 0.36), weight: .bold))
                .foregroundStyle(.white)
            if let avatar {
                AsyncImage(url: avatar) { $0.resizable().scaledToFill() } placeholder: { Color.clear }
            }
        }
        .frame(width: size, height: size)
        .clipShape(Circle())
        .accessibilityHidden(true)
    }
}
