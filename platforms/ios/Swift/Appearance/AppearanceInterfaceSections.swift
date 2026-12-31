// AppearanceInterfaceSections.swift — glass, library effects, status bar and navigation mode
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct AppearanceInterfaceSections: View, AppearanceSettingsEditing {
    @State private var settings = SettingsStore.shared

    var body: some View {
        SettingsGroup {
            SettingsToggle("Clear Glass", id: "settings.appearance.clear-liquid-glass",
                           isOn: manualBinding(for: \.appearance.clearLiquidGlassUI),
                           line: "See-through menus.", info: "Off uses a more solid glass.", default: true)
            SettingsToggle("Game-Card Zoom Animation", id: "settings.appearance.game-card-zoom",
                           isOn: manualBinding(for: \.appearance.gameCardZoomAnimationEnabled),
                           info: "Game covers grow a little when you select or press them.",
                           default: true)
            SettingsToggle("Favourite Glowing Effect", id: "settings.appearance.favorite-glowing-effect",
                           isOn: manualBinding(for: \.appearance.favoriteGlowingEffectEnabled),
                           info: "Favourite games glow in the library.",
                           default: false)
            SettingsToggle("Cover Colours in Game Menus", id: "settings.appearance.game-menu-cover-colours",
                           isOn: Bindable(settings.appearance).gameMenuCoverColoursEnabled,
                           line: "Game menus take the cover's colours.",
                           info: "The pause menu and a game's own settings use colours from its cover instead of the theme.",
                           default: true)
            SettingsToggle("Dark Game Menus", id: "settings.appearance.dark-game-menus",
                           isOn: Bindable(settings.appearance).darkGameMenus,
                           line: "A dark layer behind the text.",
                           info: "Adds a dark layer to the pause menu, a game's own settings and the menu you get by holding a game, so text is easier to read on a bright cover.",
                           default: false)
        }

        SettingsGroup("Status Bar") {
            SettingsToggle("Hide Status Bar During Intro", id: "settings.appearance.hide-intro-status-bar",
                           isOn: manualBinding(for: \.appearance.hideIntroStatusBar),
                           info: "Hides the clock, network and battery.", default: true)
            SettingsToggle("Hide Status Bar in Menus", id: "settings.appearance.hide-menu-status-bar",
                           isOn: manualBinding(for: \.appearance.hideMenuStatusBar),
                           info: "Hides the clock and battery at the top while you are in the menus.",
                           default: true)
            SettingsToggle("Hide Status Bar During Gameplay", id: "settings.appearance.hide-gameplay-status-bar",
                           isOn: manualBinding(for: \.appearance.hideGameplayStatusBar),
                           info: "Hides the clock and battery at the top while you play.",
                           default: true)
        }
    }
}

struct AppearanceNavigationModeSections: View {
    @State private var frameRates = UIFrameRateSettings.shared

    var body: some View {
        SettingsGroup("Navigation Mode") {
            SettingsToggle("Ask Before Controller Navigation", id: "settings.appearance.ask-controller-navigation",
                           isOn: $frameRates.asksBeforeControllerNavigation,
                           info: "Asks before switching between touch and controller.", default: true)
            SettingsToggle("Ask Before Touch Navigation", id: "settings.appearance.ask-touch-navigation",
                           isOn: $frameRates.asksBeforeTouchNavigation,
                           info: "When you touch the screen while using a controller, asks before the menus switch to touch.",
                           default: true)
            SettingsToggle("Change Theme with L2 and R2", id: "settings.appearance.theme-triggers",
                           isOn: $frameRates.changesThemeWithTriggers,
                           info: "L2 and R2 switch to the previous or next theme in the menus.",
                           default: false)
        }
    }
}
