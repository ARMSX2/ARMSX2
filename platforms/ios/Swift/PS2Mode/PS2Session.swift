// PS2Session.swift — one run of PS2 Mode: its clock, rooms, frames and sounds
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import MetalKit

/// Everything PS2 Mode holds from its boot until it is left. It outlives the view, so a game played
/// in between comes back to where it was started, not to the boot.
@MainActor
final class PS2Session: NSObject, MTKViewDelegate {
    let audio: PS2Audio
    let renderer: PS2Renderer
    let scene: PS2Scene
    let controller = PS2Controller()
    let ui: PS2Ui
    let menus: PS2Menus
    private let bios: PS2Bios
    /// System Configuration's room, made for the screen's size and sharpness.
    private var stage: (made: SIMD3<Float>, room: PS2Stage)?
    private let browserRoom: PS2CardStage
    private let cdStage: PS2CdStage
    /// Seconds shown since the boot began.
    private var time: Double = 0
    private var last: CFTimeInterval?
    private var bootMusicIsDue = true
    /// How many times sharper than the console the scene is drawn.
    private var scale: Float = 0
    private var lateFrames = 0
    private(set) var frames = 0
    /// Set while a script draws into files on a clock of its own.
    private var drawsPictures = false
    /// The frame the open screen came from the main menu.
    private var enteredAt: Float = 0
    private var openRoot: String?
    private var readSecond = 0
    /// The view that shows PS2 Mode now: the menu's and the game's can overlap as one replaces the other.
    private(set) var viewer: UUID?
    /// The menu over a paused game, and the lists that were open before the game.
    private var game: PS2InGame?
    private var kept: [PS2Controller.Level] = []
    /// Where the menu over a game was left, list by list, to open there again in that game.
    private var place: (game: String?, path: [(key: String, item: String?)]) = (nil, [])
    private var restoring: Task<Void, Error>?
    private var isResuming = false
    /// Whether the menus take the controller now. Its Start is read here, as the app's own menus never pass it on.
    var hearsPad: @MainActor () -> Bool = { false }
    /// Held from before the menus came up, it is not a press for them.
    private var startIsDown = true
    /// Over a game Start counts once it is let go, or the game would get the same press.
    private var startResumes = false
    /// The last icon's light, which a room keeps over an item with none.
    private var iconLight: SIMD3<Float>?
    /// The page whose icon's colours are behind it, and how far they have come up.
    private var backdrop: (page: String, shown: Float) = ("", 0)

    /// Nil when the BIOS has no menu to read.
    init?(_ bios: PS2Bios) {
        guard let device = MTLCreateSystemDefaultDevice(), let renderer = PS2Renderer(device: device),
              let scene = PS2Scene(renderer, bios, history: PS2History.saved().entries) else { return nil }
        (self.bios, self.renderer, self.scene) = (bios, renderer, scene)
        browserRoom = PS2CardStage(renderer, bios)
        cdStage = PS2CdStage(renderer, bios)
        audio = PS2Audio(bios: bios)
        let art = PS2Covers(renderer, bios)
        ui = PS2Ui(renderer, bios, scene.words, controller, art)
        menus = PS2Menus(controller, art, ui)
        super.init()
        scene.onSound = { [weak self] sound in
            switch sound {
            case .step: self?.play(.step)
            case .enter: self?.play(.enter)
            case .back: self?.play(.back)
            }
        }
        scene.onOpen = { [weak self] in self?.open($0) }
        controller.onSound = { [weak self] in self?.play($0) }
        ui.onButton = { [weak self] in self?.press($0) }
        audio.musicVolume = PS2Choices.musicVolume / 100
        menus.onMusic = { [weak self] in
            self?.audio.musicVolume = PS2Choices.musicVolume / 100
            if !PS2Choices.playsMusic { self?.audio.hushTheme() }
        }
    }

    deinit { ps2ModeLog("session let go") }

    private func play(_ sound: PS2Controller.Sound) {
        let effect: PS2Audio.Effect = switch sound {
        case .step: .step
        case .sideways: .sideways
        case .enter: .enter
        case .back: .back
        case .error: .error
        case .openCard: .card
        case .panelOpen: .open
        case .panelClose: .close
        }
        audio.play(effect, for: "\(sound)")
    }

    private func open(_ opening: PS2Scene.Opening) {
        switch opening {
        case .browser: controller.push(menus.browser(), sound: nil)
        case .systemConfiguration: controller.push(menus.systemConfiguration())
        case .version: controller.push(menus.version())
        }
    }

    // MARK: The menu over a game

    func enterGame(_ menu: PS2InGame) {
        guard game == nil else { return }
        controller.dropPanels()
        // A game started from outside over a CD or a video, which must not play on behind it.
        if menus.cd.isOpen || menus.dvd.isOpen { controller.close(to: 1) }
        (kept, controller.levels, game) = (controller.levels, [], menu)
        controller.push(menu.menu(controller, menus), sound: .panelOpen)
        let running = ARMSX2Bridge.currentGameISOName(), path = place.game == running ? place.path : []
        place.game = running
        restore(path)
    }

    /// Opens the lists of `path` again, only as deep as they still go. A settings page and
    /// the save states have their rows a moment after they open.
    private func restore(_ path: [(key: String, item: String?)]) {
        var depth = 0
        /// False while the rows of the last list are still to come.
        func goOn() -> Bool {
            while path.indices.contains(depth), controller.levels.count == depth + 1 {
                let level = controller.levels[depth], step = path[depth]
                guard level.node.key == step.key else { return true }
                guard let index = level.children.firstIndex(where: { $0.key == step.item }) else { return step.item == nil }
                level.focus = index
                depth += 1
                guard path.indices.contains(depth), let next = level.focused, next.key == path[depth].key,
                      controller.push(next, sound: nil) else { return true }
            }
            return true
        }
        restoring?.cancel()
        guard !goOn() else { return }
        restoring = Task {
            for _ in 0..<30 {
                try await Task.sleep(for: .milliseconds(16))
                if goOn() { return }
            }
        }
    }

    func leaveGame() {
        guard game != nil else { return }
        restoring?.cancel()
        // A sheet that went with the game tells nothing of its closing.
        controller.isPadTaken = false
        controller.closeAll()
        (controller.levels, kept, game) = (kept, [], nil)
    }

    // MARK: The controller and touch

    func press(_ button: PS2MenuButton) {
        restoring?.cancel()
        guard !controller.levels.isEmpty || controller.isBusy else { return scene.press(button) }
        if controller.layout == .dvd, !controller.isBusy { return menus.dvd.press(button) }
        if controller.layout == .dvdSetup, !controller.isBusy, button == .left || button == .right {
            return menus.dvd.turn(to: menus.dvd.page + (button == .left ? -1 : 1))
        }
        switch button {
        case .up: controller.move(0, -1, columns: ui.columns)
        case .down: controller.move(0, 1, columns: ui.columns)
        case .left: controller.move(-1, 0, columns: ui.columns)
        case .right: controller.move(1, 0, columns: ui.columns)
        case .cross: controller.confirm()
        case .circle:
            if ui.showsDetails, !controller.isBusy {
                ui.showsDetails = false
                play(.back)
            } else {
                _ = controller.back()
            }
        case .triangle: controller.openOptions()
        case .square:
            if let keyboard = controller.keyboard {
                _ = keyboard.erase()
                play(.step)
            } else if !controller.isBusy, controller.levels.last?.focused?.details != nil {
                ui.showsDetails.toggle()
                play(ui.showsDetails ? .panelOpen : .panelClose)
            }
        case .l1, .r1:
            let by = button == .l1 ? -1 : 1
            switch controller.layout {
            case .cd?, .cdPlay?: if !controller.isBusy { menus.cd.step(by) }
            case .dvdSetup?: menus.dvd.turn(to: menus.dvd.page + by)
            default: menus.turn(to: ui.tab + by)
            }
        case .start:
            if controller.layout == .cd || controller.layout == .cdPlay {
                if !controller.isBusy { menus.cd.start() }
            } else {
                game?.resume()
            }
        }
    }

    /// A finger on the view, in its own points.
    func touch(_ point: SIMD2<Float>, in size: SIMD2<Float>, holds: Bool = false) {
        ui.isTouched = true
        guard !controller.levels.isEmpty || controller.isBusy else { return scene.tap(point, in: size) }
        let p = renderer.framePoint(point / size)
        if holds { ui.hold(p) } else { ui.tap(p) }
    }

    /// A finger drawn across the view, by a share of its size.
    func drag(_ share: SIMD2<Float>, begins: Bool) {
        ui.isTouched = true
        ui.drag(renderer.frameSize(share), begins: begins)
    }

    // MARK: Frames

    /// Runs the clock and the sounds, or holds both while the app is in the background.
    func setRunning(_ running: Bool, in view: UUID) {
        guard running || viewer == view else { return }
        viewer = running ? view : nil
        (last, startIsDown, startResumes) = (nil, true, false)
        if running, MenuAudioPackManager.shared.prepareAudioSessionIfNeeded() {
            audio.resume()
        } else {
            audio.pause()
        }
        menus.cd.player.setRunning(running)
        menus.dvd.setRunning(running)
        if running { controller.reload() }
        ps2ModeLog("\(running ? "running" : "held"), \(frames) frames drawn")
    }

    func mtkView(_ view: MTKView, drawableSizeWillChange size: CGSize) {}

    func draw(in view: MTKView) {
        // The view itself stops a frame after it is told to.
        guard viewer != nil, !drawsPictures, let drawable = view.currentDrawable else { return }
        let now = CACurrentMediaTime(), step = last.map { now - $0 } ?? 0
        last = now
        time += min(step, 0.25)
        readStart()
        let showsGame = game != nil && PS2Choices.isTransparentInGame
        if view.isOpaque == showsGame { (view.isOpaque, view.backgroundColor) = (!showsGame, showsGame ? .clear : .black) }
        sounds()
        if scale == 0 {
            let short = Float(min(drawable.texture.width, drawable.texture.height))
            scale = min(max((short / 180).rounded(.down) / 2, 1), 3)
        }
        // Frames late for most of a second bring the sharpness down a step, so a slower GPU keeps pace.
        lateFrames = step > 1.5 / 60 ? lateFrames + 1 : max(0, lateFrames - 1)
        if lateFrames > 45, scale > 1 {
            scale -= 0.5
            lateFrames = 0
            ps2ModeLog("drawn at \(scale)x to keep pace")
        }
        guard renderer.begin() else { return }
        draw(onto: drawable.texture)
        _ = renderer.commit(presenting: drawable)
        frames += 1
    }

    private func draw(onto screen: MTLTexture) {
        let seconds = Float(time), f = seconds * PS2Scene.fields
        // A film has a shape of its own.
        let shape = controller.layout == .dvd ? .full : PS2Choices.shape
        scene.isStill = UIAccessibility.isReduceMotionEnabled
        guard scene.prepare([Float(screen.width), Float(screen.height)], scale, shape) else { return }
        controller.frame = f
        ui.begin(f)
        // What a list shows may change under it: the library filling, a setting set elsewhere.
        if Int(seconds) != readSecond {
            readSecond = Int(seconds)
            if !controller.isBusy { controller.reload() }
        }
        if let game {
            let isTransparent = PS2Choices.isTransparentInGame
            renderer.bindScreen(screen, clear: true, alpha: isTransparent ? 0 : 1, depth: true)
            if !isTransparent, let level = controller.levels.last {
                room(level)
                renderer.strips()
            }
            ui.page()
            ui.overlays()
            if !controller.levels.isEmpty { place.path = controller.levels.map { ($0.node.key, $0.focused?.key) } }
            // Circle on its first list goes back to the game, once.
            if controller.levels.isEmpty, !isResuming { game.resume() }
            isResuming = controller.levels.isEmpty
            return
        }
        let root = controller.levels.first?.node.key
        if root != openRoot {
            if openRoot == PS2Controller.browser { scene.arrive() }
            (openRoot, enteredAt) = (root, f)
        }
        // A grid and a page about one thing stand in the Browser's room, wherever they were opened.
        let isInRoom = [.grid, .detail, .info].contains(controller.layout)
        switch root {
        case PS2Controller.systemConfiguration? where !isInRoom: systemConfiguration(f, onto: screen)
        case PS2Controller.browser?, PS2Controller.systemConfiguration?: browser(f, onto: screen)
        default:
            scene.draw(sceneClock.seconds, timeOfDay: sceneClock.timeOfDay, scale: scale, onto: screen, showsMenu: root == nil)
            if root != nil { ui.page(shown: min((f - enteredAt) / 10, 1)) }
        }
        ui.overlays()
    }

    private func systemConfiguration(_ f: Float, onto screen: MTLTexture) {
        var entered = f - enteredAt
        if let leaving = controller.leavingSince {
            entered = min(leaving - enteredAt, 89) - (f - leaving)
            // Past 0 the room is gone and the menu's tunnel fades in its place.
            if entered <= -30 { controller.finishLeaving() }
        }
        let level = controller.levels.last, made = SIMD3(renderer.width, renderer.height, scale)
        if stage?.made != made { stage = PS2Stage(renderer, bios).map { (made, $0) } }
        guard let stage = stage?.room else { return }
        stage.draw(f, isStill: scene.isStill, entered: entered, focus: level?.focus ?? 0, count: max(level?.children.count ?? 1, 1), date: PS2Clock.now) { intoCopy in
            // The glass holds the orbs brighter than the room does.
            scene.orbs(sceneClock.seconds * PS2Scene.fields, sceneClock.timeOfDay, glowAlpha: intoCopy ? 128 : 60)
        }
        renderer.bindScreen(screen, clear: true)
        renderer.fill(SIMD4(repeating: 128))
        renderer.flush(stage.frame.image, .opaque)
        renderer.strips(to: 52)
        if level?.folder.layout != .list { ui.shade(0.35) }
        ui.page(shown: PS2Stage.textShown(entered))
    }

    private func browser(_ f: Float, onto screen: MTLTexture) {
        let entered = f - enteredAt, leaving = controller.leavingSince.map { f - $0 }
        if let leaving, leaving >= PS2CardStage.leaveFrames {
            controller.finishLeaving()
        }
        menus.dvd.advance(renderer, screen)
        renderer.bindScreen(screen, clear: true, depth: true)
        guard let level = controller.levels.last else { return }
        switch level.folder.layout {
        case .dvd: return ui.dvd(menus.dvd, onto: screen)
        case .dvdSetup: return ui.dvdSetup(menus.dvd)
        case .cd, .cdPlay:
            light(nil)
            return ui.cd(menus.cd, cdStage, browserRoom)
        default: break
        }
        room(level)
        let isGrid = level.folder.layout == .grid && !ui.isSettingsTab
        if isGrid {
            cards(level, f)
        } else if level.folder.layout == .detail, case .card? = level.node.art, level.focused?.art == nil {
            browserRoom.cards(at: [[160, 236]], size: 1.9, chosen: nil, flight: nil)
            browserRoom.haze(flight: nil, veil: ui.veil)
            browserRoom.wash(pageShade.corners, pageShade.alpha * ui.veil)
        }
        renderer.strips()
        ui.page()
        if isGrid, controller.cardFlight == nil, let place = ui.gridFocus() {
            browserRoom.orb(at: place, shown: entered, leaving: leaving, alpha: 1 - ui.veil)
        }
        if openRoot == PS2Controller.browser { browserRoom.dark(entered: entered, leaving: leaving) }
    }

    /// The Browser's room in its colour, and under a page about one thing what that stands on: its icon's
    /// own colours, or the room dimmed.
    private func room(_ level: PS2Controller.Level) {
        let isPage = [.detail, .info].contains(level.folder.layout)
        let sys = ui.art.sys(of: isPage ? level.node.art : level.focused?.art)
        light(sys)
        browserRoom.room()
        guard isPage else { return }
        if level.folder.layout == .info {
            if let sys { browserRoom.wash(sys.background, sys.backgroundAlpha) }
            return
        }
        browserRoom.wash(pageShade.corners, pageShade.alpha)
        guard PS2Choices.browserColor == .standard, let sys else { return backdrop = (level.node.key, 0) }
        // There from the first frame when it is known by then, else eased in.
        backdrop = (level.node.key, backdrop.page == level.node.key ? min(backdrop.shown + ui.step / 24, 1) : 1)
        browserRoom.wash(sys.backdrop, backdrop.shown)
    }

    /// The console's deep blue over its own grey, or plain dark over a colour of the player's.
    private var pageShade: (corners: [SIMD3<Float>], alpha: Float) {
        PS2Choices.browserColor == .standard ? (.init(repeating: [20, 20, 110], count: 4), 0.72) : (.init(repeating: .zero, count: 4), 0.55)
    }

    private func light(_ sys: PS2IconSys?) {
        var wanted = SIMD3<Float>.one
        switch PS2Choices.browserColor {
        case .standard: break
        case .dynamic:
            iconLight = sys?.light ?? iconLight
            wanted = iconLight ?? .one
        case .cycle:
            // Every hue in 40 seconds.
            let hue = Float((time / 40).truncatingRemainder(dividingBy: 1)) * 6
            let pure = simd_clamp(SIMD3(abs(hue - 3) - 1, 2 - abs(hue - 2), 2 - abs(hue - 4)), .zero, .one)
            return browserRoom.light = 1 - 0.55 * (1 - pure)
        case .custom: wanted = SIMD3(PS2Choices.customColor.map { Float($0) / 255 })
        }
        // Eased over in about 0.4 seconds.
        browserRoom.light += (wanted - browserRoom.light) * (1 - exp(-ui.step / 8))
    }

    private func readStart() {
        let isDown = PS2Controls.pad?.buttonMenu.isPressed == true
        defer { startIsDown = isDown }
        if isDown, !startIsDown, hearsPad() {
            if game == nil { press(.start) } else { startResumes = true }
        } else if !isDown, startResumes {
            startResumes = false
            if hearsPad() { press(.start) }
        }
    }

    /// The memory cards stand in the room itself, and fly from it.
    private func cards(_ level: PS2Controller.Level, _ f: Float) {
        let shape = ui.gridShape(level)
        let places = level.children.indices.compactMap { index -> SIMD2<Float>? in
            if case .card? = level.children[index].art { shape.centre(index) } else { nil }
        }
        var flight: (frames: Float, opening: Bool)?
        if let current = controller.cardFlight {
            // Reduce Motion goes straight to where the flight ends.
            let frames = scene.isStill ? .infinity : f - current.since
            if frames >= (current.opening ? PS2CardStage.openFrames : PS2CardStage.closeFrames) {
                controller.finishCardFlight()
                if scene.isStill, current.opening { return }
            }
            flight = (frames, current.opening)
        }
        if !places.isEmpty {
            browserRoom.cards(at: places, size: shape.discs != nil ? 0.77 : shape.isOneRow ? 1 : 150.0 / 186, chosen: controller.cardFlight?.index, flight: flight)
            browserRoom.haze(flight: flight, veil: ui.veil)
        }
    }

    private func sounds() {
        if bootMusicIsDue, time >= Double(PS2Scene.fogIn) {
            // Never started late: the music is cut to the picture.
            bootMusicIsDue = time <= Double(PS2Scene.fogIn) + 1 && !audio.playBoot()
        }
        guard !menus.cd.isOpen, !menus.dvd.isOpen else { return audio.hushTheme() }
        guard game != nil || time >= Double(PS2Scene.menuFrame / PS2Scene.fields), PS2Choices.playsMusic else { return }
        // The music goes as the Browser is left, and starts again with the main menu.
        if controller.leavingSince != nil, controller.levels.first?.node.key == PS2Controller.browser {
            audio.hushTheme()
        } else {
            audio.playTheme()
        }
    }

    /// Seconds since midnight on PS2 Mode's clock, which the orbs tell the time by.
    private static func timeOfDay() -> Double {
        let now = PS2Clock.now
        return now.timeIntervalSince(Calendar.current.startOfDay(for: now))
    }

    private var sceneClock: (seconds: Float, timeOfDay: Double) {
        scene.isStill ? PS2Scene.still : (Float(time), Self.timeOfDay())
    }
}

#if targetEnvironment(simulator)
extension PS2Session {
    /// Draws set moments into PNGs, frame by frame from the boot, so every run gives the same ones. A step
    /// is the seconds since the boot and a button, clock=<yyyy-MM-ddTHH:mm:ss>, or a picture's name; see
    /// scripts/ps2_mode_pictures.sh.
    func drawPictures(_ steps: String, to folder: URL, width: Int, height: Int) async {
        let buttons: [Substring: PS2MenuButton] = [
            "up": .up, "down": .down, "left": .left, "right": .right, "cross": .cross, "circle": .circle,
            "triangle": .triangle, "square": .square, "l1": .l1, "r1": .r1,
        ]
        let size = MTLTextureDescriptor.texture2DDescriptor(pixelFormat: PS2Renderer.pixelFormat, width: width, height: height, mipmapped: false)
        size.usage = .renderTarget
        size.storageMode = .shared
        guard let screen = MTLCreateSystemDefaultDevice()?.makeTexture(descriptor: size) else { return }
        drawsPictures = true
        (time, scale) = (0, 2)
        let clock = DateFormatter()
        (clock.locale, clock.dateFormat) = (Locale(identifier: "en_US_POSIX"), "yyyy-MM-dd'T'HH:mm:ss")
        var start = Calendar.current.startOfDay(for: .now), frame = 0
        for step in steps.split(separator: ",") {
            let parts = step.split(separator: " ")
            guard parts.count == 2, let at = Double(parts[0]) else { continue }
            repeat {
                time = Double(frame) / Double(PS2Scene.fields)
                PS2Clock.drawn = start.addingTimeInterval(time)
                // What a list shows is read beside the drawing.
                try? await Task.sleep(for: .milliseconds(4))
                drawPicture(onto: screen)
                frame += 1
            } while time < at
            if let button = buttons[parts[1]] {
                press(button)
            } else if parts[1].hasPrefix("clock=") {
                start = clock.date(from: String(parts[1].dropFirst(6)))?.addingTimeInterval(-time) ?? start
            } else {
                var pixels = [UInt8](repeating: 0, count: width * height * 4)
                screen.getBytes(&pixels, bytesPerRow: width * 4, from: MTLRegionMake2D(0, 0, width, height), mipmapLevel: 0)
                let info = CGBitmapInfo.byteOrder32Little.rawValue | CGImageAlphaInfo.noneSkipFirst.rawValue
                let picture = CGContext(data: &pixels, width: width, height: height, bitsPerComponent: 8, bytesPerRow: width * 4,
                                        space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: info)?.makeImage()
                try? picture.flatMap { UIImage(cgImage: $0).pngData() }?.write(to: folder.appendingPathComponent("\(parts[1]).png"), options: .atomic)
            }
        }
        ps2ModeLog("pictures drawn")
    }

    private func drawPicture(onto screen: MTLTexture) {
        guard renderer.begin() else { return }
        draw(onto: screen)
        renderer.commit()?.waitUntilCompleted()
    }
}
#endif
#endif
