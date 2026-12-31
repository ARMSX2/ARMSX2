// TexturePackPage.swift — one pack: what it is, who made it, and its download
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct TexturePackPage: View {
    let pack: TextureCatalogPack
    let model: TextureCatalogModel
    let controllerInput: MenuControllerInputRouter?
    @Environment(\.dismiss) private var dismiss
    @Environment(\.openURL) private var openURL
    @State private var settings = SettingsStore.shared

    private var accent: Color { .creator(pack.creatorText.isEmpty ? pack.name : pack.creatorText) }
    private var action: TextureInstallAction { model.action(for: pack) }
    private var canInstall: Bool { model.active == nil && action != .installed }
    private var canUninstall: Bool { model.active == nil && model.marks[pack.id] != nil }

    var body: some View {
        VStack(spacing: 0) {
            form
            buttons
        }
        .controllerAccessibilityNavigation(
            controllerInput: controllerInput,
            scopeKey: "texture-pack",
            priority: 720,
            onBack: {
                dismiss()
                return true
            },
            usesExplicitTargetGeometryOnly: true,
            focusScrollBehavior: .maintainWithinViewport,
            focusTopAlignmentMargin: 20,
            focusBottomAlignmentMargin: 20,
            preferredInitialFocusLabel: canInstall ? "texture-pack.action" : "texture-pack.close",
            declaredTargetOrder: targets
        )
    }

    private var form: some View {
        SettingsForm {
            Section {
                banner
            }
            .listRowInsets(EdgeInsets())
            .listRowBackground(Color.clear)

            SettingsGroup {
                if let type = pack.type {
                    LabeledContent(settings.localized("Texture Type"), value: typeName(type))
                }
                if let status = pack.completeness {
                    LabeledContent {
                        HStack(spacing: 6) {
                            Circle().fill(statusColour(status)).frame(width: 8, height: 8)
                            Text(statusName(status))
                        }
                    } label: {
                        Text(settings.localized("Status"))
                    }
                }
                LabeledContent(settings.localized("Size"), value: sizeLine)
            }

            Section {
                LazyVGrid(columns: [GridItem(.adaptive(minimum: 124, maximum: 200), spacing: 12)], spacing: 12) {
                    tiles
                }
            }
            .listRowInsets(EdgeInsets())
            .listRowBackground(Color.clear)

            if !pack.description.isEmpty {
                SettingsGroup {
                    Text(verbatim: pack.description)
                        .font(.callout)
                }
            }

            if canUninstall {
                SettingsGroup {
                    SettingsButton("Uninstall", id: "texture-pack.uninstall", icon: "trash",
                                   info: "Deletes this game's textures from the device, including other packs or imports for it.",
                                   role: .destructive, action: confirmUninstall)
                }
            }

            SettingsGroup {
                SettingsButton("Report This Pack", id: "texture-pack.report", icon: "exclamationmark.bubble",
                               info: "Opens armsx2.net/contact. Name the pack and say what is wrong with it.") {
                    openURL(ReportSheet.contact)
                }
                SettingsButton("Hide This Pack", id: "texture-pack.hide", icon: "eye.slash",
                               info: "Takes it out of the catalogue on this device. Show Hidden Packs brings it back.") {
                    model.hide(pack)
                    dismiss()
                }
            }
        }
        .settingsPageSurface()
    }

    private var targets: [String] {
        var links: [(String, URL?)] = [("creator", pack.lead?.page), ("source", pack.source)]
#if !ARMSX2_APP_STORE
        links.append(("tip", pack.lead?.tip))
#endif
        links.append(("socials", pack.lead?.socials))
        return links.compactMap { $0.1 == nil ? nil : "texture-pack.\($0.0)" }
            + (canUninstall ? ["texture-pack.uninstall"] : []) + ["texture-pack.report", "texture-pack.hide"]
            + (model.active == pack.id && model.progress != nil ? ["texture-pack.cancel"] : [])
            + ["texture-pack.close", "texture-pack.action"]
    }

    private var banner: some View {
        HStack(alignment: .top, spacing: 12) {
            VStack(alignment: .leading, spacing: 6) {
                Text(verbatim: pack.name)
                    .font(.title2.weight(.heavy))
                    .lineLimit(2)
                Text(verbatim: ([pack.gameTitle, pack.serials.joined(separator: ", ")].filter { !$0.isEmpty })
                    .joined(separator: " · "))
                    .font(.subheadline)
                    .opacity(0.78)
                    .lineLimit(2)
            }
            Spacer(minLength: 0)
            if pack.lead != nil {
                CreatorAvatar(name: pack.lead?.name ?? "", avatar: pack.lead?.avatar, size: 64, letters: 2)
            }
        }
        .foregroundStyle(.white)
        .padding(18)
        .frame(maxWidth: .infinity, minHeight: 120, alignment: .topLeading)
        .background {
            LinearGradient(colors: [accent, accent.opacity(0.4)], startPoint: .topLeading, endPoint: .bottomTrailing)
                .background(.black)
                .clipShape(RoundedRectangle(cornerRadius: 26, style: .continuous))
        }
    }

    @ViewBuilder private var tiles: some View {
        let lead = pack.lead
        let name = pack.creatorText.isEmpty ? settings.localized("Unknown creator") : pack.creatorText
        let creatorLine = settings.localized("Creator") + (lead?.page == nil ? "" : " ↗")
        if let page = lead?.page {
            linkTile("creator", title: name, subtitle: creatorLine, url: page) { creatorFace(lead) }
        } else {
            tileFace(title: name, subtitle: creatorLine) { creatorFace(lead) }
        }
        if let source = pack.source {
            linkTile("source", title: settings.localized("Source ↗"), url: source) {
                gradient(sourceColours(source), icon: "arrow.up.right.square")
            }
        }
#if !ARMSX2_APP_STORE
        if let tip = lead?.tip {
            linkTile("tip", title: settings.localized("Tip the creator ↗"), url: tip) {
                gradient([Color(red: 0.85, green: 0.23, blue: 0.45), Color(red: 1, green: 0.61, blue: 0.33)], icon: "heart.fill")
            }
        }
#endif
        if let socials = lead?.socials {
            let youtube = ["youtube.com", "youtu.be"].contains(host(socials))
            linkTile("socials", title: settings.localized("Socials ↗"), url: socials) {
                gradient(youtube ? [Color(red: 0.7, green: 0.13, blue: 0.11), Color(red: 1, green: 0.35, blue: 0.31)]
                         : [Color(red: 0.36, green: 0.25, blue: 0.88), Color(red: 0.26, green: 0.66, blue: 1)],
                         icon: "person.2.fill")
            }
        }
    }

    private func creatorFace(_ lead: TextureCreator?) -> some View {
        ZStack {
            LinearGradient(colors: [accent, accent.opacity(0.5)], startPoint: .topLeading, endPoint: .bottomTrailing)
                .background(.black)
            Text(verbatim: TextureCatalog.initials(lead?.name ?? ""))
                .font(.system(size: 44, weight: .black))
                .foregroundStyle(.white.opacity(0.85))
            if let avatar = lead?.avatar {
                AsyncImage(url: avatar) { $0.resizable().scaledToFill() } placeholder: { Color.clear }
            }
        }
    }

    private func gradient(_ colours: [Color], icon: String) -> some View {
        LinearGradient(colors: colours, startPoint: .topLeading, endPoint: .bottomTrailing)
            .overlay(alignment: .topLeading) {
                Image(systemName: icon)
                    .font(.title2.weight(.semibold))
                    .foregroundStyle(.white)
                    .padding(14)
            }
    }

    private func linkTile(_ id: String, title: String, subtitle: String? = nil, url: URL,
                          @ViewBuilder face: () -> some View) -> some View {
        Button {
            openURL(url)
        } label: {
            tileFace(title: title, subtitle: subtitle ?? host(url), face: face)
        }
        .buttonStyle(.plain)
        .controllerAccessibilityActionTarget(id: "texture-pack.\(id)", label: title) { openURL(url) }
    }

    private func tileFace(title: String, subtitle: String, @ViewBuilder face: () -> some View) -> some View {
        face()
            .aspectRatio(1, contentMode: .fit)
            .overlay(alignment: .bottomLeading) {
                VStack(alignment: .leading, spacing: 2) {
                    Text(verbatim: title)
                        .font(.subheadline.weight(.bold))
                        .lineLimit(2)
                    Text(verbatim: subtitle)
                        .font(.caption)
                        .opacity(0.85)
                        .lineLimit(1)
                }
                .foregroundStyle(.white)
                .padding(10)
                .frame(maxWidth: .infinity, alignment: .leading)
                .background(LinearGradient(colors: [.clear, .black.opacity(0.7)], startPoint: .top, endPoint: .bottom))
            }
            .clipShape(RoundedRectangle(cornerRadius: 20, style: .continuous))
    }

    private var buttons: some View {
        VStack(spacing: 10) {
            if model.active == pack.id {
                if let progress = model.progress {
                    HStack(spacing: 12) {
                        ProgressView(progress)
                            .labelsHidden()
                        Button(settings.localized("Cancel")) { model.cancel() }
                            .controllerAccessibilityActionTarget(id: "texture-pack.cancel", label: settings.localized("Cancel")) {
                                model.cancel()
                            }
                    }
                } else {
                    ProgressView(settings.localized(model.removing ? "Removing..." : "Installing..."))
                }
            } else if model.finished == pack.id {
                Text(settings.localized(model.finishedLive ? "Installed. The new textures are on now." : "Installed. It loads when you start the game."))
                    .font(.footnote)
            }
            HStack(spacing: 12) {
                Button(settings.localized("Close")) { dismiss() }
                    .buttonStyle(.bordered)
                    .controlSize(.large)
                    .frame(maxWidth: .infinity)
                    .controllerAccessibilityActionTarget(id: "texture-pack.close", label: settings.localized("Close")) {
                        dismiss()
                    }
                // Dimmed, not disabled: a disabled button leaves the controller graph and strands focus.
                Button(actionTitle, action: install)
                    .onAccentText()
                    .buttonStyle(.borderedProminent)
                    .controlSize(.large)
                    .frame(maxWidth: .infinity)
                    .opacity(canInstall ? 1 : 0.45)
                    .controllerAccessibilityActionTarget(id: "texture-pack.action", label: actionTitle, action: install)
            }
        }
        .padding(.horizontal, 16)
        .padding(.top, 10)
        .padding(.bottom, 16)
        .overlay(alignment: .top) {
            OverlayTheme.separator.frame(height: 0.5)
        }
    }

    private var actionTitle: String {
        switch action {
        case .download: settings.localized("Download")
        case .installed: settings.localized("Installed")
        case .update: settings.localized("Update")
        }
    }

    private func install() {
        if canInstall { model.start(pack) }
    }

    private func confirmUninstall() {
        Task {
            let shared = await model.installedFolders(of: pack).shared
            ControllerPrompt.shared.ask(
                String(format: settings.localized("Uninstall %@"), pack.name),
                message: settings.localized(shared ? "This also removes the other textures installed for this game."
                                                   : "You can download it again later."),
                actions: [
                    .cancel,
                    .init(title: settings.localized("Uninstall"), isDestructive: true) { Task { await model.uninstall(pack) } },
                ])
        }
    }

    private var sizeLine: String {
        TextureCatalog.sizeText(pack.bytes)
            + (pack.fileCount.map { " · " + String(format: settings.localized("%@ files"), $0.formatted()) } ?? "")
    }

    private func host(_ url: URL) -> String {
        let host = url.host() ?? ""
        return host.hasPrefix("www.") ? String(host.dropFirst(4)) : host
    }

    private func sourceColours(_ url: URL) -> [Color] {
        let rgb: [(Double, Double, Double)] = switch host(url) {
        case "gbatemp.net": [(0.11, 0.31, 0.66), (0.31, 0.56, 0.97)]
        case "patreon.com": [(0.79, 0.18, 0.27), (1, 0.48, 0.35)]
        case "mediafire.com": [(0.05, 0.44, 0.77), (0.3, 0.71, 1)]
        case "github.com": [(0.12, 0.14, 0.16), (0.35, 0.39, 0.44)]
        case "archive.org": [(0.23, 0.23, 0.23), (0.55, 0.55, 0.55)]
        case "moddb.com": [(0.56, 0.11, 0.11), (0.85, 0.28, 0.23)]
        default: [(0.09, 0.45, 0.42), (0.26, 0.76, 0.68)]
        }
        return rgb.map { Color(red: $0.0, green: $0.1, blue: $0.2) }
    }

    private func typeName(_ type: String) -> String {
        switch type {
        case "ai_upscale": settings.localized("AI upscale")
        case "handcrafted": settings.localized("Handcrafted")
        case "mixed": settings.localized("Mixed")
        case "port": settings.localized("Port")
        case "button_replacement": settings.localized("Button replacement")
        default: type
        }
    }

    private func statusName(_ status: String) -> String {
        switch status {
        case "complete": settings.localized("Complete")
        case "in_progress": settings.localized("In progress")
        case "incomplete": settings.localized("Incomplete")
        case "partial": settings.localized("Partial")
        default: status
        }
    }

    private func statusColour(_ status: String) -> Color {
        switch status {
        case "complete": Color(red: 0.36, green: 0.89, blue: 0.61)
        case "in_progress": Color(red: 1, green: 0.78, blue: 0.34)
        case "incomplete": Color(red: 1, green: 0.54, blue: 0.36)
        case "partial": Color(red: 0.5, green: 0.7, blue: 1)
        default: .white.opacity(0.6)
        }
    }
}
