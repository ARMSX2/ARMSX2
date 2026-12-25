// PS2ModeView.swift — PS2 Mode on the screen, with touch and the controller
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import MetalKit
import SwiftUI

struct PS2ModeView: View {
    let session: PS2Session
    let controllerInput: MenuControllerInputRouter
    let onExit: @MainActor () -> Void

    private struct Screen: Identifiable {
        let id = UUID()
        let content: PS2Screen
    }

    /// One of the app's own screens, open over PS2 Mode.
    @State private var screen: Screen?
    private struct File: Identifiable {
        let id = UUID()
        let request: PS2FileRequest
    }

    @State private var file: File?
    @State private var isRunning = false
    @State private var id = UUID()
    @State private var audioPack = MenuAudioPackManager.shared
    @State private var settings = SettingsStore.shared

    var body: some View {
        PS2MetalView(session: session, isRunning: isRunning)
            .ignoresSafeArea()
            .accessibilityElement()
            .accessibilityLabel(settings.localized("PS2 Mode"))
            .accessibilityAction(.escape, onExit)
            .onChange(of: audioPack.uiAudioVolume, initial: true) { _, volume in
                session.audio.volume = volume
            }
            .background { PS2SettingsHost(controller: session.controller) }
            .onChange(of: controllerInput.isMenuActive, initial: true) { _, active in
                capture(active && screen == nil)
            }
            .onChange(of: screen == nil) { _, isClosed in
                capture(isClosed && controllerInput.isMenuActive)
                session.controller.reload()
            }
            .fullScreenCover(item: $screen) { screen in
                screen.content(controllerInput) { self.screen = nil }
                    .presentationBackground(.clear)
                    .appStatusBarHidden()
            }
            .sheet(item: $file, onDismiss: { session.controller.isPadTaken = false }) { file in
                switch file.request {
                case .open(let types, let done):
                    ImportDocumentPicker(allowedContentTypes: types, allowsMultipleSelection: false, asCopy: !types.contains(.zip), neverCopies: types == [.folder]) { result in
                        self.file = nil
                        if case .success(let urls) = result, let url = urls.first { done(url) }
                    }
                case .game(let done):
                    ImportDocumentPicker(allowedContentTypes: [.data], allowsMultipleSelection: false, asCopy: false) { result in
                        self.file = nil
                        if case .success(let urls) = result, let url = urls.first { done(url) }
                    }
                case .save(let url): ExportDocumentPicker(file: ExportFile(url: url, isTemporary: false))
                }
            }
            .onChange(of: controllerInput.latestEvent) { _, event in
                guard let event, event.captureOwner == MenuControllerNavigationCaptureOwner.ps2Mode,
                      let button = PS2MenuButton(event.command), !session.controller.isPadTaken else { return }
                session.ui.isTouched = false
                session.press(button)
            }
            .onAppear {
                session.scene.onExit = onExit
                session.hearsPad = { [controllerInput, controller = session.controller] in
                    controllerInput.isMenuActive && !controller.isPadTaken
                        && controllerInput.frontmostManualNavigationCapture?.key == MenuControllerNavigationCaptureOwner.ps2Mode
                }
                session.menus.present = { screen = Screen(content: $0) }
                session.menus.askForFile = {
                    // The picker takes touch only; the list under it must not move.
                    session.controller.isPadTaken = true
                    file = File(request: $0)
                }
                run(UIApplication.shared.applicationState == .active)
                // Again, as the in-game menu or the Browser may have let go of it since.
                capture(controllerInput.isMenuActive && screen == nil)
                // The library under PS2 Mode may never have been on screen to read its games.
                guard AppState.shared.currentScreen != .playing else { return }
                GameLibraryModel.shared.restoreCachedGamesIfNeeded()
                GameLibraryModel.shared.loadGames()
            }
            .onDisappear {
                if session.viewer == nil || session.viewer == id { capture(false) }
                run(false)
            }
            .onReceive(NotificationCenter.default.publisher(for: UIApplication.didBecomeActiveNotification)) { _ in
                run(true)
            }
            .onReceive(NotificationCenter.default.publisher(for: UIApplication.willResignActiveNotification)) { _ in
                run(false)
            }
            .onReceive(NotificationCenter.default.publisher(for: .ARMSX2iOSVMDidShutdown)) { _ in
                // A game's sound gives the audio session back only now; the app claims it first.
                Task { if isRunning { run(true) } }
            }
#if targetEnvironment(simulator)
            .task {
                if ProcessInfo.processInfo.environment["ARMSX2_PS2_CHECK"] != nil {
                    await PS2SettingsHost.checkAll(session.controller)
                }
                await walk()
            }
#endif
    }

    private func run(_ running: Bool) {
        isRunning = running
        session.setRunning(running, in: id)
    }

    private func capture(_ captured: Bool) {
        controllerInput.setNavigationCaptured(captured, owner: MenuControllerNavigationCaptureOwner.ps2Mode, priority: 100)
    }

#if targetEnvironment(simulator)
    /// Presses buttons through the app's controller router at set times, for checking without a
    /// controller: ARMSX2_PS2_WALK="10 down, 11 cross, 12 circle". ARMSX2_PS2_GAME_WALK does so
    /// each time the menu over a game opens. "island-left", "island-right" and "portrait" turn the
    /// screen, and "tap=600x200" is a finger there, in the screen's points.
    private func walk() async {
        let environment = ProcessInfo.processInfo.environment
        if let steps = environment["ARMSX2_PS2_PICTURES"], let folder = environment["ARMSX2_PS2_PICTURES_TO"] {
            let size = (environment["ARMSX2_PS2_PICTURES_SIZE"] ?? "").split(separator: "x").compactMap { Int($0) }
            return await session.drawPictures(steps, to: URL(fileURLWithPath: folder), width: size.first ?? 1440, height: size.last ?? 1080)
        }
        let isOverGame = AppState.shared.currentScreen == .playing
        guard isOverGame || session.controller.levels.isEmpty,
              let steps = ProcessInfo.processInfo.environment[isOverGame ? "ARMSX2_PS2_GAME_WALK" : "ARMSX2_PS2_WALK"] else { return }
        let start = ContinuousClock.now
        for step in steps.split(separator: ",") {
            let parts = step.split(separator: " ")
            let commands: [Substring: MenuControllerCommand] = [
                "up": .up, "down": .down, "left": .left, "right": .right,
                "l1": .previousTab, "r1": .nextTab, "cross": .activate, "circle": .back, "triangle": .toggleFavorite, "square": .showContextMenu,
            ]
            let turns: [Substring: UIInterfaceOrientationMask] = ["portrait": .portrait, "island-left": .landscapeRight, "island-right": .landscapeLeft]
            let finger = parts.last?.hasPrefix("tap=") == true ? parts[1].dropFirst(4).split(separator: "x").compactMap { Float($0) } : []
            guard parts.count == 2, let at = Double(parts[0]),
                  parts[1] == "start" || commands[parts[1]] != nil || turns[parts[1]] != nil || finger.count == 2 else { continue }
            try? await Task.sleep(until: start + .seconds(at))
            guard !Task.isCancelled else { return }
            ps2ModeLog("walk: \(parts[1]) at \(at) s")
            let window = UIApplication.shared.appWindowScene
            if let turn = turns[parts[1]] {
                window?.requestGeometryUpdate(.iOS(interfaceOrientations: turn)) { ps2ModeLog("walk: not turned, \($0)") }
            } else if finger.count == 2, let size = window?.windows.first?.bounds.size {
                session.touch([finger[0], finger[1]], in: [Float(size.width), Float(size.height)])
            } else if let command = commands[parts[1]] { controllerInput.emit(command) } else if session.hearsPad() { session.press(.start) }
        }
    }
#endif
}

private extension PS2MenuButton {
    init?(_ command: MenuControllerCommand) {
        switch command {
        case .up, .upLeft, .upRight: self = .up
        case .down, .downLeft, .downRight: self = .down
        case .left: self = .left
        case .right: self = .right
        case .activate: self = .cross
        case .back: self = .circle
        case .toggleFavorite: self = .triangle
        case .showContextMenu: self = .square
        case .previousTab: self = .l1
        case .nextTab: self = .r1
        }
    }
}

private struct PS2MetalView: UIViewRepresentable {
    let session: PS2Session
    let isRunning: Bool

    func makeUIView(context: Context) -> PS2TouchView {
        let view = PS2TouchView(session)
        view.delegate = session
        return view
    }

    func updateUIView(_ view: PS2TouchView, context: Context) {
        view.isPaused = !isRunning
    }
}

/// A tap presses what it lands on; a drag steps a row for every 40 of the frame's pixels.
private final class PS2TouchView: MTKView {
    private let session: PS2Session
    private var stepped: Float = 0
    private var drawn = SIMD2<Float>.zero

    init(_ session: PS2Session) {
        self.session = session
        super.init(frame: .zero, device: session.renderer.device)
        colorPixelFormat = PS2Renderer.pixelFormat
        preferredFramesPerSecond = 60
        backgroundColor = .black
        // While the screen turns, the picture would be squeezed from the old shape into the new.
        layer.contentsGravity = .center
        isMultipleTouchEnabled = false
        addGestureRecognizer(UITapGestureRecognizer(target: self, action: #selector(tapped)))
        addGestureRecognizer(UIPanGestureRecognizer(target: self, action: #selector(dragged)))
        addGestureRecognizer(UILongPressGestureRecognizer(target: self, action: #selector(held)))
    }

    required init(coder: NSCoder) { fatalError("init(coder:) is not used") }

    @objc private func tapped(_ tap: UITapGestureRecognizer) {
        let point = tap.location(in: self)
        session.touch([Float(point.x), Float(point.y)], in: [Float(bounds.width), Float(bounds.height)])
    }

    @objc private func held(_ press: UILongPressGestureRecognizer) {
        guard press.state == .began else { return }
        let point = press.location(in: self)
        session.touch([Float(point.x), Float(point.y)], in: [Float(bounds.width), Float(bounds.height)], holds: true)
    }

    @objc private func dragged(_ pan: UIPanGestureRecognizer) {
        if pan.state == .began { (stepped, drawn) = (0, .zero) }
        let by = pan.translation(in: self)
        if !session.controller.levels.isEmpty {
            let share = SIMD2(Float(by.x / max(bounds.width, 1)), Float(by.y / max(bounds.height, 1)))
            session.drag(share - drawn, begins: pan.state == .began)
            drawn = share
            return
        }
        let moved = session.renderer.frameSize([0, Float(by.y / max(bounds.height, 1))]).y
        while abs(moved - stepped) >= 40 {
            session.press(moved > stepped ? .down : .up)
            stepped += moved > stepped ? 40 : -40
        }
    }
}
#endif
