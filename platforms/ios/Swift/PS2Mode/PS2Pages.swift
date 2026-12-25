// PS2Pages.swift — PS2 Mode's screens: System Configuration's list, the Browser and their pages
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation
import simd

extension PS2Ui {
    private static let gap: Float = 18

    /// The open list, at `shown` of its way in. The room behind it is drawn already.
    func page(shown: Float = 1) {
        guard let level = controller.levels.last else { return }
        if glideLevel !== level {
            (glideLevel, glide, gridTop, showsDetails) = (level, Float(level.focus), 0, false)
        }
        glide += (Float(level.focus) - glide) * (1 - exp(-step / 3))
        let isInBrowser = controller.levels[0].node.key == PS2Controller.browser
        switch level.folder.layout {
        // Over a game every list keeps to the right of the game's icon.
        case .list where controller.levels[0].node.key != PS2InGame.key: list(level, shown)
        case .grid where isSettingsTab:
            browserNames()
            rows(level, isInBrowser: true)
        case .grid: grid(level, isInBrowser: isInBrowser)
        case .detail: detail(level)
        case .rows, .list:
            if isInBrowser { name(level.node.title) }
            rows(level, isInBrowser: isInBrowser)
        case .text: pageOfText(level, isInBrowser: isInBrowser)
        case .info: information(level)
        case .version: version(level, shown)
        // Drawn with their scenes.
        case .cd, .cdPlay, .dvd, .dvdSetup: break
        }
    }

    private func name(_ title: String) {
        topBar()
        text(title, 24, 54, Ink.text, 0.6, room: 560)
    }

    private func optionsHint(_ level: PS2Controller.Level) -> [(button: PS2MenuButton, label: String)] {
        let node = level.focused, list = (node?.options ?? []) + level.folder.tools()
        if case .game? = node?.kind { return [(.triangle, ps2Text("Options"))] }
        guard !list.isEmpty else { return [] }
        return [(.triangle, list.count == 1 && list[0].direct ? list[0].title : ps2Text("Options"))]
    }

    private func standardHints(_ level: PS2Controller.Level, details: Bool = false) -> [(button: PS2MenuButton, label: String)] {
        var list: [(button: PS2MenuButton, label: String)] = details ? [(.square, ps2Text("Information"))] : []
        if let node = level.focused, !node.isLine { list.append((.cross, ps2Text("Enter"))) }
        list.append((.circle, ps2Text("Back")))
        return list + (controller.editing == nil ? optionsHint(level) : [])
    }

    /// A finger on item `index`: the cursor goes there, and on the chosen one it is opened.
    private func choose(_ level: PS2Controller.Level, _ index: Int) {
        if level.focus == index { controller.confirm() } else { controller.focus(index) }
    }

    // MARK: System Configuration

    /// The list's name, and its items gliding past the middle: the chosen one where the console shows
    /// its one, those around it smaller and dimmer. The console's own way shows the one alone.
    private func list(_ level: PS2Controller.Level, _ shown: Float) {
        guard shown > 0 else { return }
        topBar(alpha: shown)
        let centre: Float = 433, items = level.children, alpha = shown * pageAlpha
        let showsMany = PS2Choices.showsList && !showsDetails
        text(level.node.title, centre, showsMany ? 72 : 168, Ink.title, showsMany ? 0.75 : 1, .centre, room: 380, alpha: alpha)
        guard let node = level.focused else {
            if level.folder.pane == nil { text(ps2Text("Nothing here."), centre, 222, Ink.dim, 0.8, .centre, alpha: alpha) }
            hints([(.circle, ps2Text("Back"))], alpha: shown)
            return
        }
        let editing = controller.editing
        if showsDetails, let details = node.details, editing == nil {
            text(node.title, centre, 214, Ink.selected, 0.8, .centre, room: 380, alpha: alpha)
            for (index, line) in words.wrap(details, scale: 0.55, room: 380).prefix(6).enumerated() {
                text(line, centre, 248 + Float(index) * 22, Ink.text, 0.55, .centre, alpha: alpha)
            }
        } else if showsMany {
            for index in items.indices where abs(Float(index) - glide) <= 2.6 {
                let item = items[index], away = Float(index) - glide, far = abs(away), near = max(0, 1 - far)
                let faded = alpha * (far <= 1 ? 1 - 0.2 * far : far <= 2 ? 0.8 - 0.35 * (far - 1) : 0.45 * (1 - (far - 2) / 0.6))
                let y = Self.rowY(away)
                let isChosen = index == level.focus && far < 0.5
                let full = fitted(item.title, 1, 330), small = min(0.62, full)
                text(item.title, centre, y, !isChosen ? Ink.dim : editing != nil || !item.isEnabled ? Ink.text : Ink.selected,
                     small + (full - small) * near, .centre, alpha: item.isEnabled ? faded : faded * 0.55)
                if isChosen, let editing, editing.node.key == item.key {
                    editor(editing, centre, 252)
                } else if let value = item.value(), !value.isEmpty {
                    let most: Float = item.editor == nil ? 0.75 : 1
                    let full = fitted(value, most, 300), small = min(0.48, full)
                    text(value, centre, y + 26 + 10 * near, isChosen && item.editor != nil ? Ink.text : Ink.dim,
                         small + (full - small) * near, .centre, alpha: faded)
                }
                if editing == nil { spot([250, y], [590, y + 48]) { [weak self] in self?.choose(level, index) } }
            }
        } else {
            text(node.title, centre, 216, editing == nil ? Ink.selected : Ink.text, 1, .centre, room: 330, alpha: alpha)
            if let editing, editing.node.key == node.key {
                editor(editing, centre, 252)
            } else if let value = node.value() {
                text(value, centre, 252, node.editor == nil ? Ink.dim : Ink.text, node.editor == nil ? 0.75 : 1, .centre, room: 300, alpha: alpha)
            }
            if editing == nil {
                spot([250, 92], [628, 214]) { [controller] in controller.move(0, -1) }
                spot([250, 214], [590, 300]) { [controller] in controller.confirm() }
                spot([250, 300], [628, 384]) { [controller] in controller.move(0, 1) }
            }
        }
        if items.count > 1, editing == nil, !showsDetails {
            upDown(593, 216, alpha: alpha)
            text("\(level.focus + 1)/\(items.count)", 606, 258, Ink.dim, 0.5, .centre, alpha: alpha)
        }
        hints(standardHints(level, details: editing == nil && node.details != nil), alpha: shown >= 1 ? 1 : 0)
    }

    /// Where a row stands `away` rows from the cursor: closer together the further off.
    private static func rowY(_ away: Float) -> Float {
        let places: [Float] = [64, 112, 160, 216, 290, 338, 386]
        let at = min(max(away + 3, 0), 6), index = min(Int(at), 5)
        return places[index] + (places[index + 1] - places[index]) * (at - Float(index))
    }

    /// A setting being changed: a few choices side by side, else its value between arrows.
    private func editor(_ editing: PS2Controller.Editing, _ centre: Float, _ y: Float) {
        spot([centre - 190, y - 20], [centre, y + 60]) { [controller] in controller.move(-1, 0) }
        spot([centre, y - 20], [centre + 190, y + 60]) { [controller] in controller.move(1, 0) }
        if case .clock? = editing.node.editor { return clock(editing, centre, y) }
        let value = Self.edited(editing)
        guard let labels = value.labels, labels.count <= 3, words.width(labels.joined(separator: "   ")) < 340 else {
            let half = words.width(value.text, scale: fitted(value.text, 1, 300)) / 2
            text(value.text, centre, y, Ink.choice, 1, .centre, room: 300)
            if value.canGoBack { arrow([centre - half - 34, y + 16], [-1, 0], length: 18, half: 11) }
            if value.canGoOn { arrow([centre + half + 34, y + 16], [1, 0], length: 18, half: 11) }
            spot([centre - half - 4, y - 6], [centre + half + 4, y + 46]) { [controller] in controller.confirm() }
            return
        }
        let widths = labels.map { words.width($0) }
        var x = centre - (widths.reduce(0, +) + Self.gap * Float(labels.count - 1)) / 2
        for (index, label) in labels.enumerated() {
            text(label, x, y, index == editing.choice ? Ink.choice : Ink.unselected, 1)
            spot([x - Self.gap / 2, y - 10], [x + widths[index] + Self.gap / 2, y + 48]) { [controller] in
                controller.choose(index)
                controller.confirm()
            }
            x += widths[index] + Self.gap
        }
    }

    /// Clock Adjustment: the field being set stands out, with a mark above and below it.
    private func clock(_ editing: PS2Controller.Editing, _ centre: Float, _ y: Float, most: Float = 1) {
        guard let date = PS2Clock.editing else { return }
        let pieces = PS2Clock.pieces(date), field = PS2Clock.fields[min(editing.choice, 4)]
        let scale = min(most, 370 / pieces.reduce(0) { $0 + words.width($1.text) })
        var x = centre - pieces.reduce(0) { $0 + words.width($1.text, scale: scale) } / 2
        for piece in pieces {
            let width = words.width(piece.text, scale: scale), isChosen = piece.field == field
            text(piece.text, x, y, isChosen ? Ink.choice : Ink.unselected, scale)
            if isChosen {
                arrow([x + width / 2, y - 6], [0, -1], length: 7, half: 7)
                arrow([x + width / 2, y + 40 * most], [0, 1], length: 7, half: 7)
            }
            if let own = piece.field, let index = PS2Clock.fields.firstIndex(of: own) {
                spot([x - 4, y], [x + width + 4, y + 36]) { [controller] in
                    isChosen ? controller.confirm() : controller.move(index - editing.choice, 0)
                }
            }
            x += width
        }
        spot([centre - 190, y - 70], [centre + 190, y]) { [controller] in controller.move(0, -1) }
        spot([centre - 190, y + 36], [centre + 190, y + 110]) { [controller] in controller.move(0, 1) }
    }

    private static func edited(_ editing: PS2Controller.Editing) -> (text: String, labels: [String]?, canGoBack: Bool, canGoOn: Bool) {
        let choice = editing.choice
        switch editing.node.editor {
        case .toggle:
            let labels = [ps2Text("On"), ps2Text("Off")]
            return (labels[choice], labels, choice > 0, choice < 1)
        case .choice(let labels, _, _):
            return (labels.indices.contains(choice) ? labels[choice] : "", labels, choice > 0, choice < labels.count - 1)
        case .range(let bounds, _, _, _, let format):
            return (format(editing.value), nil, editing.value > bounds.lowerBound, editing.value < bounds.upperBound)
        case .step: return (editing.node.value() ?? "", nil, true, true)
        case .clock: return (PS2Clock.editing.map { "\(PS2Clock.date($0))  \(PS2Clock.time($0))" } ?? "", nil, true, true)
        case .text, nil: return ("", nil, false, false)
        }
    }

    // MARK: Rows

    /// Names at the left of their values, notes across both, and what does not fit scrolled with the cursor.
    private func rows(_ level: PS2Controller.Level, isInBrowser: Bool) {
        let middle: Float = isInBrowser ? 320 : 443.5, nameRight: Float = isInBrowser ? 306 : 427
        let valueLeft: Float = isInBrowser ? 336 : 457, top: Float = isInBrowser ? 100 : 218, bottom: Float = 384
        if !isInBrowser {
            topBar()
            text(level.node.title, middle, 162, Ink.title, 0.75, .centre, room: 380)
        }
        // The game's icon stays at the left, small, over a game.
        if let game = controller.levels.first?.node, game.key == PS2InGame.key, PS2Choices.showsIconInGame {
            art.drawLarge(game.art, title: game.title, from: [16, 150], to: [134, 314], ui: self)
        }
        let items = level.children, editing = controller.editing, pitch = rowPitch
        if showsDetails, editing == nil, let node = level.focused, let details = node.details {
            text(node.title, middle, top, Ink.selected, 0.8, .centre, room: 400)
            for (index, line) in words.wrap(details, scale: 0.55, room: isInBrowser ? 520 : 360).prefix(9).enumerated() {
                text(line, middle, top + 30 + Float(index) * 20, Ink.text, 0.55, .centre)
            }
            return hints(standardHints(level, details: true))
        }
        if items.isEmpty, level.folder.pane == nil { text(ps2Text("Nothing here."), middle, top, Ink.dim, 0.75, .centre) }
        let notes = items.map { $0.isLine ? words.wrap($0.title, scale: 0.55, room: isInBrowser ? 520 : 360) : [] }
        let heights = notes.enumerated().map { items[$0.offset].isLine ? Float($0.element.count) * 20 + 10 : pitch }
        let total = heights.reduce(0, +), before = heights.prefix(level.focus).reduce(0, +)
        level.maxScroll = max(0, total - (bottom - top))
        if before < level.scroll { level.scroll = before }
        if level.focus < heights.count, before + heights[level.focus] > level.scroll + bottom - top {
            level.scroll = before + heights[level.focus] - (bottom - top)
        }
        // What leads up to the first choice, or follows the last, is read with it.
        if level.focus == items.lastIndex(where: { !$0.isLine }) { level.scroll = before }
        level.scroll = min(max(level.scroll, 0), level.maxScroll)
        if level.focus == items.firstIndex(where: { !$0.isLine }) { level.scroll = 0 }
        let values = items.map { $0.value() }, hasValues = values.contains { $0?.isEmpty == false }
        var y = top - level.scroll
        gl.clip(top - 4...bottom + 4)
        for (index, item) in items.enumerated() {
            defer { y += heights[index] }
            guard y + heights[index] > top, y < bottom else { continue }
            if item.isLine {
                for (row, line) in notes[index].enumerated() { text(line, middle, y + Float(row) * 20, Ink.dim, 0.55, .centre) }
                continue
            }
            let isOn = index == level.focus, ink = isOn ? Ink.selected : Ink.unselected
            let ownAlpha = item.isEnabled ? pageAlpha : pageAlpha * 0.55
            if isOn, let editing, case .clock? = editing.node.editor {
                clock(editing, middle, y, most: 0.65)
                continue
            }
            if hasValues {
                text(item.title, nameRight, y, ink, 0.75, .right, room: isInBrowser ? 282 : 240, alpha: ownAlpha)
                if isOn, let editing, editing.node.key == item.key {
                    let value = Self.edited(editing), x = valueLeft + 22
                    let scale = fitted(value.text, 0.75, 590 - x), width = words.width(value.text, scale: scale)
                    text(value.text, x, y, Ink.choice, scale)
                    if value.canGoBack { arrow([x - 20, y + 12], [-1, 0], length: 14, half: 9) }
                    if value.canGoOn { arrow([x + width + 20, y + 12], [1, 0], length: 14, half: 9) }
                    spot([0, top], [x - 2, bottom]) { [controller] in controller.move(-1, 0) }
                    spot([x + width + 2, top], [640, bottom]) { [controller] in controller.move(1, 0) }
                    spot([x - 2, y - 6], [x + width + 2, y + 34]) { [controller] in controller.confirm() }
                } else if let value = values[index] {
                    text(value, valueLeft, y, isOn ? SIMD3(repeating: 0xBA) : Ink.unselected, 0.75, room: 616 - valueLeft)
                }
            } else {
                text(item.title, middle, y, ink, 0.75, .centre, room: 380, alpha: ownAlpha)
            }
            if editing == nil {
                spot([isInBrowser ? 24 : 250, max(y, top) + 4], [628, min(y + heights[index], bottom) + 4], hold: { [controller] in
                    controller.focus(index)
                    controller.openOptions()
                }) { [weak self] in self?.choose(level, index) }
            }
        }
        gl.clip(nil)
        if level.scroll > 0.5 { arrow([620, top + 3], [0, -1], length: 9, half: 7) }
        if level.scroll < level.maxScroll - 0.5 { arrow([620, bottom - 5], [0, 1], length: 9, half: 7) }
        hints(standardHints(level, details: editing == nil && level.focused?.details != nil))
    }

    // MARK: The Browser

    /// The Browser's pages along the top left, the open one lit, L1 and R1 at either end to turn them.
    @discardableResult
    private func browserNames() -> Float {
        topBar()
        func shoulder(_ name: String, _ x: Float, _ to: Int) {
            outline([x, 58], [x + 24, 72], [0x9A, 0x9A, 0xA0], 1.4)
            text(name, x + 12, 57, Ink.text, 0.42, .centre, alpha: 1)
            spot([x - 8, 0], [x + 32, 84]) { [weak self] in self.map { $0.onTab(to) } }
        }
        var x: Float = 24
        shoulder("L1", x, max(tab - 1, 0))
        x += 30
        for (index, name) in tabs.enumerated() {
            let width = words.width(name, scale: 0.6)
            text(name, x, 54, index == tab ? Ink.text : Ink.unselected, 0.6, alpha: 1)
            spot([x - 8, 0], [x + width + 8, 84]) { [weak self] in self?.onTab(index) }
            x += width + Self.gap
        }
        shoulder("R1", x - 6, min(tab + 1, tabs.count - 1))
        return x + 32
    }

    /// How the Browser's items stand: a few in one row across the middle, larger, as it shows its cards;
    /// more in rows of five.
    struct GridShape {
        let count: Int
        let isTall: Bool
        var top = 0
        /// Each item's place on the page of cards and discs.
        var discs: [(row: Int, column: Int)]?

        var rows: Int { isTall ? 3 : 4 }
        var isOneRow: Bool { count <= PS2Ui.gridColumns }
        var scale: Float { isOneRow ? 1.35 : 1 }

        func centre(_ index: Int) -> SIMD2<Float> {
            if let place = discs?[index] {
                return place.row == 0 ? [260.5 + Float(place.column) * 120, 197] : [256 + Float(place.column) * 120, 281]
            }
            if isOneRow {
                // The BIOS's two cards stand 156 apart; five that far would leave a 4:3 screen.
                return [320 + (Float(index) - Float(count - 1) / 2) * (count == PS2Ui.gridColumns ? 132 : 156), 240]
            }
            let row = Float(index / PS2Ui.gridColumns - top)
            return [320 + Float(index % PS2Ui.gridColumns - 2) * 86, (isTall ? 142 : 132) + row * (isTall ? 100 : 64)]
        }
    }

    func gridShape(_ level: PS2Controller.Level) -> GridShape {
        let isTall = level.children.contains { node in
            switch node.art {
            case .card, .picture: true
            case .game: PS2Choices.browserArt != .icons
            default: false
            }
        }
        var shape = GridShape(count: level.children.count, isTall: isTall)
        shape.discs = level.discPage
        let row = level.focus / Self.gridColumns
        gridTop = min(max(gridTop, row - shape.rows + 1), row)
        shape.top = gridTop
        return shape
    }

    private func grid(_ level: PS2Controller.Level, isInBrowser: Bool) {
        let items = level.children, shape = gridShape(level), flight = controller.cardFlight
        let isRoot = level.node.key == PS2Controller.browser
        // In a card's flight the names go over the first frames, and come back as the card settles.
        let chrome: Float = flight.map { $0.opening ? max(0, 1 - (frame - $0.since) / 8) : min(max((frame - $0.since - 60) / 12, 0), 1) } ?? 1
        var titleLeft: Float = 316
        if isRoot, chrome >= 1 {
            titleLeft = max(browserNames(), 316)
        } else {
            topBar()
            if case .card(let slot, _)? = level.node.art, slot > 0 {
                box([22, 64], [40, 79], SIMD3(repeating: 0x20))
                box([25, 73], [37, 77], SIMD3(repeating: 0x60))
                text(level.node.title, 46, 54, Ink.text, 0.6, room: 260, alpha: chrome)
                text(level.folder.footnote ?? "", 46, 72, Ink.dim, 0.45, room: 260, alpha: chrome)
            } else if chrome >= 1 {
                text(level.node.title, 24, 54, Ink.text, 0.6, room: 280)
            }
        }
        if let focused = level.focused, !focused.isLine {
            let room = 616 - titleLeft
            let lines = words.wrap(focused.title, scale: 0.6, room: max(room, 120))
            let two = lines.count <= 2 ? lines : [lines[0], lines.dropFirst().joined(separator: " ")]
            for (index, line) in two.enumerated() {
                text(line, 616, 54 + Float(index) * 18, Ink.title, 0.6, .right, room: room, alpha: pageAlpha * chrome)
            }
        }
        if let task = controller.cardTask {
            formatting(task)
            return hints(task.hints, alpha: chrome)
        }
        if items.isEmpty || items.allSatisfy(\.isLine) {
            let note = items.first?.title ?? ps2Text(isRoot ? (tab == 1 ? "No memory cards yet" : "No games in the library yet.") : "There is no data.")
            for (index, line) in words.wrap(note, scale: 0.7, room: 460).prefix(4).enumerated() {
                text(line, 320, 196 + Float(index) * 24, Ink.text, 0.7, .centre)
            }
        }
        let first = shape.isOneRow ? 0 : shape.top * Self.gridColumns
        for index in first..<min(items.count, shape.isOneRow ? items.count : first + shape.rows * Self.gridColumns) where !items[index].isLine {
            let centre = shape.centre(index)
            // The scene draws the cards themselves, in their room. The Browser's name their slot at the top.
            if case .card? = items[index].art {
                var slots = isRoot ? "" : items[index].value() ?? ""
                if case .card(slot: 0, let file)? = items[index].art { slots = PS2CardManager.slots(of: file.lastPathComponent) }
                text(slots, centre.x, centre.y + (shape.isOneRow ? 47 : 40), Ink.title, 0.42, .centre, room: 84, alpha: pageAlpha * chrome)
            } else if shape.discs != nil, case .disc(let kind)? = items[index].art {
                // The BIOS's is 76 across beside the cards.
                art.disc(kind, at: centre, size: 84.2, isChosen: false, alpha: pageAlpha, ui: self)
            } else {
                art.draw(items[index], at: centre, scale: shape.scale, isTall: shape.isTall, isChosen: index == level.focus, ui: self)
            }
            let reach: SIMD2<Float> = shape.discs != nil ? [56, 42] : shape.isOneRow ? [78, 70] : [43, shape.isTall ? 50 : 32]
            spot(centre - reach, centre + reach, hold: { [controller] in
                controller.focus(index)
                controller.openOptions()
            }) { [weak self] in self?.choose(level, index) }
        }
        if let footnote = level.folder.footnote, chrome >= 1, level.node.art.map({ if case .card = $0 { false } else { true } }) ?? true {
            for (index, line) in words.wrap(footnote, scale: 0.42, room: 580).prefix(2).enumerated() {
                text(line, 320, 362 + Float(index) * 15, Ink.dim, 0.42, .centre)
            }
        }
        hints(standardHints(level), alpha: chrome)
    }

    /// Where the light lies: on the item the cursor is on.
    func gridFocus() -> SIMD2<Float>? {
        guard let level = controller.levels.last, level.folder.layout == .grid, !isSettingsTab,
              let node = level.focused, !node.isLine else { return nil }
        return gridShape(level).centre(level.focus)
    }

    // MARK: A page about one thing

    /// A game or a save large at the left, what can be done with it at the right.
    private func detail(_ level: PS2Controller.Level) {
        topBar()
        let centre: Float = 470, items = level.children
        if case .save? = level.node.art { return savePage(level) }
        text(level.node.value() ?? "", centre, 96, Ink.text, 0.6, .centre, room: 280)
        let lines = words.wrap(level.node.title, scale: 0.8, room: 260).prefix(3)
        for (index, line) in lines.enumerated() { text(line, centre, 118 + Float(index) * 26, Ink.title, 0.8, .centre, room: 280) }
        let top = 148 + Float(lines.count) * 26, pitch = detailPitch
        let window = max(3, Int((364 - top) / pitch)), first = min(max(level.focus - window / 2, 0), max(0, items.count - window))
        var y = top
        for index in first..<min(items.count, first + window) {
            let isOn = index == level.focus, under = isOn ? items[index].value() : nil
            text(items[index].title, centre, y, isOn ? Ink.selected : Ink.unselected, 0.75, .centre, room: 280)
            if let under { text(under, centre, y + 22, Ink.dim, 0.5, .centre, room: 280) }
            let height = under == nil ? pitch : pitch + 16
            spot([330, y + 2], [628, y + height + 2]) { [weak self] in self?.choose(level, index) }
            y += height
        }
        if first > 0 { arrow([612, top + 3], [0, -1], length: 9, half: 7) }
        if first + window < items.count { arrow([612, 378], [0, 1], length: 9, half: 7) }
        let shown = level.focused?.art ?? level.node.art
        // The menu over a game can leave the game's icon out; a state's picture stays.
        if case .game? = shown, controller.levels.first?.node.key == PS2InGame.key, !PS2Choices.showsIconInGame {} else {
            art.drawLarge(shown, title: level.node.title, from: [40, 110], to: [280, 346], ui: self)
        }
        hints(standardHints(level))
    }

    /// A save and its Copy and Delete, which are asked and done in place, as the BIOS does them.
    private func savePage(_ level: PS2Controller.Level) {
        let centre: Float = 432, task = controller.cardTask
        guard case .save(let card, let folder)? = level.node.art else { return }
        let save = art.save(card: card, folder: folder)
        text(level.node.value() ?? "", centre, 77, Ink.dim, 0.6, .centre, room: 300)
        let lines = save?.sys?.titleLines.filter { !$0.isEmpty } ?? Array(words.wrap(level.node.title, scale: 0.72, room: 300))
        for (index, line) in lines.prefix(2).enumerated() { text(line, centre, 106 + Float(index) * 28, Ink.title, 0.72, .centre, room: 300) }
        if let save {
            text(PS2Clock.stamp(save.modified), centre, 167, Ink.text, 0.6, .centre)
            text(ps2Text("%@ KB", save.sizeKB.formatted()), centre, 187, Ink.text, 0.6, .centre)
        }
        if let task {
            asking(task, centre)
        } else {
            for (index, item) in level.children.enumerated() {
                let y = 236 + Float(index) * 44
                text(item.title, centre, y, index == level.focus ? Ink.selected : Ink.unselected, 0.85, .centre, room: 280)
                spot([300, y], [628, y + 44]) { [weak self] in self?.choose(level, index) }
            }
        }
        if let foot = task?.footLine { footLine(foot) }
        let shrink = task?.iconLeft ?? 1
        if shrink > 0 { art.drawSave(card: card, folder: folder, at: [141, 185], size: 200 * shrink, isChosen: true, ui: self) }
        if let stand = task?.copyShown, stand > 0 {
            art.drawSave(card: card, folder: folder, at: [151, 246], size: 140 * stand, isChosen: true, ui: self)
        }
        hints(task?.hints ?? standardHints(level))
    }

    private func asking(_ task: PS2CardTask, _ centre: Float) {
        text(task.title, centre, 212, Ink.title, 0.85, .centre, room: 300)
        if let target = task.targetName, task.isChoosingTarget {
            arrow([centre, 272], [0, 1], length: 9, half: 7, Ink.title)
            text(target, centre, 285, Ink.selected, 0.6, .centre, room: 260)
            spot([centre - 140, 270], [centre + 140, 340]) { [controller] in controller.confirm() }
            return
        }
        let alpha: Float = task.isAsking ? pageAlpha : 0.3 * pageAlpha
        text(ps2Text("Are you sure?"), centre, 263, Ink.text, 0.75, .centre, room: 300, alpha: alpha)
        yesNo(task, centre, 303, alpha)
    }

    private func yesNo(_ task: PS2CardTask, _ centre: Float, _ y: Float, _ alpha: Float) {
        for (isYes, x) in [(true, centre - 48), (false, centre + 48)] {
            text(ps2Text(isYes ? "Yes" : "No"), x, y, task.isYes == isYes ? Ink.selected : Ink.unselected, 0.75, .centre, room: 90, alpha: alpha)
            guard task.isAsking else { continue }
            spot([x - 46, y - 8], [x + 46, y + 38]) { [controller] in
                if task.isYes != isYes { controller.move(isYes ? -1 : 1, 0) }
                controller.confirm()
            }
        }
    }

    /// Format now? and how it goes, in the card's own page.
    private func formatting(_ task: PS2CardTask) {
        if task.isAsking {
            text(ps2Text("Unformatted."), 320, 176, Ink.text, 0.8, .centre, room: 560)
            text(ps2Text("Format now?"), 320, 209, Ink.text, 0.8, .centre, room: 560)
            yesNo(task, 320, 254, pageAlpha)
        } else if let foot = task.footLine {
            for (index, line) in words.wrap(foot, scale: 0.75, room: 480).prefix(3).enumerated() {
                text(line, 320, 206 + Float(index) * 28, Ink.text, 0.75, .centre)
            }
        }
    }

    /// The line at the foot of a page at work, breathing as the console's does.
    private func footLine(_ line: String) {
        text(line, 320, 353, Ink.text, 0.75, .centre, room: 560, alpha: pageAlpha * (0.6 + 0.4 * cos(frame / 69 * 2 * .pi)))
    }

    /// A save's Information: the BIOS's five rows under the save's name.
    private func information(_ level: PS2Controller.Level) {
        let ink = SIMD3<Float>(repeating: 191)
        guard case .save(let card, let folder)? = level.node.art else { return }
        topBar()
        let lines = art.save(card: card, folder: folder)?.sys?.titleLines.filter { !$0.isEmpty } ?? [level.node.title]
        for (index, line) in lines.prefix(2).enumerated() { text(line, 268, 93 + Float(index) * 34, [219, 219, 0], 1, room: 360) }
        for (index, node) in level.children.enumerated() {
            let y = 167.125 + Float(index) * 30
            text(node.title, 250, y, ink, 0.6875, .right, room: 238)
            text(node.value() ?? "", 268, y, ink, 0.6875, room: 360)
        }
        art.drawSave(card: card, folder: folder, at: [211, 112], size: 70, isChosen: true, ui: self)
        hints([(.circle, ps2Text("Back"))])
    }

    // MARK: Text

    private func pageOfText(_ level: PS2Controller.Level, isInBrowser: Bool) {
        if isInBrowser {
            shade(0.35)
            name(level.node.title)
        } else {
            shade(0.72)
            text(level.node.title, 320, 40, Ink.title, 0.9, .centre, room: 560)
        }
        let top: Float = 92, bottom: Float = 384
        var lines: [(item: Int, text: String, ink: SIMD3<Float>, scale: Float, height: Float, isCentred: Bool)] = []
        for (index, node) in level.children.enumerated() {
            guard case .line(let style) = node.kind else {
                lines.append((index, node.title, index == level.focus ? Ink.selected : Ink.unselected, 0.75, 36, true))
                continue
            }
            if style == .picture {
                lines.append((index, "", Ink.text, 1, 170, false))
                continue
            }
            let (scale, ink): (Float, SIMD3<Float>) = switch style {
            case .heading: (0.75, Ink.title)
            case .dim: (0.55, Ink.dim)
            case .body, .picture: (0.6, Ink.text)
            }
            lines += words.wrap(node.title, scale: scale, room: 540).map { (index, $0, ink, scale, 31.2 * scale, false) }
            lines.append((index, "", ink, scale, 8, false))
        }
        level.maxScroll = max(0, lines.reduce(0) { $0 + $1.height } - (bottom - top))
        if level.shownFocus != level.focus, level.focused?.isLine == false {
            let from = lines.prefix { $0.item < level.focus }.reduce(0) { $0 + $1.height }
            level.scroll = max(min(level.scroll, from - 8), from + 44 - (bottom - top))
        }
        level.shownFocus = level.focus
        level.scroll = min(max(level.scroll, 0), level.maxScroll)
        var y = top - level.scroll
        gl.clip(top...bottom)
        for line in lines {
            if y + line.height > top - 20, y < bottom {
                text(line.text, line.isCentred ? 320 : 50, y, line.ink, line.scale, line.isCentred ? .centre : .left, room: 540)
                if line.isCentred { spot([50, y], [590, y + line.height]) { [weak self] in self?.choose(level, line.item) } }
                if case .line(.picture) = level.children[line.item].kind {
                    art.drawPicture(level.children[line.item].art, from: [170, y + 4], to: [470, y + 166], ui: self)
                }
            }
            y += line.height
        }
        gl.clip(nil)
        if level.scroll > 0.5 { arrow([612, top + 1], [0, -1], length: 9, half: 7) }
        if level.scroll < level.maxScroll - 0.5 { arrow([612, bottom - 1], [0, 1], length: 9, half: 7) }
        hints(standardHints(level))
    }

    /// Version Information, beside the main menu's orbs as the BIOS has it.
    private func version(_ level: PS2Controller.Level, _ shown: Float) {
        text(level.node.title, 443, 153, Ink.title, 0.8, .centre, room: 300, alpha: shown)
        for (index, node) in level.children.enumerated() {
            let y = 220 + Float(index) * 22.4
            text(node.title, 431, y, index == level.focus ? Ink.selected : Ink.dim, 0.6, .right, room: 130, alpha: shown)
            text(node.value() ?? "", 456, y, Ink.text, 0.6, room: 162, alpha: shown)
            spot([300, y + 2], [628, y + 24]) { [weak self] in self?.choose(level, index) }
        }
        // The other rows only say what they are.
        hints((level.focused?.folder == nil ? [] : [(.cross, ps2Text("Enter"))]) + [(.circle, ps2Text("Back"))], alpha: shown)
    }
}
#endif
