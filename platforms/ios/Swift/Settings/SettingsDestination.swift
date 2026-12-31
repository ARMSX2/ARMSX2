// SettingsDestination.swift — the view behind each settings pane
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct SettingsDestination: View {
    let pane: SettingsPane?
    @Environment(\.openSettingsPane) private var openSettingsPane

    var body: some View {
        switch pane {
        case .language:
            LanguageSettingsView()
        case .appearance:
            AppearanceSettingsView()
        case .appIcon:
            AppIconSettingsView()
        case .emulator:
            EmulatorSettingsView()
        case .graphics:
            GraphicsSettingsView()
        case .shaders:
            ShaderSettingsView()
        case .texturePacks:
            TexturePacksView { TextureReplacementSettings() }
        case .framePacing:
            FramePacingSettingsView()
        case .audio:
            AudioSettingsView()
        case .network:
            NetworkSettingsView()
        case .memoryCards:
            MemoryCardSettingsView()
        case .storage:
            StorageSettingsView()
        case .compressGames:
            CompressGamesView()
        case .diagnostics:
            DiagnosticsView()
        case .settingsPresets:
            SettingsPresetsView()
        case .retroAchievements:
            RetroAchievementsSettingsView()
        case .discord:
            DiscordSettingsView()
        case .overlay:
            OverlaySettingsView()
        case .gameController:
            GamepadSettingsView(onOpenPane: openPane)
        case .controllerMacros:
            ControllerMacrosSettingsView()
        case .localMultiplayer:
            LocalMultiplayerSettingsView()
        case .virtualPad:
            VirtualPadSettingsView(onOpenPane: openPane)
        case .help:
            HelpView()
        case .licenses:
            LicenseView()
        case .skinBrowser:
            SkinBrowserView()
        case .speedhacks:
            SpeedhacksSettingsView()
        case .gameFixes:
            GameFixesSettingsView()
        case .cpu:
            CPUSettingsView()
        case .emulationOnly:
            EmulationOnlySettingsView()
        case .jitStatus:
#if !ARMSX2_APP_STORE
            JITStatusSettingsView()
#else
            EmptyView()
#endif
        case .graphicsScreen:
            GraphicsScreenSettingsView()
        case .graphicsQuality:
            GraphicsQualitySettingsView()
        case .upscalingHacks:
            UpscalingHacksSettingsView()
        case .hardwareFixes:
            HardwareFixesSettingsView()
        case .virtualPadButtonSkin:
            VirtualPadButtonSkinPage()
        case .virtualPadSkins:
            VirtualPadSkinsPage()
        case .virtualPadButtons:
            VirtualPadButtonsPage()
        case .virtualPadDynamic:
            VirtualPadDynamicPage()
        case .macroStudio:
            PadMacroStudio()
        case .menuSounds:
            MenuSoundsSettingsView()
        case .appearanceBackground:
            AppearanceBackgroundOptionsView()
        case .appearanceThemes:
            AppearanceMyThemesView()
        case .appearanceColours:
            AppearanceColoursView()
        case .appearanceGlass:
            AppearanceGlassView()
        case .appearanceNavigation:
            AppearanceNavigationView()
        case .none:
            VStack(spacing: 12) {
                Image(systemName: "gearshape")
                    .font(.system(size: 42))
                    .foregroundStyle(.secondary)
                Text(SettingsStore.shared.localized("Select a setting"))
                    .font(.title2)
                    .fontWeight(.semibold)
                    .foregroundStyle(.secondary)
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity)
        }
    }

    private func openPane(_ pane: SettingsPane) { openSettingsPane(pane, nil) }
}
