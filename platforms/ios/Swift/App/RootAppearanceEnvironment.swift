// RootAppearanceEnvironment.swift — theme colours RootView hands down
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct RootAppearanceEnvironment: ViewModifier {
    @State private var settings = SettingsStore.shared
    @State private var frameRates = UIFrameRateSettings.shared
    @State private var gameCoverThemePreview = GameCoverThemePreviewStore.shared
    @Environment(\.isBackgroundDarkened) private var isBackgroundDarkened

    private func readable(_ text: Color) -> Color {
        isBackgroundDarkened && onAccent(text) == .white ? .white : text
    }

    private var coverPreviewAccentColor: Color {
        gameCoverThemePreview.preview?.accentColor
            ?? settings.appearance.controllerNavigationAccentColor
    }

    private var coverPreviewPrimaryTextColor: Color {
        readable(gameCoverThemePreview.preview?.primaryTextColor
            ?? (settings.appearance.controllerTextAppearance.contentColor ?? .primary))
    }

    private var coverPreviewSecondaryTextColor: Color {
        readable(gameCoverThemePreview.preview?.secondaryTextColor
            ?? settings.appearance.controllerTextAppearance.unselectedColor)
    }

    /// The cover analyzer may choose dark text for a bright dynamic background, but every
    /// Context Menu is presented on dark regular glass. Keep that panel readable while still
    /// using the cover-derived accent for its focus and symbols.
    private var coverPreviewContextMenuPrimaryTextColor: Color {
        gameCoverThemePreview.preview == nil
            ? readable(settings.appearance.controllerContextMenuColor)
            : .white
    }

    private var coverPreviewContextMenuSecondaryTextColor: Color {
        gameCoverThemePreview.preview == nil
            ? readable(settings.appearance.controllerContextMenuSecondaryColor)
            : Color(red: 0.86, green: 0.91, blue: 0.96)
    }

    private var coverPreviewTextAppearance: ControllerTextAppearance {
        var appearance = settings.appearance.controllerTextAppearance
        if let preview = gameCoverThemePreview.preview {
            appearance.normalColor = preview.primaryTextColor
            appearance.secondaryColor = preview.secondaryTextColor
            appearance.titleColor = preview.primaryTextColor
            appearance.contentColor = preview.primaryTextColor
            appearance.unselectedColor = preview.secondaryTextColor
            appearance.focusedColor = preview.accentColor
        }
        appearance.normalColor = appearance.normalColor.map(readable)
        appearance.secondaryColor = appearance.secondaryColor.map(readable)
        appearance.titleColor = readable(appearance.titleColor)
        appearance.contentColor = appearance.contentColor.map(readable)
        appearance.unselectedColor = readable(appearance.unselectedColor)
        appearance.focusedColor = readable(appearance.focusedColor)
        return appearance
    }

    func body(content: Content) -> some View {
        content
            .uiSecondaryForegroundStyle(
                gameCoverThemePreview.preview == nil
                    ? settings.appearance.controllerTextAppearance.contentColor.map(readable)
                    : coverPreviewPrimaryTextColor
            )
            .tint(coverPreviewAccentColor)
            .environment(
                \.uiAccentColour,
                coverPreviewAccentColor
            )
            .environment(
                \.controllerTextAppearance,
                coverPreviewTextAppearance
            )
            .environment(
                \.uiSecondaryTextColour,
                coverPreviewSecondaryTextColor
            )
            .environment(
                \.uiTitleTextColour,
                readable(gameCoverThemePreview.preview?.primaryTextColor
                    ?? settings.appearance.controllerTextAppearance.titleColor)
            )
            .environment(
                \.uiContentTextColour,
                coverPreviewPrimaryTextColor
            )
            .environment(
                \.uiTabTitleColour,
                readable(gameCoverThemePreview.preview?.primaryTextColor
                    ?? settings.appearance.controllerTabTitleColor)
            )
            .environment(
                \.uiTabSubtitleColour,
                readable(gameCoverThemePreview.preview?.secondaryTextColor
                    ?? settings.appearance.controllerTabSubtitleColor)
            )
            .environment(
                \.uiBottomTabBarColour,
                coverPreviewAccentColor
            )
            .environment(
                \.uiBottomTabBarUnselectedColour,
                readable(gameCoverThemePreview.preview?.secondaryTextColor
                    ?? settings.appearance.controllerBottomTabBarUnselectedColor)
            )
            .environment(
                \.uiCardTitleColour,
                readable(gameCoverThemePreview.preview?.primaryTextColor
                    ?? settings.appearance.controllerCardTitleColor)
            )
            .environment(
                \.uiCardSubtitleColour,
                readable(gameCoverThemePreview.preview?.secondaryTextColor
                    ?? settings.appearance.controllerCardSubtitleColor)
            )
            .environment(
                \.uiContextMenuColour,
                coverPreviewContextMenuPrimaryTextColor
            )
            .environment(
                \.uiContextMenuSecondaryColour,
                coverPreviewContextMenuSecondaryTextColor
            )
            .environment(
                \.uiContextMenuFocusedColour,
                coverPreviewContextMenuPrimaryTextColor
            )
            .environment(
                \.uiImportActionColour,
                coverPreviewAccentColor
            )
            .environment(
                \.uiToolbarColour,
                coverPreviewAccentColor
            )
            .environment(
                \.uiCriticalTextColour,
                settings.appearance.controllerCriticalTextColor
            )
            .environment(
                \.uiFrameRateConfiguration,
                frameRates.configuration
            )
            .environment(
                \.controllerNavigationDepthEffectEnabled,
                settings.appearance.controllerNavigationDepthEffectEnabled
            )
            // Master uses white label copy with blue/action-coloured symbols.
            // Install that split once so Settings, Per-Game Settings, Quick
            // Menu, context menus, and standard prompts stay consistent.
            .labelStyle(UIAccentIconLabelStyle())
    }
}
