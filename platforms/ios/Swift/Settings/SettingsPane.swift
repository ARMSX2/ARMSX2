// SettingsPane.swift — the panes the Settings root opens
// SPDX-License-Identifier: GPL-3.0+

enum SettingsPane: String, CaseIterable, Identifiable {
    case language
    case appearance
    case appIcon
    case emulator
    case graphics
    case shaders
    case texturePacks
    case framePacing
    case audio
    case network
    case memoryCards
    case storage
    case diagnostics
    case settingsPresets
    case retroAchievements
    case customSkin
    case overlay
    case gameController
    case controllerMacros
    case localMultiplayer
    case virtualPad
    case help
    case licenses
    case about
    case skinBrowser
    case speedhacks
    case gameFixes
    case cpu
    case emulationOnly
    case jitStatus
    case graphicsScreen
    case graphicsQuality
    case upscalingHacks
    case hardwareFixes
    case virtualPadSkins
    case virtualPadButtons
    case virtualPadDynamic
    case menuSounds
    case appearanceBackground
    case appearanceThemes
    case appearanceColours
    case appearanceGlass
    case appearanceNavigation

    var id: String { rawValue }

    /// Opened from another page instead of the main list.
    private static let subpages: Set<SettingsPane> = [
        .skinBrowser, .controllerMacros, .speedhacks, .gameFixes, .cpu, .emulationOnly, .jitStatus,
        .graphicsScreen, .graphicsQuality, .upscalingHacks, .hardwareFixes,
        .virtualPadSkins, .virtualPadButtons, .virtualPadDynamic, .menuSounds,
        .appearanceBackground, .appearanceThemes, .appearanceColours, .appearanceGlass,
        .appearanceNavigation,
    ]

    static var rootCases: [SettingsPane] {
        allCases.filter { !subpages.contains($0) }
    }

    var title: String {
        switch self {
        case .language:
            return "Language"
        case .appearance:
            return "Appearance"
        case .appIcon:
            return "App Icon"
        case .emulator:
            return "Emulator"
        case .graphics:
            return "Graphics"
        case .shaders:
            return "Shaders"
        case .texturePacks:
            return "Texture Packs"
        case .framePacing:
            return "Frame Pacing"
        case .audio:
            return "Audio"
        case .network:
            return "Network"
        case .memoryCards:
            return "Memory Cards"
        case .storage:
            return "Storage"
        case .diagnostics:
            return "Diagnostics"
        case .settingsPresets:
            return "Settings Presets"
        case .retroAchievements:
            return "RetroAchievements"
        case .customSkin:
            return "Custom Skin"
        case .overlay:
            return "Overlay (OSD)"
        case .gameController:
            return "Game Controller"
        case .controllerMacros:
            return "Controller Macros"
        case .localMultiplayer:
            return "Local Multiplayer"
        case .virtualPad:
            return "Virtual Pad"
        case .help:
            return "Help"
        case .licenses:
            return "Licenses & Credits"
        case .about:
            return "About"
        case .skinBrowser:
            return "Browse Skins"
        case .speedhacks:
            return "Speedhacks"
        case .gameFixes:
            return "Game Fixes"
        case .cpu:
            return "CPU"
        case .emulationOnly:
            return "Emulation-Only Mode"
        case .jitStatus:
            return "JIT Status"
        case .graphicsScreen:
            return "Screen"
        case .graphicsQuality:
            return "Renderer and Quality"
        case .upscalingHacks:
            return "Upscaling Hacks"
        case .hardwareFixes:
            return "Hardware Fixes"
        case .virtualPadSkins:
            return "Skins and Layouts"
        case .virtualPadButtons:
            return "Buttons and Sticks"
        case .virtualPadDynamic:
            return "Dynamic Controls"
        case .menuSounds:
            return "Menu Sounds"
        case .appearanceBackground:
            return "Background Options"
        case .appearanceThemes:
            return "My Themes"
        case .appearanceColours:
            return "Text and Icon Colours"
        case .appearanceGlass:
            return "Glass and Status Bar"
        case .appearanceNavigation:
            return "Controller Navigation"
        }
    }

    var icon: String {
        switch self {
        case .language:
            return "globe"
        case .appearance:
            return "paintpalette"
        case .appIcon:
            return "app.badge"
        case .emulator:
            return "cpu"
        case .graphics:
            return "paintbrush"
        case .shaders:
            return "camera.filters"
        case .texturePacks:
            return "photo.stack"
        case .framePacing:
            return "speedometer"
        case .audio:
            return "speaker.wave.2"
        case .network:
            return "network"
        case .memoryCards:
            return "memorychip"
        case .storage:
            return "internaldrive"
        case .diagnostics:
            return "stethoscope"
        case .settingsPresets:
            return "slider.horizontal.3"
        case .retroAchievements:
            return "trophy"
        case .customSkin:
            return "paintpalette"
        case .overlay:
            return "text.below.photo"
        case .gameController:
            return "gamecontroller"
        case .controllerMacros:
            return "command"
        case .localMultiplayer:
            return "person.3"
        case .virtualPad:
            return "hand.draw"
        case .help:
            return "questionmark.circle"
        case .licenses:
            return "doc.text"
        case .about:
            return "info.circle"
        case .skinBrowser:
            return "square.grid.2x2"
        case .speedhacks:
            return "hare"
        case .gameFixes:
            return "bandage"
        case .cpu:
            return "cpu"
        case .emulationOnly:
            return "rectangle.slash"
        case .jitStatus:
            return "bolt.horizontal.circle"
        case .graphicsScreen:
            return "tv"
        case .graphicsQuality:
            return "paintbrush"
        case .upscalingHacks:
            return "arrow.up.left.and.arrow.down.right"
        case .hardwareFixes:
            return "wrench.and.screwdriver"
        case .virtualPadSkins:
            return "paintpalette"
        case .virtualPadButtons:
            return "dpad"
        case .virtualPadDynamic:
            return "hand.draw"
        case .menuSounds:
            return "music.note"
        case .appearanceBackground:
            return "photo"
        case .appearanceThemes:
            return "square.and.arrow.up"
        case .appearanceColours:
            return "textformat"
        case .appearanceGlass:
            return "sparkles.rectangle.stack"
        case .appearanceNavigation:
            return "gamecontroller"
        }
    }
}
