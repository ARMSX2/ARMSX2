// PS2Dvd.swift — PS2 Mode's DVD player: the videos, the one playing with its panel, and Setup
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Metal
import simd
import UIKit

/// The DVD Video disc beside the Audio CD in the Browser: the videos, each by a picture from it. One plays
/// across the whole screen under a panel in the console's style, through a RetroArch shader if one is
/// picked; Setup has the pages the console's DVD player has.
@MainActor
final class PS2Dvd {
    /// The panel's buttons, left to right: the CD Player's.
    typealias Button = PS2Cd.Button

    private static let shaderKey = "ps2.dvd.shader", videoLevel = "dvd.video"
    /// Frames the panel stays untouched while a video plays, a notice shows, and between keeping the place.
    private static let panelStays: Float = 4 * PS2Scene.fields, noticeStays: Float = 3 * PS2Scene.fields, keepsEvery: Float = 10 * PS2Scene.fields

    private let controller: PS2Controller
    private let device: MTLDevice, queue: MTLCommandQueue
    private let askForFile: (PS2FileRequest) -> Void
    private var videos: [PS2Media.File]?
    private var reading: Task<Void, Never>?

    /// The videos it goes through, and the one it is on.
    private var list: [PS2Media.File] = []
    private var index = 0
    private var video: (any PS2VideoPlayer)?
    private var isPlaying = false
    private(set) var isStopped = false
    private var startsAt = 0.0
    private(set) var showsPanel = true
    private(set) var panelAt: Float = 0
    private var keptAt: Float = 0
    fileprivate(set) var focus = Button.play.rawValue
    private var noticed: (text: String, at: Float)?
    /// PS2 Mode is off the screen, or another page covers the video.
    private var isAway = false, isCovered = false
    private var keepsAwake = false

    private var picture: MTLTexture?
    /// The preset it plays through, by the app's name for it; "" is none.
    private var shaderToken = UserDefaults.standard.string(forKey: PS2Dvd.shaderKey) ?? ""
    private var shader: ARMSX2VideoShader?
    private var shaderBuild: Task<Void, Never>?
    private var shaded: PS2Renderer.Target?, turned: PS2Renderer.Target?
    private lazy var shaders = PS2ShaderPresets(controller)
    /// Setup's open page.
    private(set) var page = 0

    init(_ controller: PS2Controller, device: MTLDevice, queue: MTLCommandQueue, askForFile: @escaping (PS2FileRequest) -> Void) {
        (self.controller, self.device, self.queue, self.askForFile) = (controller, device, queue, askForFile)
    }

    /// A video is open: the menu's own music waits.
    var isOpen: Bool { !list.isEmpty }
    var current: PS2Media.File? { list.indices.contains(index) ? list[index] : nil }
    var position: Double { isStopped ? 0 : startsAt > 0 && video?.state != .ready ? startsAt : video?.position ?? 0 }
    var duration: Double { video?.duration ?? 0 }
    var notice: String? { noticed.flatMap { controller.frame - $0.at < Self.noticeStays ? $0.text : nil } }
    /// The button that says what it does now.
    var active: Button { isStopped ? .stop : isPlaying ? .play : .pause }

    // MARK: The videos

    func node() -> PS2Node {
        let folder = PS2Folder(.grid) { [weak self] in
            guard let self else { return [] }
            guard let videos else { return [.line("dvd.loading", ps2Text("Loading…"))] }
            guard !videos.isEmpty else {
                return [.line("dvd.none", ps2Text("No videos yet. Press Triangle to add a folder of videos or import videos."))]
            }
            return videos.indices.map(item)
        }
        let types = PS2Media.videos.types.map { $0.uppercased() }.joined(separator: ", ")
        folder.footnote = ps2Text("Supported files: %@", types)
        folder.tools = { [weak self] in self?.tools() ?? [] }
        folder.onOpen = { [weak self] in self?.read() }
        return PS2Node(key: "disc.dvd", title: ps2Text("DVD Video"), kind: .folder(folder), art: .disc(.dvd))
    }

    private func read() {
        let added = PS2Media.videos.reachable()
        reading?.cancel()
        reading = Task {
            let found = await Task.detached(priority: .userInitiated) { PS2Media.videos.files(added) }.value
            guard !Task.isCancelled else { return }
            videos = found
            if !controller.isBusy { controller.reload() }
        }
    }

    private func item(_ index: Int) -> PS2Node {
        let file = videos![index]
        return PS2Node(
            key: "video:\(file.key)", title: file.name, kind: .action { [weak self] in self?.open(index) },
            options: file.isOwn ? [PS2Option(title: ps2Text("Delete")) { [weak self] in self?.delete(file) }] : [],
            art: .video(key: "video:\(file.url.path)") { await PS2SystemVideo.thumbnail(file.url) }
        )
    }

    private func tools() -> [PS2Option] {
        var tools = [
            shaderOption(),
            PS2Option(title: ps2Text("Setup")) { [weak self] in self?.openSetup() },
            PS2Option(title: ps2Text("Add Folder")) { [weak self] in
                self?.askForFile(.open([.folder]) { url in
                    guard let self else { return }
                    PS2Media.videos.addFolder(url) ? self.read() : self.controller.tell(ps2Text("That file could not be added."))
                })
            },
            PS2Option(title: ps2Text("Import Videos")) { [weak self] in
                self?.askForFile(.open(PS2Media.videos.pickerTypes) { url in self?.add(url) })
            },
        ]
        let added = PS2Media.videos.folders
        if !added.isEmpty {
            tools.append(PS2Option(title: ps2Text("Remove Folder")) { [weak self] in
                self?.controller.show(ps2Text("Remove Folder"), added.map { folder in
                    PS2Option(title: folder.name) {
                        PS2Media.videos.removeFolder(folder.bookmark)
                        self?.read()
                    }
                })
            })
        }
        return tools
    }

    private func add(_ url: URL) {
        Task {
            let isAdded = await controller.work(ps2Text("Importing…")) { PS2Media.videos.add(url) }
            if !isAdded { controller.tell(ps2Text("That file could not be added.")) }
            read()
        }
    }

    private func delete(_ file: PS2Media.File) {
        // Read while the file is there: the path of one that is gone can come out another way.
        let key = file.key
        controller.ask("\(ps2Text("Delete"))\n\(file.name)") { [weak self] in
            Task {
                let isGone = await Task.detached(priority: .userInitiated) { PS2Media.videos.delete([file]) }.value
                if isGone { PS2DvdResume.forget(key) } else { self?.controller.tell(ps2Text("That could not be deleted.")) }
                self?.read()
            }
        }
    }

    // MARK: A video

    private func open(_ index: Int) {
        (list, self.index, focus, isStopped) = (videos ?? [], index, Button.play.rawValue, false)
        let folder = PS2Folder(.dvd) { [PS2Node(key: Self.videoLevel, title: "", kind: .action {})] }
        folder.tools = { [weak self] in self?.options() ?? [] }
        folder.toolsTitle = ps2Text("DVD Video")
        folder.onClose = { [weak self] in self?.leave() }
        controller.push(PS2Node(key: "dvd", title: current?.name ?? "", kind: .folder(folder)), sound: nil)
        showPanel()
        pickUp()
        buildShader()
    }

    private func leave() {
        rememberPlace()
        closeVideo()
        shaderBuild?.cancel()
        (list, picture, shader, shaded, turned, noticed) = ([], nil, nil, nil, nil, nil)
    }

    private func showPanel() { (showsPanel, panelAt) = (true, controller.frame) }

    private func say(_ text: String) {
        noticed = (text, controller.frame)
        showPanel()
    }

    /// Starts the current video where it was left last time, and says so.
    private func pickUp() {
        let place = current.map { PS2DvdResume.place(of: $0.key) } ?? 0
        if place > 0 { say("\(ps2Text("Resume")) \(PS2Ui.length(place))") }
        start(from: place)
    }

    /// With iOS's own player where it can, else FFmpeg's.
    private func start(from place: Double, asFilm: Bool = false) {
        closeVideo()
        guard let current else { return }
        let language = PS2DvdSetting.soundLanguage
        let video: any PS2VideoPlayer = asFilm || !PS2Media.videos.systemPlays(current.url)
            ? PS2Film(current.url, from: place, language: language, device: device)
            : PS2SystemVideo(current.url, from: place, language: language, device: device)
        (self.video, startsAt, keptAt, isStopped, isPlaying) = (video, place, controller.frame, false, true)
        applyVolume()
        sync()
    }

    private func closeVideo() {
        video?.close()
        (video, isPlaying) = (nil, false)
        sync()
    }

    /// Lets the video run, and keeps the screen on for it, while it plays in sight.
    private func sync() {
        let runs = isPlaying && !isAway && !isCovered
        if video?.isPlaying != runs { video?.isPlaying = runs }
        if runs != keepsAwake {
            keepsAwake = runs
            UIApplication.shared.isIdleTimerDisabled = runs
        }
    }

    private func applyVolume() { video?.volume = PS2DvdSetting.volume.value == 1 ? 1 : 0.8 }

    private func rememberPlace() {
        guard let current, let video, video.state == .ready, !isStopped else { return }
        PS2DvdResume.keep(video.position, of: video.duration, for: current.key)
    }

    private func finish() {
        if let current { PS2DvdResume.forget(current.key) }
        if index < list.count - 1 {
            index += 1
            picture = nil
            pickUp()
        } else {
            closeVideo()
            isStopped = true
            showPanel()
        }
    }

    // MARK: The buttons

    func press(_ button: PS2MenuButton) {
        switch button {
        case .cross: showsPanel ? press(Button(rawValue: focus) ?? .play) : showPanel()
        case .circle: _ = controller.back()
        case .left, .right:
            let by = button == .left ? -1 : 1
            guard showsPanel else { return seek(by: Double(by) * 10) }
            let next = min(max(focus + by, 0), Button.allCases.count - 1)
            if next != focus { controller.onSound(.step) }
            focus = next
            showPanel()
        case .up, .down: showPanel()
        case .l1: step(-1)
        case .r1: step(1)
        case .start:
            isPlaying ? pause() : play()
            showPanel()
        case .square: if showsPanel { showsPanel = false } else { showPanel() }
        case .triangle: controller.openOptions()
        }
    }

    func press(_ button: Button) {
        switch button {
        case .previous: position > 3 ? seek(to: 0) : step(-1)
        case .next: step(1)
        case .back: seek(by: -10)
        case .forward: seek(by: 10)
        case .play: play()
        case .pause: isPlaying ? pause() : isStopped ? () : play()
        case .stop:
            // Its place is kept, as a DVD player's Stop does: Play picks up there.
            rememberPlace()
            closeVideo()
            isStopped = true
        }
        showPanel()
    }

    /// A finger on the video, off the panel's buttons.
    func touch() { if showsPanel { showsPanel = false } else { showPanel() } }

    private func play() {
        guard !isPlaying else { return }
        if video == nil { return pickUp() }
        isPlaying = true
        sync()
    }

    private func pause() {
        isPlaying = false
        sync()
    }

    private func seek(by seconds: Double) { seek(to: position + seconds) }

    private func seek(to seconds: Double) {
        guard let video, video.state == .ready else { return }
        // A file may not say how long it is.
        video.seek(to: min(max(seconds, 0), video.duration > 0 ? max(video.duration - 0.5, 0) : .infinity))
        showPanel()
    }

    private func step(_ by: Int) {
        guard list.indices.contains(index + by) else { return }
        rememberPlace()
        index += by
        picture = nil
        pickUp()
        showPanel()
    }

    private func options() -> [PS2Option] {
        guard let current else { return [] }
        let modes = PS2DvdPicture.screenModes, mode = PS2DvdPicture.screenMode
        let aspects = PS2DvdPicture.aspects, aspect = PS2DvdPicture.aspect(of: current.key)
        func next(_ title: String, _ words: [String], _ now: Int, _ set: @escaping @MainActor (Int) -> Void) -> PS2Option {
            PS2Option(title: "\(title): \(words[now])") { [weak self] in
                let next = (now + 1) % words.count
                set(next)
                self?.say("\(title): \(words[next])")
            }
        }
        return [
            shaderOption(),
            next(ps2Text("Screen Mode"), modes, mode) { PS2DvdPicture.screenMode = $0 },
            next(ps2Text("Aspect Ratio"), aspects, aspect) { PS2DvdPicture.setAspect($0, of: current.key) },
            PS2Option(title: ps2Text("Play from Beginning")) { [weak self] in
                PS2DvdResume.forget(current.key)
                self?.start(from: 0)
                self?.showPanel()
            },
            PS2Option(title: ps2Text("Setup")) { [weak self] in self?.openSetup() },
        ]
    }

    // MARK: Shaders

    private func shaderOption() -> PS2Option {
        let name = ShaderPresetLibrary.resolve(shaderToken) == nil ? nil : ShaderPresetLibrary.displayName(for: shaderToken)
        return PS2Option(title: "\(ps2Text("RetroArch Shaders")): \(name ?? ps2Text("None"))") { [weak self] in self?.openShaders() }
    }

    private func openShaders() {
        let folder = shaders.folder({ [weak self] in self?.shaderToken ?? "" }) { [weak self] in self?.pick($0) }
        controller.push(PS2Node(key: "dvd.shaders", title: ps2Text("RetroArch Shaders"), kind: .folder(folder)), sound: nil)
    }

    private func pick(_ token: String) {
        shaderToken = token
        UserDefaults.standard.set(token, forKey: Self.shaderKey)
        if isOpen { buildShader() }
    }

    /// The video plays as it is until the preset has been built.
    private func buildShader() {
        shaderBuild?.cancel()
        (shader, shaded) = (nil, nil)
        guard let preset = ShaderPresetLibrary.resolve(shaderToken) else { return }
        let settings = (ShaderParams.stored()[shaderToken] ?? [:]).mapValues { NSNumber(value: $0) }, queue = queue
        shaderBuild = Task {
            let built = await Task.detached(priority: .userInitiated) {
                ARMSX2VideoShader(preset: preset.path, parameters: settings, queue: queue)
            }.value
            guard !Task.isCancelled else { return }
            shader = built
            if built == nil { say(Self.shaderFailed) }
        }
    }

    private static var shaderFailed: String { ps2Text("The shader could not run on this video, so it plays without it.") }

    // MARK: Setup

    private func openSetup() {
        page = 0
        let folder = PS2Folder(.dvdSetup) { [weak self] in
            PS2DvdSetting.pages[self?.page ?? 0].settings.map { setting in
                PS2Node(key: "dvd.\(setting.rawValue)", title: setting.title,
                        kind: .setting(.choice(labels: setting.choices, get: { setting.value }, set: { setting.value = $0 })),
                        value: { setting.choices[setting.value] })
            }
        }
        // What is open plays on as it is set now.
        folder.onClose = { [weak self] in
            self?.applyVolume()
            self?.video?.setLanguage(PS2DvdSetting.soundLanguage)
        }
        controller.push(PS2Node(key: "dvd.setup", title: ps2Text("Setup"), kind: .folder(folder)))
    }

    /// Setup's page before or after.
    func turn(to page: Int) {
        guard controller.editing == nil, PS2DvdSetting.pages.indices.contains(page), page != self.page else { return }
        self.page = page
        controller.levels.last?.focus = 0
        controller.onSound(.step)
        controller.reload()
    }

    // MARK: Every frame

    /// PS2 Mode on the screen, or off it (the app in the background, a game started).
    func setRunning(_ isRunning: Bool) {
        isAway = !isRunning
        if isAway { rememberPlace() }
        sync()
    }

    /// Before anything is drawn: what the video did since the last frame, and its picture through the shader.
    func advance(_ gl: PS2Renderer, _ screen: MTLTexture) {
        guard isOpen else { return }
        isCovered = controller.layout != .dvd
        sync()
        guard !isCovered else { return }
        let now = controller.frame
        if showsPanel, isPlaying, !controller.isBusy, now - panelAt > Self.panelStays { showsPanel = false }
        if isPlaying, now - keptAt > Self.keepsEvery {
            keptAt = now
            rememberPlace()
        }
        switch video?.state {
        case .ended: return finish()
        case .failed where video is PS2SystemVideo && ARMSX2Media.isAvailable:
            return start(from: max(startsAt, video?.position ?? 0), asFilm: true)
        case .failed:
            NSLog("[PS2Mode] video failed: %@", video?.failure ?? "")
            closeVideo()
            isStopped = true
            say(ps2Text("This video could not be played."))
        case .ready:
            startsAt = 0
            if video?.isHeld == true {
                pause()
                showPanel()
            }
        case .opening, nil: break
        }
        let next = video?.nextPicture()
        if let next { picture = upright(next, gl) }
        guard let shader, let picture, let place = place(on: screen) else { return }
        // As large as it is shown: a mask's lines lie on the screen's own pixels.
        let size = simd_min(place.size, SIMD2(repeating: 4096)), width = Int(size.x), height = Int(size.y)
        let isResized = shaded?.texture.width != width || shaded?.texture.height != height
        guard next != nil || isResized || shaded == nil else { return }
        if isResized { shaded = gl.target(width: width, height: height) }
        guard let shaded else { return }
        if !gl.encode({ shader.encode(into: $0, source: picture, target: shaded.texture) }) {
            (self.shader, self.shaded) = (nil, nil)
            say(Self.shaderFailed)
        }
    }

    /// A picture filmed with the camera on its side, turned as it was seen.
    private func upright(_ picture: MTLTexture, _ gl: PS2Renderer) -> MTLTexture {
        guard let turns = video?.turns, turns > 0 else { return picture }
        let isAcross = turns % 2 == 1
        let (width, height) = isAcross ? (picture.height, picture.width) : (picture.width, picture.height)
        if turned?.texture.width != width || turned?.texture.height != height { turned = gl.target(width: width, height: height) }
        guard let turned else { return picture }
        gl.bind(turned.texture, clear: true)
        for corner in [SIMD2<Float>(0, 0), [1, 0], [0, 1], [1, 0], [0, 1], [1, 1]] {
            let uv = (0..<turns).reduce(corner) { at, _ in [at.y, 1 - at.x] }
            gl.vertex([gl.left + corner.x * gl.width, gl.top + corner.y * gl.height], uv, SIMD4(repeating: 128))
        }
        gl.flush(gl.image(picture), .opaque, solid: true)
        return turned.texture
    }

    private func place(on screen: MTLTexture) -> PS2DvdPicture.Place? {
        guard let current, let picture else { return nil }
        let size = video?.size ?? .zero, own = size.x > 0 ? size : [Float(picture.width), Float(picture.height)]
        return PS2DvdPicture.place(own, on: [Float(screen.width), Float(screen.height)], tvType: PS2DvdSetting.tvType.value,
                                   mode: PS2DvdPicture.screenMode, aspect: PS2DvdPicture.aspect(of: current.key))
    }

    func draw(_ gl: PS2Renderer, _ screen: MTLTexture) {
        guard let picture, let place = place(on: screen) else { return }
        let toFrame = SIMD2(gl.width / Float(screen.width), gl.height / Float(screen.height)), corner = SIMD2(gl.left, gl.top)
        gl.sprite(corner + place.from * toFrame, corner + place.to * toFrame, uv: place.uvFrom, place.uvTo, SIMD4(repeating: 128))
        // A shader's last pass may leave its alpha unwritten.
        gl.flush(shaded?.image ?? gl.image(picture), .opaque, solid: true)
    }
}

extension PS2Ui {
    private static let dvdBand = SIMD2<Float>(300, 448)

    static func length(_ seconds: Double) -> String {
        let s = max(Int(seconds), 0)
        return s >= 3600 ? String(format: "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60) : String(format: "%02d:%02d", s / 60, s % 60)
    }

    /// The video across the screen, and its panel on a dark band over the hints: its name and time, the CD
    /// Player's buttons, and how far in it is.
    func dvd(_ dvd: PS2Dvd, onto screen: MTLTexture) {
        dvd.draw(gl, screen)
        spot([gl.left, gl.top], [gl.left + gl.width, gl.top + gl.height]) { dvd.touch() }
        if let notice = dvd.notice { text(notice, 40, 70, Ink.text, 0.6, room: 560) }
        guard dvd.showsPanel else { return }
        box([gl.left, Self.dvdBand.x], [gl.left + gl.width, Self.dvdBand.y], .zero, 0.62)
        let position = dvd.position, duration = dvd.duration
        if PS2DvdSetting.display.value == 0 {
            text(dvd.current?.name ?? "", 40, 304, SIMD3(0xDB, 0xDB, 0), 0.6, room: 380)
            text("\(Self.length(position)) / \(Self.length(duration))", 600, 304, SIMD3(repeating: 0xBF), 0.6, .right)
        }
        box([40, 380], [600, 384], SIMD3(repeating: 0x3A), pageAlpha)
        if duration > 0 { box([40, 380], [40 + 560 * Float(min(position / duration, 1)), 384], Ink.selected, pageAlpha) }
        // The CD Player's own spacing, moved so the row is centred on the frame.
        let shift: Float = 320 - (290 + 589) / 2, beat = (107 + 96 * sin((controller.frame - dvd.panelAt) / 69 * 2 * .pi + .pi / 2)) / 128
        for button in PS2Dvd.Button.allCases {
            let index = button.rawValue, mark = Self.cdButtons[index], size = mark.to - mark.from
            let at = SIMD2(mark.at.x + shift, 342 + (27 - size.y) / 2)
            if index == dvd.focus {
                cdMark(index, at: at, Ink.selected, min(max(beat, 0), 1) * pageAlpha)
                if beat > 1 { cdMark(index, at: at, Ink.selected, (beat - 1) * pageAlpha, .add) }
            } else {
                cdMark(index, at: at, button == dvd.active ? SIMD3(repeating: 255) : SIMD3(repeating: 0x9F), pageAlpha)
            }
            spot([at.x - 4, 330], [at.x + size.x + 4, 372]) {
                dvd.focus = index
                dvd.press(button)
            }
        }
        hints([(.cross, ps2Text("Enter")), (.circle, ps2Text("Back")), (.triangle, ps2Text("Menu"))], alpha: pageAlpha)
    }

    // MARK: Setup

    /// The DVD player's Setup as the console's: black, the pages' marks at the top left with the open one
    /// lit, its settings in grey with their values beside them, and a setting being changed as its choices
    /// in a blue box at its value.
    func dvdSetup(_ dvd: PS2Dvd) {
        guard let level = controller.levels.last else { return }
        let markX: Float = 36, markPitch: Float = 26, rowY: Float = 196, rowPitch: Float = 36, valueX: Float = 245
        let pages = PS2DvdSetting.pages, editing = controller.editing
        for index in pages.indices {
            let x = markX + Float(index) * markPitch
            setupMark(index, at: [x, 92], isOpen: index == dvd.page)
            spot([x - 4, 86], [x + markPitch - 4, 118]) { dvd.turn(to: index) }
        }
        text("L1 / R1", markX + Float(pages.count) * markPitch + 10, 95, SIMD3(repeating: 0x50), 0.45)
        text(pages[dvd.page].title, 40, 122, SIMD3(repeating: 0xD8), 0.75)
        for (index, node) in level.children.enumerated() {
            let y = rowY + Float(index) * rowPitch, isChosen = index == level.focus
            text(node.title, 40, y, isChosen ? Ink.choice : SIMD3(repeating: 0x8C), 0.65, room: 190)
            if !isChosen || editing == nil {
                text(node.value() ?? "", valueX, y, SIMD3(repeating: isChosen ? 0xFF : 0xBD), 0.65, room: 300)
            }
            spot([32, y - 8], [600, y + rowPitch - 8]) { [controller] in isChosen ? controller.confirm() : controller.focus(index) }
        }
        if let editing, case .choice(let labels, _, _)? = editing.node.editor {
            // Up from its row where a long list would reach the hints.
            let top = min(rowY + Float(level.focus) * rowPitch - 4, 384 - Float(labels.count) * 30)
            let width = max((labels.map { words.width($0, scale: 0.65) }.max() ?? 0) + 30, 110)
            box([valueX - 10, top], [valueX - 10 + width, top + Float(labels.count) * 30 + 10], SIMD3(0x1C, 0x24, 0x78))
            for (index, label) in labels.enumerated() {
                let y = top + 5 + Float(index) * 30, isOn = index == editing.choice
                if isOn { box([valueX - 6, y - 1], [valueX - 14 + width, y + 27], SIMD3(0x34, 0x48, 0xC0)) }
                text(label, valueX, y, SIMD3(repeating: isOn ? 0xFF : 0xAA), 0.65)
                spot([valueX - 10, y - 1], [valueX - 10 + width, y + 29]) { [controller] in
                    controller.choose(index)
                    controller.confirm()
                }
            }
        }
        hints([(.cross, ps2Text("Enter")), (.circle, ps2Text("Back"))], alpha: pageAlpha)
    }

    /// A page's mark, 15 cells square: a page with an "A", a television, a loudspeaker.
    private func setupMark(_ index: Int, at: SIMD2<Float>, isOpen: Bool) {
        let cell: Float = 1.3
        for (row, line) in (isOpen ? Self.filledMarks : Self.outlinedMarks)[index].enumerated() {
            for (column, dot) in line.enumerated() where dot != "." {
                let from = at + SIMD2(Float(column), Float(row)) * cell
                let ink = dot == "d" ? SIMD3<Float>(0x0C, 0x0C, 0x30) : isOpen ? SIMD3(0x35, 0x50, 0xC8) : SIMD3(repeating: 0x9C)
                gl.sprite(from, from + cell, SIMD4(ink, 128 * pageAlpha))
            }
        }
        gl.flush(nil, .alpha)
    }

    /// Grey, not open: '#' drawn.
    private static let outlinedMarks = [
        [
            ".##########....",
            ".#........##...",
            ".#........#.#..",
            ".#........####.",
            ".#....##.....#.",
            ".#....##.....#.",
            ".#...#..#....#.",
            ".#...#..#....#.",
            ".#..######...#.",
            ".#..#....#...#.",
            ".#.#......#..#.",
            ".#.#......#..#.",
            ".#...........#.",
            ".#...........#.",
            ".#############.",
        ],
        [
            "...............",
            "...............",
            ".#############.",
            "##...........##",
            "#.............#",
            "#.............#",
            "#.............#",
            "#.............#",
            "#.............#",
            "#.............#",
            "##...........##",
            ".#############.",
            "....#######....",
            "...............",
            "...............",
        ],
        [
            "...............",
            ".....#.......#.",
            "....##....#...#",
            "...#.#.....#..#",
            "####.#..#...#.#",
            "#..#.#...#..#.#",
            "#..#.#...#..#.#",
            "#..#.#...#..#.#",
            "#..#.#...#..#.#",
            "####.#..#...#.#",
            "...#.#.....#..#",
            "....##....#...#",
            ".....#.......#.",
            "...............",
            "...............",
        ],
    ]

    /// Open: '#' blue, 'd' dark.
    private static let filledMarks = [
        [
            ".##########....",
            ".###########...",
            ".############..",
            ".#############.",
            ".#####dd######.",
            ".#####dd######.",
            ".####d##d#####.",
            ".####d##d#####.",
            ".###dddddd####.",
            ".###d####d####.",
            ".##d######d###.",
            ".##d######d###.",
            ".#############.",
            ".#############.",
            ".#############.",
        ],
        [
            "...............",
            "...............",
            ".#############.",
            "###############",
            "##ddddddddddd##",
            "##ddddddddddd##",
            "##ddddddddddd##",
            "##ddddddddddd##",
            "##ddddddddddd##",
            "##ddddddddddd##",
            "###############",
            ".#############.",
            "....#######....",
            "...............",
            "...............",
        ],
        [
            "...............",
            ".....#.......#.",
            "....##....#...#",
            "...###.....#..#",
            "######..#...#.#",
            "######...#..#.#",
            "######...#..#.#",
            "######...#..#.#",
            "######...#..#.#",
            "######..#...#.#",
            "...###.....#..#",
            "....##....#...#",
            ".....#.......#.",
            "...............",
            "...............",
        ],
    ]
}
#endif
