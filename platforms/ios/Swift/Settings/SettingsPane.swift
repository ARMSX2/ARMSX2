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
    case compressGames
    case diagnostics
    case settingsPresets
    case retroAchievements
    case discord
    case overlay
    case gameController
    case controllerMacros
    case localMultiplayer
    case virtualPad
    case help
    case licenses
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
    case virtualPadButtonSkin
    case virtualPadSkins
    case virtualPadButtons
    case virtualPadDynamic
    case macroStudio
    case menuSounds
    case appearanceBackground
    case appearanceThemes
    case appearanceColours
    case appearanceGlass
    case appearanceNavigation

    var id: String { rawValue }

#if ARMSX2_APP_STORE
    private static let helpPanes: [SettingsPane] = [.help, .diagnostics]
#else
    private static let helpPanes: [SettingsPane] = [.help, .diagnostics, .jitStatus]
#endif

    /// The cards of the main list, top to bottom.
    @MainActor static let rootGroups: [(title: String?, panes: [SettingsPane])] = [
        (nil, [.language]),
        ("Playing", [.settingsPresets, .emulator, .graphics, .framePacing, .audio, .overlay]),
        ("Controls", [.virtualPad, .gameController]),
        ("Look", [.appearance, .shaders, .texturePacks]),
        ("Games and Saves", [.memoryCards, .retroAchievements] + (DiscordPresence.shared.link == .unavailable ? [] : [.discord]) + [.storage, .network]),
        ("Help", helpPanes),
        ("App", [.appIcon, .licenses]),
    ]

    @MainActor static var rootCases: [SettingsPane] { rootGroups.flatMap(\.panes) }

    /// The page with the link to this one, nil for a page in the main list.
    var parent: SettingsPane? {
        switch self {
        case .speedhacks, .gameFixes, .cpu, .emulationOnly:
            return .emulator
        case .graphicsScreen, .graphicsQuality, .upscalingHacks, .hardwareFixes:
            return .graphics
        case .virtualPadButtonSkin, .virtualPadSkins, .virtualPadButtons, .virtualPadDynamic, .macroStudio:
            return .virtualPad
        case .skinBrowser:
            return .virtualPadSkins
        case .controllerMacros, .localMultiplayer:
            return .gameController
        case .compressGames:
            return .storage
        case .menuSounds:
            return .audio
        case .appearanceBackground, .appearanceThemes, .appearanceColours, .appearanceGlass,
             .appearanceNavigation:
            return .appearance
        default:
            return nil
        }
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
        case .discord:
            return "Discord"
        case .overlay:
            return "Overlay (OSD)"
        case .gameController:
            return "Game Controller"
        case .controllerMacros:
            return "Controller Shortcuts"
        case .localMultiplayer:
            return "Local Multiplayer"
        case .virtualPad:
            return "Virtual Pad"
        case .help:
            return "Help"
        case .licenses:
            return "Licences & Credits"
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
#if ARMSX2_APP_STORE
            return ""
#else
            return "JIT Status"
#endif
        case .compressGames:
            return "Compress Games"
        case .graphicsScreen:
            return "Screen"
        case .graphicsQuality:
            return "Renderer and Quality"
        case .upscalingHacks:
            return "Upscaling Hacks"
        case .hardwareFixes:
            return "Hardware Fixes"
        case .virtualPadButtonSkin:
            return "Button Skin"
        case .virtualPadSkins:
            return "Skins and Layouts"
        case .virtualPadButtons:
            return "Buttons and Sticks"
        case .virtualPadDynamic:
            return "Dynamic Controls"
        case .macroStudio:
            return "Macro Studio"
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
        case .discord:
            return "person.2"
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
        case .compressGames:
            return "archivebox"
        case .graphicsScreen:
            return "tv"
        case .graphicsQuality:
            return "paintbrush"
        case .upscalingHacks:
            return "arrow.up.left.and.arrow.down.right"
        case .hardwareFixes:
            return "wrench.and.screwdriver"
        case .virtualPadButtonSkin:
            return "gamecontroller"
        case .virtualPadSkins:
            return "paintpalette"
        case .virtualPadButtons:
            return "dpad"
        case .virtualPadDynamic:
            return "hand.draw"
        case .macroStudio:
            return "record.circle"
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
