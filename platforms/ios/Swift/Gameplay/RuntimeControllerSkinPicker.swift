// RuntimeControllerSkinPicker.swift — the pause menu's per-game controller skin picker
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct RuntimeControllerSkinPicker: View {
    let serial: String
    let identity: PadLayoutGameIdentity?
    let currentSkinID: String
    let gameName: String?
    let controllerInput: MenuControllerInputRouter?
    let feedback: GameplayFeedback
    let onApplied: (VPadSkinDescriptor) -> Void
    let onDismiss: (Bool) -> Void

    @State private var settings = SettingsStore.shared
    @State private var layoutPresets = PadLayoutPresetStore.shared
    @State private var skinLibrary = VPadSkinLibraryStore.shared
    @State private var runtimeControllerSkinProposals: [AutomaticCustomSkinProposal]
    @State private var runtimeControllerSkinSelectionIndex: Int
    @State private var runtimeControllerSkinSetsLayout: Bool
    @State private var runtimeControllerSkinCatalogTask: Task<Void, Never>?

    init(
        serial: String,
        identity: PadLayoutGameIdentity?,
        currentSkinID: String,
        gameName: String?,
        controllerInput: MenuControllerInputRouter?,
        feedback: GameplayFeedback,
        onApplied: @escaping (VPadSkinDescriptor) -> Void,
        onDismiss: @escaping (Bool) -> Void
    ) {
        self.serial = serial
        self.identity = identity
        self.currentSkinID = currentSkinID
        self.gameName = gameName
        self.controllerInput = controllerInput
        self.feedback = feedback
        self.onApplied = onApplied
        self.onDismiss = onDismiss
        // The view opens this only when the list is not empty, so the first frame has a skin.
        let proposals = AutomaticCustomSkinManager.shared.installedProposals(forSerial: serial)
        let index = proposals.firstIndex { $0.skinID == currentSkinID } ?? 0
        _runtimeControllerSkinProposals = State(initialValue: proposals)
        _runtimeControllerSkinSelectionIndex = State(initialValue: index)
        _runtimeControllerSkinSetsLayout = State(initialValue: proposals.indices.contains(index) && proposals[index].shouldApplyCustomLayout)
    }

    var body: some View {
        SkinPickerPanel(
            controllerInput: controllerInput,
            gameName: gameName.map { ($0 as NSString).deletingPathExtension } ?? settings.localized("Current Game"),
            proposals: runtimeControllerSkinProposals,
            selection: $runtimeControllerSkinSelectionIndex,
            setsLayout: $runtimeControllerSkinSetsLayout,
            onApply: applyRuntimeControllerSkinSelection,
            onCancel: { dismissRuntimeControllerSkinPicker(playsSound: false) },
            onDismiss: { dismissRuntimeControllerSkinPicker(playsSound: true) }
        )
        .onAppear { refreshCatalogProposals() }
        .onDisappear { runtimeControllerSkinCatalogTask?.cancel() }
    }

    private var selectedRuntimeControllerSkinProposal:
        AutomaticCustomSkinProposal? {
        guard runtimeControllerSkinProposals.indices.contains(
            runtimeControllerSkinSelectionIndex
        ) else {
            return nil
        }
        return runtimeControllerSkinProposals[
            runtimeControllerSkinSelectionIndex
        ]
    }

    private func refreshCatalogProposals() {
        runtimeControllerSkinCatalogTask?.cancel()
        runtimeControllerSkinCatalogTask = Task { @MainActor in
            let refreshed = await AutomaticCustomSkinManager.shared
                .catalogProposals(forSerial: serial)
            guard !Task.isCancelled,
                  !refreshed.isEmpty else { return }
            let selectedSkinID = selectedRuntimeControllerSkinProposal?.skinID
            runtimeControllerSkinProposals = refreshed
            runtimeControllerSkinSelectionIndex = selectedSkinID.flatMap {
                selectedID in
                refreshed.firstIndex { $0.skinID == selectedID }
            } ?? 0
            runtimeControllerSkinCatalogTask = nil
        }
    }

    private func applyRuntimeControllerSkinSelection() {
        guard let picked = selectedRuntimeControllerSkinProposal,
              picked.isCatalogListing else {
            applyRuntimeControllerSkin(selectedRuntimeControllerSkinProposal)
            return
        }
        // A listed catalog skin downloads now that it is picked.
        runtimeControllerSkinCatalogTask?.cancel()
        runtimeControllerSkinCatalogTask = Task { @MainActor in
            let installed = await AutomaticCustomSkinManager.shared
                .installIfNeeded(picked)
            guard !Task.isCancelled else { return }
            applyRuntimeControllerSkin(installed ?? picked)
        }
    }

    private func applyRuntimeControllerSkin(_ proposal: AutomaticCustomSkinProposal?) {
        guard let proposal,
              let descriptor = skinLibrary.descriptor(id: proposal.skinID)
        else {
            feedback.presentImportantStatusMessage(
                settings.localized("The selected controller skin is unavailable.")
            )
            return
        }

        if runtimeControllerSkinSetsLayout,
           let layoutPresetID = proposal.layoutPresetID {
            if let identity {
                layoutPresets.setPreset(layoutPresetID, for: identity)
            }
            if !serial.isEmpty {
                layoutPresets.setAutomaticAssignment(
                    skinID: descriptor.id,
                    layoutPresetID: layoutPresetID,
                    forSerial: serial,
                    using: skinLibrary
                )
            }
        }

        onApplied(descriptor)
        feedback.presentStatusMessage(
            "\(settings.localized("Controller Skin")): "
                + settings.localized(descriptor.displayName)
        )
        dismissRuntimeControllerSkinPicker(playsSound: false)
    }

    private func dismissRuntimeControllerSkinPicker(playsSound: Bool) {
        releaseControllerSkinPresentationResources()
        onDismiss(playsSound)
    }

    @MainActor
    private func releaseControllerSkinPresentationResources() {
        runtimeControllerSkinCatalogTask?.cancel()
        runtimeControllerSkinCatalogTask = nil
        runtimeControllerSkinProposals.removeAll(keepingCapacity: false)
        runtimeControllerSkinSelectionIndex = 0
        runtimeControllerSkinSetsLayout = false
    }
}
