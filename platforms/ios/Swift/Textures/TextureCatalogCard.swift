// TextureCatalogCard.swift — the Download Texture Packs card on the Texture Packs page
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct TextureCatalogCard: View {
    // Packs are submitted over Discord; there is no public repository for them.
    static let discord = URL(string: "https://discord.gg/2Tynvwhc4A")!

    let model: TextureCatalogModel
    let prefix: String
    let open: () -> Void
    @Environment(\.openURL) private var openURL
    @State private var settings = SettingsStore.shared

    static func targets(prefix: String, model: TextureCatalogModel) -> [String] {
        (model.packs == nil ? (model.failed ? ["\(prefix).retry"] : []) : ["\(prefix).covers"]) + ["\(prefix).download", "\(prefix).discord"]
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            Text(settings.localized("Community packs. Installs to the pack's own game; no need to launch it first."))
                .font(.footnote)
                .foregroundStyle(.secondary)
            if let packs = model.packs {
                strip(packs)
                Text(counts(packs.count, model.creatorCount))
                    .font(.caption)
                    .foregroundStyle(.secondary)
            } else if model.failed {
                Text(settings.localized("Could not reach the texture catalogue. Check your connection and try again."))
                    .font(.footnote)
                    .foregroundStyle(.red)
                Button(settings.localized("Try Again"), systemImage: "arrow.clockwise", action: retry)
                    .controllerAccessibilityActionTarget(
                        id: "\(prefix).retry", label: settings.localized("Try Again"), action: retry
                    )
            } else {
                HStack(spacing: 8) {
                    ProgressView()
                    Text(settings.localized("Loading catalogue…"))
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                }
            }
        }

        // Dimmed rather than disabled, so a controller's focus has somewhere to stay while it loads.
        Button(action: open) {
            Label(settings.localized("Browse Texture Packs"), systemImage: "square.grid.2x2")
        }
        .opacity(model.packs == nil ? 0.5 : 1)
        .controllerAccessibilityActionTarget(id: "\(prefix).download", label: settings.localized("Browse Texture Packs"),
                                             action: open)

        Link(destination: Self.discord) {
            Text(settings.localized("Contact us on our Discord to submit a pack ↗"))
                .font(.footnote)
        }
        .controllerAccessibilityActionTarget(
            id: "\(prefix).discord", label: settings.localized("Contact us on our Discord to submit a pack ↗")
        ) {
            openURL(Self.discord)
        }

        if model.stale {
            Text(settings.localized("Showing a saved copy of the catalogue. Could not refresh."))
                .font(.footnote)
                .foregroundStyle(.secondary)
        }
    }

    private func retry() {
        Task { await model.load() }
    }

    private func counts(_ packs: Int, _ creators: Int) -> String {
        String(format: settings.localized("%@ packs · %@ creators"), packs.formatted(), creators.formatted())
    }

    private func strip(_ packs: [TextureCatalogPack]) -> some View {
        let day = Int((Date().timeIntervalSince1970 + Double(TimeZone.current.secondsFromGMT())) / 86400)
        let context = model.context
        let order = TextureCatalog.stripOrder(packs.filter { !model.hidden.contains($0.id) }, day: day) { pack in
            model.isPerGame ? pack.serials.contains { $0 == context } : model.isMine(pack)
        }
        return Button(action: open) {
            GeometryReader { geometry in
                HStack(spacing: 8) {
                    ForEach(order.prefix(min(14, max(1, Int((geometry.size.width + 8) / 66))))) { pack in
                        TexturePackCover(title: pack.gameTitle.isEmpty ? pack.name : pack.gameTitle,
                                         serial: model.installSerial(for: pack), width: 58, height: 81)
                    }
                }
            }
            .frame(height: 81)
        }
        .buttonStyle(.plain)
        .accessibilityLabel(settings.localized("Browse Texture Packs"))
        .controllerAccessibilityActionTarget(id: "\(prefix).covers", label: settings.localized("Browse Texture Packs"),
                                             action: open)
    }
}
