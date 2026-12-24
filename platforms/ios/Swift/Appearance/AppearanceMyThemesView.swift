// AppearanceMyThemesView.swift — save, share and import themes
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import UniformTypeIdentifiers

struct AppearanceMyThemesView: View {
    @State private var settings = SettingsStore.shared
    @State private var themeGallery = ThemeGalleryStore.shared
    @State private var showsThemeNameKeyboard = false
    @State private var themeSaveError = false
    @State private var themeShareItem: ShareSheetItem?
    @State private var showsThemeImporter = false
    @State private var themeTransferMessage = ""
    @State private var showsThemeTransferResult = false
    @State private var pickedTheme: SavedAppearanceTheme?

    var body: some View {
        SettingsForm(order: AppearanceSettingsView.themesOrder + themeGallery.themes.map(rowID)) {
            SettingsGroup {
                SettingsButton("Save Custom Theme", id: "settings.appearance.save-custom-theme", icon: "plus",
                               info: "Saves your current colours and background as a theme you can pick later.") {
                    showsThemeNameKeyboard = true
                }
                SettingsButton("Share Theme Preset", id: "settings.appearance.share-theme",
                               icon: "square.and.arrow.up",
                               info: "Exports the current theme as a file you can send to others.",
                               action: shareCurrentTheme)
                SettingsButton("Import Theme Preset", id: "settings.appearance.import-theme",
                               icon: "square.and.arrow.down",
                               info: "Adds a theme from a file someone shared.") {
                    showsThemeImporter = true
                }
            }
            if !themeGallery.themes.isEmpty {
                SettingsGroup("Saved") {
                    ForEach(themeGallery.themes) { theme in
                        SettingsButton(theme.name, id: rowID(theme), icon: "paintpalette") { pickedTheme = theme }
                    }
                }
            }
        }
        .navigationTitle(settings.localized("My Themes"))
        .navigationBarTitleDisplayMode(.inline)
        .fullScreenCover(isPresented: $showsThemeNameKeyboard) {
            OrbitKeysKeyboardView(
                title: settings.localized("Save Custom Theme"), initialText: "",
                startsInNormalKeyboard: true,
                onCommit: { name in
                    themeSaveError = !ThemeGalleryStore.shared.save(name: name, settings: settings.appearance)
                    showsThemeNameKeyboard = false
                },
                onCancel: { showsThemeNameKeyboard = false }
            )
            .presentationBackground(.clear)
            .appStatusBarHidden()
        }
        .controllerPrompt(
            settings.localized("Theme Not Saved"),
            isPresented: $themeSaveError,
            message: settings.localized("Enter a name for your theme."),
            actions: [.ok]
        )
        .sheet(item: $themeShareItem) { item in
            ActivityShareSheet(activityItems: [item.url])
        }
        .sheet(isPresented: $showsThemeImporter) {
            ImportDocumentPicker(
                allowedContentTypes: [.json, .data],
                allowsMultipleSelection: false
            ) { result in
                importTheme(result)
            }
        }
        .controllerPrompt(
            pickedTheme?.name ?? "",
            isPresented: Binding(get: { pickedTheme != nil }, set: { if !$0 { pickedTheme = nil } }),
            actions: [.init(title: settings.localized("Use This Theme")) {
                if let pickedTheme { themeGallery.apply(.saved(pickedTheme.id), to: settings.appearance) }
            }, .init(title: settings.localized("Delete"), isDestructive: true) {
                if let pickedTheme { themeGallery.remove(pickedTheme.id) }
            }, .cancel]
        )
        .controllerPrompt(
            settings.localized("Theme Preset"),
            isPresented: $showsThemeTransferResult,
            message: settings.localized(themeTransferMessage),
            actions: [.ok]
        )
    }

    private func rowID(_ theme: SavedAppearanceTheme) -> String {
        "settings.appearance.theme.\(theme.id)"
    }

    private func shareCurrentTheme() {
        do {
            themeShareItem = ShareSheetItem(
                url: try themeGallery.exportCurrentTheme(from: settings.appearance)
            )
        } catch {
            themeTransferMessage = error.localizedDescription
            showsThemeTransferResult = true
        }
    }

    private func importTheme(_ result: Result<[URL], Error>) {
        switch result {
        case .success(let urls):
            guard let url = urls.first else { return }
            do {
                let imported = try themeGallery.importTheme(
                    from: url,
                    applyingTo: settings.appearance
                )
                themeTransferMessage = String(
                    format: settings.localized("Imported theme preset: %@"), imported.name
                )
                showsThemeTransferResult = true
            } catch {
                themeTransferMessage = error.localizedDescription
                showsThemeTransferResult = true
            }
        case .failure(let error):
            if (error as? CocoaError)?.code == .userCancelled { return }
            themeTransferMessage = error.localizedDescription
            showsThemeTransferResult = true
        }
    }
}
