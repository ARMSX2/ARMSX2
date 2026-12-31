// MenuSoundsSettingsView.swift — menu sounds and audio packs
// SPDX-License-Identifier: GPL-3.0+

import Foundation
import SwiftUI
import UniformTypeIdentifiers

private struct AudioPackMessage: Identifiable {
    let id = UUID()
    let title: String
    let detail: String
}

private enum AudioFilePickerDestination {
    case pack
    case custom(MenuAudioPackManager.Sound)
}

struct MenuSoundsSettingsView: View {
    @State private var settings = SettingsStore.shared
    @State private var audioPack = MenuAudioPackManager.shared
    @Environment(\.menuControllerInputRouter) private var controllerInput
    @State private var isAudioFilePickerPresented = false
    @State private var audioFilePickerDestination: AudioFilePickerDestination?
    @State private var isRemoveConfirmationPresented = false
    @State private var audioPackMessage: AudioPackMessage?

#if ARMSX2_APP_STORE
    private static let sounds = MenuAudioPackManager.Sound.allCases.filter { $0 != .noJIT }
#else
    private static let sounds = MenuAudioPackManager.Sound.allCases
#endif

    var body: some View {
        SettingsForm(order: order) {
            audioPackSection
            interfaceAudioSection
        }
        .navigationTitle(settings.localized("Menu Sounds"))
        .navigationBarTitleDisplayMode(.inline)
        .filePicker(isPresented: $isAudioFilePickerPresented, types: audioFilePickerContentTypes, onComplete: handleAudioFileSelection)
        .controllerPrompt(
            settings.localized("Remove Audio Pack?"),
            isPresented: $isRemoveConfirmationPresented,
            message: settings.localized("The bundled default audio pack will be restored."),
            actions: [
                .cancel,
                .init(title: settings.localized("Remove Audio Pack"), isDestructive: true) {
                    removeAudioPack()
                },
            ]
        )
        .controllerPrompt(
            audioPackMessage?.title ?? "",
            isPresented: Binding(
                get: { audioPackMessage != nil },
                set: { if !$0 { audioPackMessage = nil } }
            ),
            message: settings.localized(audioPackMessage?.detail ?? ""),
            actions: [.ok]
        )
        .onChange(of: audioPackMessage?.id) { _, messageID in
            guard messageID != nil else { return }
            MenuAudioPackManager.shared.playEvent(.uiToast)
            controllerInput?.playTouchHaptics(.contextMenu)
        }
    }

    private var audioPackSection: some View {
        SettingsGroup("Audio Pack") {
            HStack(spacing: 10) {
                Button {
                    presentAudioFilePicker(.pack)
                } label: {
                    HStack {
                        Label(settings.localized(audioPackActionTitle), systemImage: "archivebox")
                        Spacer()
                        if audioPack.isWorking {
                            ProgressView()
                        }
                    }
                }
                .buttonStyle(.borderless)
                SettingsInfoButton(
                    title: audioPackActionTitle,
                    text: "The ZIP must contain background, navigation, select, switch_toggle_on, switch_toggle_off, return, stopping_game, context_menu, achievement_toast, ui_toast, tab_transition, launch_game, and no_jit. startup is optional and plays only when the imported pack provides it. Every file may be MP3 or WAV."
                )
            }
            .controllerAccessibilityActionTarget(
                id: "settings.audio.pack",
                label: settings.localized(audioPackActionTitle),
                activationFeedback: .silent
            ) {
                presentAudioFilePicker(.pack)
            }
            .listRowBackground(SettingsCardBackground(rowID: "settings.audio.pack"))
            .disabled(audioPack.isWorking)

            if let installedPackName = audioPack.installedPackName {
                LabeledContent(settings.localized("Installed")) {
                    Text(settings.localized(installedPackName))
                        .foregroundStyle(.secondary)
                        .lineLimit(1)
                }
#if ARMSX2_PS2_MODE
                .ps2Line(settings.localized("Installed"), installedPackName)
#endif

                if !audioPack.usesBundledDefault {
                    SettingsButton("Remove Audio Pack", id: "settings.audio.remove-pack", icon: "trash", role: .destructive) {
                        presentRemoveAudioPackConfirmation()
                    }
                    .disabled(audioPack.isWorking)
                }
            }
        }
    }

    private var interfaceAudioSection: some View {
        SettingsGroup("Interface Audio") {
            VStack(alignment: .leading, spacing: 8) {
                SettingsLabel("Menu Sound Volume", changed: audioPack.uiAudioVolume != 1,
                              value: volumeDescription(audioPack.uiAudioVolume))
                Slider(
                    value: Binding(
                        get: { audioPack.uiAudioVolume },
                        set: { audioPack.setUIAudioVolume($0) }
                    ),
                    in: 0...1,
                    step: 0.01
                )
                .accessibilityLabel(settings.localized("Menu Sound Volume"))
                .accessibilityValue(volumeDescription(audioPack.uiAudioVolume))
            }
            .controllerAccessibilityAdjustableTarget(
                id: "settings.audio.ui-volume", label: settings.localized("Menu Sound Volume"),
                value: volumeDescription(audioPack.uiAudioVolume),
                onActivate: { audioPack.preview(.navigation) },
                onIncrement: {
                    audioPack.setUIAudioVolume(
                        adjustedPercentage(audioPack.uiAudioVolume, direction: 1)
                    )
                },
                onDecrement: {
                    audioPack.setUIAudioVolume(
                        adjustedPercentage(audioPack.uiAudioVolume, direction: -1)
                    )
                }
            )
            .listRowBackground(SettingsCardBackground(rowID: "settings.audio.ui-volume"))

            SettingsToggle(
                "Custom Sounds", id: "settings.audio.custom",
                isOn: Binding(
                    get: { audioPack.customUIAudioEnabled },
                    set: { audioPack.setCustomUIAudioEnabled($0) }
                ),
                info: "Custom MP3 or WAV files replace individual sounds from the selected audio pack. Removing one restores the audio-pack version.",
                default: true
            )

            if audioPack.customUIAudioEnabled {
                ForEach(Self.sounds, id: \.self) { sound in
                    customSoundRow(sound)
                }
            }
        }
    }

    private func customSoundRow(_ sound: MenuAudioPackManager.Sound) -> some View {
        VStack(alignment: .leading, spacing: 4) {
            HStack(spacing: 0) {
                Text(settings.localized(sound.displayName))

                Spacer(minLength: 8)

                Button {
                    previewSound(sound)
                } label: {
                    Image(systemName: "play.fill")
                        .frame(minWidth: 44, minHeight: 44)
                        .contentShape(Rectangle())
                }
                .buttonStyle(.borderless)
                .controllerAccessibilityActionTarget(
                    id: Self.soundTarget(sound, "play"), label: soundText("Play %@", sound),
                    activationFeedback: .silent
                ) { previewSound(sound) }
                .disabled(!audioPack.hasSound(sound))
                .opacity(audioPack.hasSound(sound) ? 1 : 0.5)
                .accessibilityLabel(
                    soundText("Play %@", sound)
                )

                Button {
                    presentAudioFilePicker(.custom(sound))
                } label: {
                    Image(
                        systemName: audioPack.customSounds.contains(sound)
                            ? "doc.badge.arrow.up"
                            : "doc.badge.plus"
                    )
                    .frame(minWidth: 44, minHeight: 44)
                    .contentShape(Rectangle())
                }
                .buttonStyle(.borderless)
                .controllerAccessibilityActionTarget(
                    id: Self.soundTarget(sound, "choose"),
                    label: soundText("Choose %@ Audio", sound),
                    activationFeedback: .silent
                ) {
                    presentAudioFilePicker(.custom(sound))
                }
                .disabled(audioPack.isWorking)
                .accessibilityLabel(
                    soundText("Choose %@ Audio", sound)
                )

                Button(role: .destructive) {
                    confirmRemoval(of: sound)
                } label: {
                    Image(systemName: "trash")
                        .frame(minWidth: 44, minHeight: 44)
                        .contentShape(Rectangle())
                }
                .buttonStyle(.borderless)
                .controllerAccessibilityActionTarget(
                    id: Self.soundTarget(sound, "delete"), label: soundText("Delete %@ Audio", sound)
                ) { confirmRemoval(of: sound) }
                .disabled(
                    audioPack.isWorking || !audioPack.customSounds.contains(sound)
                )
                .opacity(audioPack.customSounds.contains(sound) ? 1 : 0.5)
                .accessibilityLabel(
                    soundText("Delete %@ Audio", sound)
                )
            }

            HStack(spacing: 10) {
                Image(systemName: "speaker.wave.1")
                    .foregroundStyle(.secondary)
                Slider(
                    value: Binding(
                        get: { audioPack.volume(for: sound) },
                        set: { audioPack.setVolume($0, for: sound) }
                    ),
                    in: 0...1,
                    step: 0.01
                )
                .accessibilityLabel(
                    soundText("%@ Volume", sound)
                )
                .accessibilityValue(
                    volumeDescription(audioPack.volume(for: sound))
                )
                Text(volumeDescription(audioPack.volume(for: sound)))
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .monospacedDigit()
                    .fixedSize()
                    .frame(minWidth: 42, alignment: .trailing)
            }
            .controllerAccessibilityAdjustableTarget(
                id: Self.soundTarget(sound, "volume"), label: soundText("%@ Volume", sound),
                value: volumeDescription(audioPack.volume(for: sound)),
                onActivate: { previewSound(sound) },
                onIncrement: {
                    audioPack.setVolume(
                        adjustedPercentage(
                            audioPack.volume(for: sound),
                            direction: 1
                        ),
                        for: sound
                    )
                },
                onDecrement: {
                    audioPack.setVolume(
                        adjustedPercentage(
                            audioPack.volume(for: sound),
                            direction: -1
                        ),
                        for: sound
                    )
                }
            )
        }
        .padding(.vertical, 2)
    }

    private static func soundTarget(_ sound: MenuAudioPackManager.Sound, _ action: String) -> String {
        "settings.audio.\(sound.name.rawValue).\(action)"
    }

    /// Includes lazy rows before they mount, with distinct IDs for every
    /// sound's play/file/delete/volume actions. Disabled actions are omitted.
    private var order: [String] {
        var order: [String] = []
        if !audioPack.isWorking {
            order.append("settings.audio.pack")
            if audioPack.installedPackName != nil, !audioPack.usesBundledDefault {
                order.append("settings.audio.remove-pack")
            }
        }
        order += ["settings.audio.ui-volume", "settings.audio.custom"]
        if audioPack.customUIAudioEnabled {
            for sound in Self.sounds {
                if audioPack.hasSound(sound) { order.append(Self.soundTarget(sound, "play")) }
                if !audioPack.isWorking {
                    order.append(Self.soundTarget(sound, "choose"))
                    if audioPack.customSounds.contains(sound) { order.append(Self.soundTarget(sound, "delete")) }
                }
                order.append(Self.soundTarget(sound, "volume"))
            }
        }
        return order
    }

    private var audioPackActionTitle: String {
        audioPack.hasInstalledPack ? "Replace Audio Pack" : "Choose Audio Pack"
    }

    private var audioFilePickerContentTypes: [UTType] {
        switch audioFilePickerDestination {
        case .pack:
            [.zip]
        case .custom:
            [.mp3, .wav]
        case nil:
            [.zip, .mp3, .wav]
        }
    }

    private func presentAudioFilePicker(_ destination: AudioFilePickerDestination) {
        guard !audioPack.isWorking else { return }
        MenuAudioPackManager.shared.playTouchContextMenu()
        controllerInput?.playTouchHaptics(.contextMenu)
        audioFilePickerDestination = destination
        isAudioFilePickerPresented = true
    }

    private func presentRemoveAudioPackConfirmation() {
        MenuAudioPackManager.shared.playEvent(.uiToast)
        controllerInput?.playTouchHaptics(.contextMenu)
        isRemoveConfirmationPresented = true
    }

    private func previewSound(_ sound: MenuAudioPackManager.Sound) {
        controllerInput?.playTouchHaptics(.activate)
        audioPack.preview(sound)
    }

    private func handleAudioFileSelection(_ result: Result<[URL], Error>) {
        let destination = audioFilePickerDestination
        audioFilePickerDestination = nil

        switch destination {
        case .pack:
            handleAudioPackSelection(result)
        case .custom(let sound):
            handleCustomSoundSelection(result, sound: sound)
        case nil:
            return
        }
    }

    private func handleAudioPackSelection(_ result: Result<[URL], Error>) {
        switch result {
        case .success(let urls):
            guard let url = urls.first else { return }
            Task { @MainActor in
                do {
                    try await audioPack.importPack(from: url)
                    audioPackMessage = AudioPackMessage(
                        title: settings.localized("Audio Pack Installed"),
                        detail: settings.localized("The UI audio pack is ready to use.")
                    )
                } catch {
                    audioPackMessage = AudioPackMessage(
                        title: settings.localized("Audio Pack Could Not Be Installed"),
                        detail: error.localizedDescription
                    )
                }
            }
        case .failure(let error):
            let cocoaError = error as NSError
            guard !(cocoaError.domain == NSCocoaErrorDomain
                    && cocoaError.code == CocoaError(.userCancelled).errorCode) else { return }
            audioPackMessage = AudioPackMessage(
                title: settings.localized("Audio Pack Could Not Be Installed"),
                detail: error.localizedDescription
            )
        }
    }

    private func handleCustomSoundSelection(
        _ result: Result<[URL], Error>,
        sound: MenuAudioPackManager.Sound
    ) {
        switch result {
        case .success(let urls):
            guard let url = urls.first else { return }
            Task { @MainActor in
                do {
                    try await audioPack.importCustomSound(from: url, for: sound)
                } catch {
                    audioPackMessage = AudioPackMessage(
                        title: settings.localized("UI Audio Could Not Be Imported"),
                        detail: error.localizedDescription
                    )
                }
            }
        case .failure(let error):
            let cocoaError = error as NSError
            guard !(cocoaError.domain == NSCocoaErrorDomain
                    && cocoaError.code == CocoaError(.userCancelled).errorCode) else { return }
            audioPackMessage = AudioPackMessage(
                title: settings.localized("UI Audio Could Not Be Imported"),
                detail: error.localizedDescription
            )
        }
    }

    private func confirmRemoval(of sound: MenuAudioPackManager.Sound) {
        ControllerPrompt.shared.ask(
            soundText("Delete your own sound for %@?", sound),
            message: settings.localized("The sound of the audio pack comes back in its place."),
            actions: [
                .cancel,
                .init(title: settings.localized("Delete"), isDestructive: true) { removeCustomSound(sound) },
            ]
        )
    }

    private func removeCustomSound(_ sound: MenuAudioPackManager.Sound) {
        Task { @MainActor in
            do {
                try await audioPack.removeCustomSound(sound)
            } catch {
                audioPackMessage = AudioPackMessage(
                    title: settings.localized("UI Audio Could Not Be Removed"),
                    detail: error.localizedDescription
                )
            }
        }
    }

    private func soundText(_ format: String, _ sound: MenuAudioPackManager.Sound) -> String {
        String(format: settings.localized(format), settings.localized(sound.displayName))
    }

    private func volumeDescription(_ volume: Double) -> String {
        "\(Int((volume * 100).rounded()))%"
    }

    /// Every 0...100% audio track moves by one percent on a tap. Sustained directional input
    /// inherits the shared repeat curve, increasing the number of one-percent steps without
    /// sacrificing precise single presses.
    private func adjustedPercentage(
        _ currentValue: Double,
        direction: Int
    ) -> Double {
        let stepCount: Int
        if controllerInput?.isRepeatingDirectionCommand == true {
            stepCount = max(
                1,
                Int((controllerInput?.directionalRepeatAcceleration ?? 1).rounded())
            )
        } else {
            stepCount = 1
        }
        let next = currentValue + Double(direction * stepCount) * 0.01
        return min(1, max(0, (next * 100).rounded() / 100))
    }

    private func removeAudioPack() {
        Task { @MainActor in
            do {
                try await audioPack.removeInstalledPack()
            } catch {
                audioPackMessage = AudioPackMessage(
                    title: settings.localized("Audio Pack Could Not Be Removed"),
                    detail: error.localizedDescription
                )
            }
        }
    }
}

private extension MenuAudioPackManager.Sound {
    var displayName: String {
        switch self {
        case .startup:
            return "Startup"
        case .background:
            return "Menu Music"
        case .pauseMusic:
            return "Pause Menu Music"
        case .navigation:
            return "Navigation"
        case .select:
            return "Choose"
        case .switchToggleOn:
            return "Switch On"
        case .switchToggleOff:
            return "Switch Off"
        case .return:
            return "Back"
        case .stoppingGame:
            return "Stopping Game"
        case .contextMenu:
            return "Opening a Menu"
        case .achievementToast:
            return "Achievement Message"
        case .uiToast:
            return "App Message"
        case .tabTransition:
            return "Changing Tabs"
        case .launchGame:
            return "Launch Game"
        case .noJIT:
#if ARMSX2_APP_STORE
            return ""
#else
            return "No JIT"
#endif
        }
    }
}
