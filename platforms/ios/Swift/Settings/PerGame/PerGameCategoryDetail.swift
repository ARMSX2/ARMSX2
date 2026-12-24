// PerGameCategoryDetail.swift — the settings page of one per-game category
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct PerGameCategoryDetail: View {
    let category: PerGameSettingsCategory
    let draft: PerGameSettingsDraft
    @Bindable var controller: PerGameSettingsControllerCoordinator
    @Binding var showPadLayoutEditor: Bool
    @Binding var showCheatsManager: Bool
    @Binding var shaderPresetRequest: ShaderPresetBrowserRequest?

    var body: some View {
        switch category {
        case .general:
            GeneralTab(draft: draft, showResetAllConfirmation: $controller.showResetAllConfirmation)
        case .graphics:
            GraphicsTab(draft: draft) {
                shaderPresetRequest = ShaderPresetBrowserRequest()
            }
        case .textures:
            TexturesTab(draft: draft, controllerTargets: $controller.textureControllerTargets)
        case .framePacing:
            FramePacingTab(draft: draft, showResetConfirmation: $controller.showFramePacingResetConfirmation)
        case .audio: AudioTab(draft: draft)
        case .cpu: CPUTab(draft: draft)
        // The same page as in Settings: these controls are for all games.
        case .gameController: GamepadSettingsView(presentsLinkedPanesModally: true, kindCount: $controller.gamepadKindCount)
        case .pad: PadTab(draft: draft, showPadLayoutEditor: $showPadLayoutEditor)
        case .fixes: FixesTab(draft: draft)
        case .cheats: CheatsTab(draft: draft, showCheatsManager: $showCheatsManager)
        case .retroAchievements: RetroAchievementsTab(draft: draft)
        }
    }
}
