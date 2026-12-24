// VirtualPadSettingsView.swift — the touch controls page and its common settings
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

@MainActor
func selectVirtualPadSkin(id: String) {
    let library = VPadSkinLibraryStore.shared
    library.selectSkin(id: id)
    SettingsStore.shared.controller.virtualPadSkin = library.selectedDescriptor.virtualPadSkin
}

/// A skin made with its own layout brings that along. Without a game it is for all games.
@MainActor
func useImportedSkin(_ skin: VPadSkinDescriptor, for game: PadLayoutGameIdentity? = nil) {
    let layouts = PadLayoutPresetStore.shared
    if let game {
        layouts.setSkin(skin.id, for: game, using: .shared)
        if let layout = skin.linkedLayoutPresetID { layouts.setPreset(layout, for: game) }
    } else {
        selectVirtualPadSkin(id: skin.id)
        if let layout = skin.linkedLayoutPresetID { layouts.globalPresetID = layout }
    }
}

struct VirtualPadSettingsView: View {
    @State private var settings = SettingsStore.shared
    @State private var layoutPresets = PadLayoutPresetStore.shared
    @State private var skinLibrary = VPadSkinLibraryStore.shared
    @State private var showLayoutEditor = false

    init(onOpenPane: @escaping (SettingsPane) -> Void = { _ in }) {}

    private static let order = [
        "settings.virtual-pad.edit-layout",
        "settings.virtual-pad.default-layout",
        "settings.virtual-pad.button-skin",
        "settings.virtual-pad.opacity",
        "settings.virtual-pad.auto-hide",
        "settings.virtual-pad.auto-fullscreen",
        "settings.virtual-pad.hide-menu-button",
        "settings.virtual-pad.haptics",
        "settings.virtual-pad.skins",
        "settings.virtual-pad.buttons",
        "settings.virtual-pad.dynamic",
        "settings.virtual-pad.macro-studio",
    ]

    var body: some View {
        SettingsForm(order: Self.order) {
            SettingsGroup("Layout") {
                PadLayoutFileNotice()
                SettingsButton("Edit Layout", id: "settings.virtual-pad.edit-layout", icon: "square.resize",
                               line: "Move and resize the buttons.",
                               info: "Drag buttons to move them. Pinch or drag the corner to resize.") {
                    showLayoutEditor = true
                }
                SettingsPicker("Default VPad Layout", id: "settings.virtual-pad.default-layout",
                               selection: Binding<String?>(
                                   get: { layoutPresets.globalPresetID },
                                   set: { layoutPresets.globalPresetID = $0 }
                               ),
                               options: [(nil as String?, "Current Layout")]
                                   + layoutPresets.presets.map { (Optional($0.id), $0.title) },
                               info: "The layout every game starts with. A game with its own layout keeps it.",
                               default: .some(nil))
            }

            SettingsGroup("Appearance") {
                SettingsPicker("Button Skin", id: "settings.virtual-pad.button-skin",
                               selection: Binding<String>(
                                   get: { skinLibrary.selectedSkinID },
                                   set: { selectVirtualPadSkin(id: $0) }
                               ),
                               options: skinLibrary.allDescriptors.map { ($0.id, $0.displayName) },
                               line: selectedSkinLine,
                               info: "The look of the on-screen buttons. One game can use its own skin in its game settings.",
                               default: VPadSkinLibraryStore.defaultDescriptor.id)
                NumberRow(.padOpacity, value: Bindable(settings.controller).padOpacity, settings: settings)
                    .settingsRow("settings.virtual-pad.opacity",
                                 info: "How see-through the on-screen buttons are. Lower shows more of the game.")
            }

            SettingsGroup("Gameplay") {
                SettingsToggle("Hide Virtual Pad When Controller Is Connected", id: "settings.virtual-pad.auto-hide",
                               isOn: Bindable(settings.controller).autoHideVirtualPadWhenControllerConnected,
                               info: "Hides the on-screen buttons while a controller is connected, and shows them again when it disconnects.",
                               default: true)
                SettingsToggle("Auto Full Screen", id: "settings.virtual-pad.auto-fullscreen",
                               isOn: Bindable(settings.controller).autoFullscreen,
                               info: "Starts every game in full screen. Applies the next time a game starts.",
                               default: true)
                SettingsToggle("Hide Menu Button", id: "settings.virtual-pad.hide-menu-button",
                               isOn: Bindable(settings.controller).hideMenuButton,
                               line: "Tap the game to show it for a few seconds.",
                               info: "Hides the menu button in the corner while you play. Tap the game to show it for a few seconds; the controller shortcut still opens the menu.",
                               default: false)
                SettingsToggle("Haptic Feedback", id: "settings.virtual-pad.haptics",
                               isOn: Bindable(settings.controller).hapticFeedback,
                               info: "A short tap from the phone when you press an on-screen button.",
                               default: true)
            }

            SettingsGroup {
                SettingsLink(.virtualPadSkins, id: "settings.virtual-pad.skins")
                SettingsLink(.virtualPadButtons, id: "settings.virtual-pad.buttons")
                SettingsLink(.virtualPadDynamic, id: "settings.virtual-pad.dynamic")
                SettingsLink(.macroStudio, id: "settings.virtual-pad.macro-studio")
            }
        }
        .navigationTitle(settings.localized("Virtual Pad"))
        .navigationBarTitleDisplayMode(.inline)
        .fullScreenCover(isPresented: $showLayoutEditor) {
            PadEditorView(
                context: PadLayoutEditorContext(
                    presetID: layoutPresets.globalPresetID,
                    gameIdentity: nil,
                    initialSnapshot: layoutPresets.effectiveSnapshot(for: nil)
                ),
                onDismiss: { showLayoutEditor = false }
            )
            .appStatusBarHidden()
        }
    }

    /// Choosing a skin here leaves the layout alone.
    private var selectedSkinLine: String? {
        guard let layout = skinLibrary.selectedDescriptor.linkedLayoutPresetID,
              layout != layoutPresets.globalPresetID else { return nil }
        return "This skin has its own layout. Choose it above."
    }
}
