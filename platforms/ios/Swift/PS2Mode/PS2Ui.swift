// PS2Ui.swift — what stands over PS2 Mode's rooms: the bars, hints, dialogs and keyboard, and touch
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation
import Metal
import simd
import UIKit

/// Draws in the frame's pixels with the BIOS's letters and marks. Every part that answers a finger
/// says so as it is drawn, so touch always meets what is on the screen.
@MainActor
final class PS2Ui {
    enum Ink {
        static let selected = SIMD3<Float>(0x3C, 0xDC, 0xFF), unselected = SIMD3<Float>(repeating: 0x58)
        static let title = SIMD3<Float>(0xF0, 0xE0, 0), text = SIMD3<Float>(repeating: 0xE0)
        static let dim = SIMD3<Float>(repeating: 0xA0), choice = SIMD3<Float>(0x48, 0x98, 0xFF)
        static let mark = SIMD3<Float>(repeating: 0xC8)
    }

    struct Notice {
        let text: String
        let until: Float
    }

    private struct Spot {
        let from, to: SIMD2<Float>
        let hold: (() -> Void)?
        let action: () -> Void
    }

    static let barScale: Float = 0.8125

    let gl: PS2Renderer
    let words: PS2Words
    let controller: PS2Controller
    let art: PS2Covers
    private let marks: PS2Renderer.Image?
    /// The CD Player's buttons.
    let buttons: (image: PS2Renderer.Image, size: SIMD2<Float>)?
    private var spots: [Spot] = []
    private var dragged = SIMD2<Float>.zero
    private(set) var notices: [Notice] = []
    /// How far what is under a dialog has faded, and what the page draws at.
    private(set) var veil: Float = 0
    var pageAlpha: Float = 1
    /// The frame being drawn, in console fields, and the fields since the last one.
    private(set) var frame: Float = 0
    private(set) var step: Float = 1
    /// The last press was a finger's: rows then stand as far apart as a fingertip needs.
    var isTouched = PS2Controls.pad == nil
    /// Square's page of help on the focused setting.
    var showsDetails = false
    /// The list's glide to the cursor, and the list it belongs to.
    var glide: Float = 0, glideLevel: PS2Controller.Level?
    var gridTop = 0
    /// The Browser's open page and their names; set by the menus.
    var tab = 0, tabs: [String] = []
    var onTab: (Int) -> Void = { _ in }
    var onButton: (PS2MenuButton) -> Void = { _ in }
    var battery: (percent: Int, isCharging: Bool)?

    init(_ gl: PS2Renderer, _ bios: PS2Bios, _ words: PS2Words, _ controller: PS2Controller, _ art: PS2Covers) {
        (self.gl, self.words, self.controller, self.art) = (gl, words, controller, art)
        marks = gl.image(bios.texture("TEXCMARU"))
        let player = bios.texture("TEXBCDPB")
        buttons = gl.image(player).map { ($0, [Float(player?.width ?? 1), Float(player?.height ?? 1)]) }
        UIDevice.current.isBatteryMonitoringEnabled = true
    }

    /// Starts a frame: nothing answers a finger until it is drawn.
    func begin(_ frame: Float) {
        (step, self.frame) = (min(max(frame - self.frame, 0), 15), frame)
        spots.removeAll()
        let isCovered = controller.dialog != nil || controller.options != nil
        veil = min(max(veil + (isCovered ? step : -step) / 10, 0), 1)
        pageAlpha = 1 - veil
        notices.removeAll { $0.until < frame }
        if Int(frame) / 60 != Int(frame - step) / 60 || battery == nil {
            let device = UIDevice.current
            battery = device.batteryLevel < 0 ? nil
                : (Int((device.batteryLevel * 100).rounded()), device.batteryState == .charging || device.batteryState == .full)
        }
    }

    func notify(_ text: String) {
        notices = Array((notices + [Notice(text: text, until: frame + 156)]).suffix(3))
    }

    // MARK: Touch

    func spot(_ from: SIMD2<Float>, _ to: SIMD2<Float>, hold: (() -> Void)? = nil, _ action: @escaping () -> Void) {
        spots.append(Spot(from: from, to: to, hold: hold, action: action))
    }

    /// What is drawn from here on hides what is under it from fingers.
    private func cover() { spots.removeAll() }

    private func spot(at p: SIMD2<Float>) -> Spot? {
        spots.last { all(p .>= $0.from) && all(p .<= $0.to) }
    }

    func tap(_ p: SIMD2<Float>) { spot(at: p)?.action() }

    func hold(_ p: SIMD2<Float>) {
        guard let spot = spot(at: p) else { return }
        (spot.hold ?? spot.action)()
    }

    /// A finger drawn `by` frame pixels: a step for every row it passes, or along a value being set.
    func drag(_ by: SIMD2<Float>, begins: Bool) {
        if begins { dragged = .zero }
        dragged += by
        let isEditing = controller.editing != nil
        if controller.layout == .text, !controller.isBusy, let level = controller.levels.last {
            level.scroll = min(max(level.scroll - by.y, 0), level.maxScroll)
            return
        }
        let across: Float = isEditing ? 14 : 80
        let down: Float = switch controller.layout {
        case .grid?, .cd?, .cdPlay?: controller.isBusy ? 32 : isSettingsTab ? rowPitch : 56
        case .list? where controller.levels[0].node.key != PS2InGame.key: 50
        case .detail? where !controller.isBusy: detailPitch
        default: 34
        }
        while abs(dragged.x) >= across, isEditing || columns > 1 {
            controller.move(dragged.x > 0 ? (isEditing ? 1 : -1) : (isEditing ? -1 : 1), 0, columns: columns)
            dragged.x -= dragged.x > 0 ? across : -across
        }
        while abs(dragged.y) >= down {
            if !isEditing || { if case .clock? = controller.editing?.node.editor { true } else { false } }() {
                controller.move(0, dragged.y > 0 ? -1 : 1, columns: columns)
            }
            dragged.y -= dragged.y > 0 ? down : -down
        }
    }

    /// How many items a row of the open list holds.
    var columns: Int {
        switch controller.layout {
        case .grid?: isSettingsTab ? 1 : Self.gridColumns
        case .cd?: PS2CdStage.columns(controller.levels.last?.children.count ?? 1)
        case .cdPlay?: PS2Cd.Button.allCases.count
        default: 1
        }
    }
    var isSettingsTab: Bool { controller.levels.count == 1 && controller.levels[0].node.key == PS2Controller.browser && tab == 2 }
    nonisolated static let gridColumns = 5
    var rowPitch: Float { isTouched ? 34 : 30 }
    var detailPitch: Float { isTouched ? 40 : 32 }

    // MARK: Drawing

    func text(_ text: String, _ x: Float, _ y: Float, _ ink: SIMD3<Float>, _ scale: Float, _ align: PS2Words.Align = .left,
              room: Float = .infinity, alpha: Float? = nil) {
        let alpha = alpha ?? pageAlpha
        guard alpha > 0.004, !text.isEmpty else { return }
        words.draw(text, at: [x, y], SIMD4(ink / 255, alpha) * 128, scale: fitted(text, scale, room), align: align)
    }

    /// `scale`, or smaller so `text` is no wider than `room`.
    func fitted(_ text: String, _ scale: Float, _ room: Float) -> Float {
        let width = words.width(text, scale: scale)
        return width > room && width > 0 ? scale * room / width : scale
    }

    func box(_ from: SIMD2<Float>, _ to: SIMD2<Float>, _ ink: SIMD3<Float>, _ alpha: Float = 1) {
        gl.sprite(from, to, SIMD4(ink, 128 * alpha))
        gl.flush(nil, .alpha)
    }

    func outline(_ from: SIMD2<Float>, _ to: SIMD2<Float>, _ ink: SIMD3<Float>, _ width: Float = 1.2, _ alpha: Float = 1) {
        let c = SIMD4(ink, 128 * alpha)
        gl.sprite(from, [to.x, from.y + width], c)
        gl.sprite([from.x, to.y - width], to, c)
        gl.sprite([from.x, from.y + width], [from.x + width, to.y - width], c)
        gl.sprite([to.x - width, from.y + width], [to.x, to.y - width], c)
        gl.flush(nil, .alpha)
    }

    func shape(_ points: [SIMD2<Float>], _ ink: SIMD3<Float>, _ alpha: Float? = nil) {
        for index in 2..<max(points.count, 2) {
            for p in [points[0], points[index - 1], points[index]] { gl.vertex(p, .zero, SIMD4(ink, 128 * (alpha ?? pageAlpha))) }
        }
        gl.flush(nil, .alpha)
    }

    func shade(_ alpha: Float) {
        guard alpha > 0 else { return }
        gl.fill([0, 0, 0, 128 * alpha])
        gl.flush(nil, .alpha)
    }

    func picture(_ image: PS2Renderer.Image?, _ from: SIMD2<Float>, _ to: SIMD2<Float>, aspect: Float? = nil, alpha: Float? = nil) {
        guard let image else { return }
        var (from, to) = (from, to)
        if let aspect {
            // Whole within its box, in the middle of it; a frame row is taller than a pixel is wide.
            let size = to - from, shape = aspect * 448 / 480
            let fit = size.x / size.y > shape ? SIMD2(size.y * shape, size.y) : SIMD2(size.x, size.x / shape)
            (from, to) = ((from + to - fit) / 2, (from + to + fit) / 2)
        }
        gl.sprite(from, to, [128, 128, 128, 128 * (alpha ?? pageAlpha)])
        gl.flush(image, .alpha)
    }

    /// A face button's mark from the BIOS's own sheet.
    func mark(_ button: PS2MenuButton, _ x: Float, _ y: Float, _ size: Float = 25, alpha: Float = 1) {
        let corner: SIMD2<Float> = switch button {
        case .triangle: [0.5, 0]
        case .cross: [0, 0.5]
        case .circle: [0.5, 0.5]
        default: .zero
        }
        gl.sprite([x, y], [x + size, y + size - 1], uv: corner, corner + 0.5, [128, 128, 128, 128 * alpha])
        gl.flush(marks, .alpha)
    }

    /// The console's up and down marker.
    func upDown(_ x: Float, _ y: Float, alpha: Float) {
        guard words.hasSymbols else {
            arrow([x + 9, y + 7], [0, -1], length: 11, half: 9)
            return arrow([x + 9, y + 33], [0, 1], length: 11, half: 9)
        }
        words.symbol(from: [131, 40], to: [157, 80], at: [x, y], SIMD4(Ink.text / 255 * 128, 106 * alpha))
    }

    /// The hints along the bottom, each button in its own place as the console puts them; tapping one
    /// presses it.
    func hints(_ list: [(button: PS2MenuButton, label: String)], alpha: Float = 1) {
        guard alpha > 0 else { return }
        for (button, label) in list {
            let x: Float = switch button {
            case .cross: 213
            case .circle: 335
            // A long word starts further left, to end inside the frame.
            case .triangle: max(min(499, 592 - words.width(label, scale: 0.75)), 440)
            default: 24
            }
            mark(button, x, 400, alpha: alpha)
            let room: Float = button == .triangle ? 592 - x : button == .square ? 155 : button == .cross ? 92 : 132
            text(label, x + 28, 394, Ink.text, 0.75, room: room, alpha: alpha)
            spot([x - 10, 384], [x + 38 + min(words.width(label, scale: 0.75), room), 440]) { [weak self] in self?.onButton(button) }
        }
    }

    /// The date, the battery and the time along the top.
    func topBar(alpha: Float = 1) {
        guard alpha > 0 else { return }
        let now = PS2Clock.now, date = PS2Clock.date(now), time = PS2Clock.time(now)
        text(date, 22, 22, Ink.text, Self.barScale, alpha: alpha)
        text(time, 620, 22, Ink.text, Self.barScale, .right, alpha: alpha)
        guard let battery else { return }
        let left = 22 + words.width(date, scale: Self.barScale), right = 620 - words.width(time, scale: Self.barScale)
        let label = "\(battery.percent)%", tall: Float = 15.7, wide = tall * 1.9
        let x = (left + right) / 2 - (wide + 9.5 + words.width(label, scale: Self.barScale)) / 2, y: Float = 30.6
        box([x - 1, y - 1], [x + wide + 1, y + tall + 1], SIMD3(repeating: 20), alpha)
        box([x + wide, y + 4], [x + wide + 2.5, y + tall - 4], Ink.text, alpha)
        outline([x, y], [x + wide, y + tall], Ink.text, 1.7, alpha)
        let fill = (wide - 6) * Float(battery.percent) / 100
        box([x + 3, y + 3], [x + 3 + fill, y + tall - 3],
            battery.percent <= 20 && !battery.isCharging ? [0xFF, 0x6A, 0x6A] : Ink.text, alpha)
        if battery.isCharging {
            // Starts at an inner corner, so that the triangles from it cover the bolt and no more.
            func bolt(_ size: Float, _ ink: SIMD3<Float>) {
                let places: [SIMD2<Float>] = [[-0.02, 0.08], [-0.15, 0.5], [0.5, -0.08], [0.02, -0.08], [0.15, -0.5], [-0.5, 0.08]]
                shape(places.map { [x + wide / 2, y + tall / 2] + $0 * [size * 0.62, size] }, ink, alpha)
            }
            bolt(tall * 0.78 + 3, SIMD3(repeating: 20))
            bolt(tall * 0.78, Ink.choice)
        }
        text(label, x + wide + 9.5, 22, Ink.text, Self.barScale, alpha: alpha)
    }

    /// An arrow pointing left, right, up or down at `tip`.
    func arrow(_ tip: SIMD2<Float>, _ way: SIMD2<Float>, length: Float, half: Float, _ ink: SIMD3<Float> = Ink.mark) {
        let base = tip - way * length, side = SIMD2(way.y, way.x) * half
        shape([tip, base + side, base - side], ink)
    }

    // MARK: Over everything

    func overlays() {
        pageAlpha = 1
        if let keyboard = controller.keyboard { draw(keyboard) }
        if let options = controller.options { draw(options) }
        if let dialog = controller.dialog { draw(dialog) }
        if let progress = controller.progress { draw(progress) }
        var y: Float = 352
        for notice in notices.reversed() {
            let lines = words.wrap(notice.text, scale: 0.6, room: 500).prefix(3), height = Float(lines.count) * 22 + 10
            let alpha = min(max((notice.until - frame) / 18, 0), 1)
            y -= height
            box([60, y], [580, y + height], .zero, 0.7 * alpha)
            for (index, line) in lines.enumerated() { text(line, 320, y + 2 + Float(index) * 22, Ink.text, 0.6, .centre, alpha: alpha) }
            y -= 6
        }
    }

    private static let dialogLines = 12

    private func draw(_ dialog: PS2Controller.Dialog) {
        cover()
        shade(0.55 * veil)
        var lines = words.wrap(dialog.message, scale: 0.7, room: 420)
        let most = max(lines.count - Self.dialogLines, 0)
        if dialog.maxScroll != most { controller.dialog?.maxScroll = most }
        if most > 0 {
            let from = min(dialog.scroll, most)
            lines = Array(lines[from..<from + Self.dialogLines])
            if from > 0 { lines[0] = "..." }
            if from < most { lines[lines.count - 1] = "..." }
        }
        let half = Float(lines.count) * 13
        for (index, line) in lines.enumerated() { text(line, 320, 200 - half + Float(index) * 26, Ink.text, 0.7, .centre, alpha: veil) }
        let widths = dialog.buttons.map { words.width($0.title, scale: 0.75) }
        var x = 320 - (widths.reduce(0, +) + 30 * Float(widths.count - 1)) / 2
        spot([gl.left, gl.top], [gl.left + gl.width, gl.top + gl.height]) { [controller] in _ = controller.back() }
        for (index, button) in dialog.buttons.enumerated() {
            text(button.title, x, 220 + half, index == dialog.focus ? Ink.choice : Ink.unselected, 0.75, alpha: veil)
            spot([x - 14, 206 + half], [x + widths[index] + 14, 262 + half]) { [controller] in
                controller.focusButton(index)
                controller.confirm()
            }
            x += widths[index] + 30
        }
    }

    /// Work under way, as the console shows a copy: the words, and a bar filling under them.
    private func draw(_ progress: PS2Controller.Progress) {
        cover()
        shade(0.7)
        let lines = words.wrap(progress.message, scale: 0.7, room: 460), half = Float(lines.count) * 13
        for (index, line) in lines.enumerated() { text(line, 320, 196 - half + Float(index) * 26, Ink.text, 0.7, .centre) }
        let from = SIMD2<Float>(170, 214 + half), to = from + [300, 10], room = to.x - from.x - 4
        outline(from, to, [0x6A, 0x6A, 0x74])
        if let fraction = progress.fraction {
            box(from + 2, [from.x + 2 + room * min(max(Float(fraction), 0), 1), to.y - 2], Ink.choice)
        } else {
            // Length unknown: a block runs along the bar.
            let part = (frame / 96).truncatingRemainder(dividingBy: 1), width: Float = 70
            let x = from.x + 2 + (room - width) * (part < 0.5 ? part * 2 : 2 - part * 2)
            box([x, from.y + 2], [x + width, to.y - 2], Ink.choice)
        }
        text(progress.detail ?? "", 320, from.y + 18, Ink.dim, 0.55, .centre, room: 460)
        if progress.onCancel != nil { hints([(.circle, ps2Text("Cancel"))]) }
    }

    private static let optionsShown = 7

    private func draw(_ options: PS2Controller.Options) {
        cover()
        shade(0.45 * veil)
        let count = options.options.count, shown = min(Self.optionsShown, count)
        let first = min(max(options.focus - Self.optionsShown / 2, 0), max(0, count - Self.optionsShown))
        box([330, 110], [620, 170 + Float(shown) * 32], [0x10, 0x10, 0x30], 0.9)
        text(options.title, 344, 118, Ink.title, 0.6, room: 262)
        spot([gl.left, gl.top], [gl.left + gl.width, gl.top + gl.height]) { [controller] in _ = controller.back() }
        for index in first..<first + shown {
            let y = 160 + Float(index - first) * 32
            text(options.options[index].title, 352, y, index == options.focus ? Ink.selected : Ink.unselected, 0.7, room: 256)
            spot([330, y], [620, y + 32]) { [controller] in
                controller.focusOption(index)
                controller.confirm()
            }
        }
        if first > 0 { arrow([606, 154], [0, -1], length: 8, half: 6) }
        if first + shown < count { arrow([606, 158 + Float(shown) * 32], [0, 1], length: 8, half: 6) }
    }

    private func draw(_ keyboard: PS2Keyboard) {
        cover()
        shade(0.9)
        text(keyboard.title, 320, 64, Ink.title, 0.8, .centre, room: 560)
        box([70, 104], [570, 142], [0x0E, 0x0E, 0x22])
        outline([70, 104], [570, 142], [0x4A, 0x4A, 0x6A])
        var shown = keyboard.isSecret ? String(repeating: "*", count: keyboard.text.count) : keyboard.text
        while !shown.isEmpty, words.width(shown, scale: 0.75) > 470 { shown.removeFirst() }
        text(shown, 82, 105, SIMD3(repeating: 255), 0.75)
        if Int(frame / 24) % 2 == 0 {
            let x = 83 + (shown.isEmpty ? 0 : words.width(shown, scale: 0.75))
            box([x, 112], [x + 2.5, 136], Ink.selected)
        }
        for (row, keys) in keyboard.rows.enumerated() {
            let weights = keys.map(Self.weight), unit = 500 / weights.reduce(0, +)
            var x: Float = 70
            let y = 160 + Float(row) * 44
            for (column, key) in keys.enumerated() {
                let width = unit * weights[column], isOn = (row, column) == (keyboard.row, keyboard.column)
                if isOn { box([x + 1, y], [x + width - 1, y + 40], SIMD3(repeating: 255), 0.14) }
                let label = Self.label(key), scale = fitted(label, label.count > 1 ? 0.6 : 0.8, width - 6)
                text(label, x + width / 2, y + 20 - 20 * scale,
                     isOn ? Ink.selected : key == .shift && keyboard.isShifted ? Ink.choice : SIMD3(repeating: 0x9A), scale, .centre)
                spot([x, y], [x + width, y + 44]) { [controller] in
                    keyboard.focus(row, column)
                    controller.confirm()
                }
                x += width
            }
        }
        hints([(.square, ps2Text("Delete")), (.cross, ps2Text("Enter")), (.circle, ps2Text("Back"))])
    }

    private static func weight(_ key: PS2Keyboard.Key) -> Float {
        switch key {
        case .letter: 1
        case .space: 3
        case .done: 2
        default: 1.6
        }
    }

    private static func label(_ key: PS2Keyboard.Key) -> String {
        switch key {
        case .letter(let letter): String(letter)
        case .shift: ps2Text("Shift")
        case .symbols: "#+="
        case .accents: "\u{E4}\u{E9}"
        case .space: ps2Text("Space")
        case .erase: ps2Text("Delete")
        case .done: ps2Text("Done")
        }
    }
}
#endif
