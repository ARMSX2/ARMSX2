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
                VirtualPadSkinRow(skins: skinLibrary.allDescriptors, selected: skinLibrary.selectedDescriptor, line: selectedSkinLine)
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

/// The skin in use with its picture, and the way to the page with all of them. PS2 Mode chooses from a list.
private struct VirtualPadSkinRow: View {
    private static let pane = SettingsPane.virtualPadButtonSkin, id = "settings.virtual-pad.button-skin"
    private static let info = "The look of the on-screen buttons. One game can use its own skin in its game settings."

    let skins: [VPadSkinDescriptor]
    let selected: VPadSkinDescriptor
    let line: String?
    @State private var settings = SettingsStore.shared
    @Environment(\.openSettingsPane) private var openSettingsPane

    var body: some View {
        HStack(spacing: 10) {
            Button(action: open) {
                HStack(spacing: 10) {
                    VStack(alignment: .leading, spacing: 2) {
                        SettingsRowText(title: Self.pane.title, line: selected.displayName, changed: selected.id != VPadSkinLibraryStore.defaultDescriptor.id)
                        if let line { SettingsRowLine(line) }
                    }
                    Spacer(minLength: 0)
                    ControllerSkinArtworkPreview(descriptor: selected)
                        .frame(width: 112, height: 56)
                        .accessibilityHidden(true)
                    Image(systemName: "chevron.forward")
                        .font(.footnote.weight(.semibold))
                        .opacity(0.6)
                        .accessibilityHidden(true)
                }
                .contentShape(Rectangle().inset(by: SettingsRowText.tapMargin))
            }
            .buttonStyle(.plain)
            SettingsInfoButton(title: Self.pane.title, text: Self.info)
        }
        .controllerAccessibilityActionTarget(id: Self.id, label: settings.localized(Self.pane.title), action: open)
#if ARMSX2_PS2_MODE
        .ps2Choice(Self.id, settings.localized(Self.pane.title),
                   selection: Binding(get: { selected.id }, set: { selectVirtualPadSkin(id: $0) }),
                   options: skins.map { (id: $0.id, title: settings.localized($0.displayName)) })
        .ps2Details(line, Self.info)
#endif
        .settingsRowBackground(rowID: Self.id)
    }

    private func open() { openSettingsPane(Self.pane, nil) }
}

/// Every skin with a large picture. A tap uses it at once.
struct VirtualPadButtonSkinPage: View {
    @State private var settings = SettingsStore.shared
    @State private var skinLibrary = VPadSkinLibraryStore.shared

    var body: some View {
        ScrollViewReader { proxy in
            ScrollView {
                LazyVGrid(columns: [GridItem(.adaptive(minimum: 150), spacing: 12)], spacing: 12) {
                    ForEach(skinLibrary.allDescriptors) { skin in
                        let name = settings.localized(skin.displayName), use = { selectVirtualPadSkin(id: skin.id) }
                        SkinTile(name: name, isSelected: skin.id == skinLibrary.selectedSkinID, cornerRadius: 26, artwork: {
                            ControllerSkinArtworkPreview(descriptor: skin)
                        }, onSelect: use)
                            .background { SettingsCardBackground().clipShape(.rect(cornerRadius: 26)) }
                            .controllerAccessibilityActionTarget(id: "settings.virtual-pad.button-skin.\(skin.id)", label: name, action: use)
                            .id(skin.id)
                    }
                }
                .padding(16)
            }
            .onAppear { proxy.scrollTo(skinLibrary.selectedSkinID, anchor: .center) }
        }
        .navigationTitle(settings.localized(SettingsPane.virtualPadButtonSkin.title))
        .navigationBarTitleDisplayMode(.inline)
    }
}
