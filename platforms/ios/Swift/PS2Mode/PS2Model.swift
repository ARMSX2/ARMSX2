// PS2Model.swift — PS2 Mode's lists, and where the player is in them
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import UIKit

/// A choice offered on an item (what Triangle brings up), or a dialog's button. A `direct` one that is
/// alone is done at once, and the hint says what it is.
struct PS2Option {
    let title: String
    var direct = false
    let action: @MainActor () -> Void
}

/// How a setting is changed: switched, picked from a list, moved along a range, typed, stepped in place,
/// or set field by field as the console's clock is.
enum PS2Editor {
    case toggle(get: @MainActor () -> Bool, set: @MainActor (Bool) -> Void)
    case choice(labels: [String], get: @MainActor () -> Int, set: @MainActor (Int) -> Void)
    case range(ClosedRange<Double>, step: Double, get: @MainActor () -> Double, set: @MainActor (Double) -> Void,
               format: @MainActor (Double) -> String)
    /// A secret one (a password) starts empty and shows as dots.
    case text(get: @MainActor () -> String, set: @MainActor (String) -> Void, isSecret: Bool = false)
    case step(@MainActor (Int) -> Void)
    case clock(start: @MainActor () -> Date, set: @MainActor (Date) -> Void)
}

/// What a Browser item shows.
enum PS2Art {
    case game(ISOEntry)
    /// A memory card in the Browser's slot 1 or 2, or 0 in the memory card manager.
    case card(slot: Int, file: URL)
    /// A save's folder on a memory card.
    case save(card: URL, folder: String)
    /// A picture, loaded once by its key.
    case picture(key: String, load: @Sendable () async -> UIImage?)
    /// A video by a picture from it, wider than an icon.
    case video(key: String, load: @Sendable () async -> UIImage?)
    /// A save's 3D icon from elsewhere than a card, turning while chosen; loaded once by its key.
    case icon(key: String, load: @Sendable () async -> (icon: PS2Icon, sys: PS2IconSys?)?)
    /// A disc, by the BIOS's own model of it.
    case disc(PS2Disc)

    /// A picture from the web.
    static func web(_ url: URL) -> PS2Art {
        .picture(key: url.absoluteString) { await download(url) }
    }

    static func download(_ url: URL) async -> UIImage? {
        try? await find(url)
    }

    /// Nil when the address has no picture; throws when it could not be asked.
    static func find(_ url: URL) async throws -> UIImage? {
        let (data, answer) = try await URLSession.shared.data(from: url), status = (answer as? HTTPURLResponse)?.statusCode ?? 200
        if status == 404 || status == 410 { return nil }
        guard status == 200 else { throw URLError(.badServerResponse) }
        return thumbnail(CGImageSourceCreateWithData(data as CFData, nil))
    }

    static func thumbnail(_ source: CGImageSource?) -> UIImage? {
        let options = [kCGImageSourceCreateThumbnailFromImageAlways: true, kCGImageSourceThumbnailMaxPixelSize: 512,
                       kCGImageSourceCreateThumbnailWithTransform: true] as CFDictionary
        return source.flatMap { CGImageSourceCreateThumbnailAtIndex($0, 0, options) }.map { UIImage(cgImage: $0) }
    }
}

/// The BIOS's names for its disc models.
enum PS2Disc: String {
    case audio = "ICOBDISC", dvd = "ICOBDVDD"
}

enum PS2Layout {
    case list, grid, detail, rows, text, info, version
    /// A CD's tracks, and its player.
    case cd, cdPlay, dvd, dvdSetup
}

/// A list that opens inside another. Its children are read as it opens, and again by `reload`.
@MainActor
final class PS2Folder {
    let layout: PS2Layout
    /// What the open list as a whole offers; Triangle shows it with the focused item's.
    var tools: @MainActor () -> [PS2Option] = { [] }
    /// What those are called, where that is not the item's or the list's own name.
    var toolsTitle: String?
    /// A line under a grid's items.
    var footnote: String?
    var onOpen: (@MainActor () -> Void)?
    var onClose: (@MainActor () -> Void)?
    /// The settings pane whose rows fill this list, composed out of sight while it is open.
    var pane: PS2SettingsHost.Source?
    let children: @MainActor () -> [PS2Node]

    init(_ layout: PS2Layout = .list, children: @escaping @MainActor () -> [PS2Node]) {
        (self.layout, self.children) = (layout, children)
    }
}

/// Something PS2 Mode lists: in System Configuration, the Browser, or a page.
struct PS2Node {
    enum LineStyle {
        case heading, body, dim
        /// The line's art, in a page of text.
        case picture
    }

    enum Kind {
        case action(@MainActor () -> Void)
        case folder(PS2Folder)
        /// Read, not chosen.
        case line(LineStyle)
        case setting(PS2Editor)
        case game(ISOEntry, launch: @MainActor () -> Void, options: @MainActor () -> Void)
    }

    let key: String
    let title: String
    let kind: Kind
    /// The second line, read as it is drawn: a setting's value.
    var value: @MainActor () -> String? = { nil }
    /// At more length, what it does.
    var details: String?
    var options: [PS2Option] = []
    var art: PS2Art?
    var isEnabled = true

    var isLine: Bool { if case .line = kind { true } else { false } }
    var folder: PS2Folder? { if case .folder(let folder) = kind { folder } else { nil } }
    var editor: PS2Editor? { if case .setting(let editor) = kind { editor } else { nil } }

    static func line(_ key: String, _ text: String, _ style: LineStyle = .body) -> PS2Node {
        PS2Node(key: key, title: text, kind: .line(style))
    }

    static func picture(_ key: String, _ art: PS2Art) -> PS2Node {
        PS2Node(key: key, title: "", kind: .line(.picture), art: art)
    }

    /// `text` as a page's lines, one for each paragraph.
    static func paragraphs(_ key: String, _ text: String, _ style: LineStyle = .body) -> [PS2Node] {
        text.replacing("\r", with: "").split(separator: /\n\s*\n/).enumerated().compactMap { index, part in
            let part = part.trimmingCharacters(in: .whitespacesAndNewlines)
            return part.isEmpty ? nil : line("\(key).\(index)", part, style)
        }
    }
}

/// Where PS2 Mode is past its main menu: the lists open one inside another, and the editor, options,
/// dialog or keyboard on top. The scene draws from it every frame; the controller and touch drive it.
@MainActor
final class PS2Controller {
    enum Sound {
        case step, sideways, enter, back, error, openCard, panelOpen, panelClose
    }

    final class Level {
        fileprivate(set) var node: PS2Node
        fileprivate(set) var children: [PS2Node]
        var focus: Int
        /// How far a page of text is scrolled, and the furthest it goes; the page sets the latter.
        var scroll: Float = 0, maxScroll: Float = 0
        /// The choice a page of text last scrolled to.
        var shownFocus = -1

        fileprivate init(_ node: PS2Node, _ children: [PS2Node]) {
            (self.node, self.children) = (node, children)
            focus = children.firstIndex { !$0.isLine } ?? 0
        }

        var folder: PS2Folder { node.folder! }
        var focused: PS2Node? { children.indices.contains(focus) ? children[focus] : nil }
        /// Each item's row and place on the Browser's page of memory cards: the cards along the top, the
        /// discs under them. Nil on any other page.
        var discPage: [(row: Int, column: Int)]? {
            func isDisc(_ node: PS2Node) -> Bool { if case .disc? = node.art { true } else { false } }
            guard node.key == PS2Controller.browser, children.contains(where: isDisc) else { return nil }
            let cards = children.count { !isDisc($0) }
            return children.indices.map { $0 < cards ? (0, $0) : (1, $0 - cards) }
        }
    }

    struct Editing {
        let node: PS2Node
        var choice = 0
        var value = 0.0
    }

    struct Options {
        let title: String
        let options: [PS2Option]
        var focus = 0
    }

    struct Dialog {
        let message: String
        let buttons: [PS2Option]
        var focus = 0
        var scroll = 0, maxScroll = 0
    }

    /// Work under way, as the console shows a copy: the words over a bar. No fraction is work whose
    /// length is unknown; with `onCancel`, Circle stops it.
    final class Progress {
        let message: String
        let onCancel: (() -> Void)?
        var fraction: Double?
        var detail: String?

        fileprivate init(_ message: String, _ onCancel: (() -> Void)?) { (self.message, self.onCancel) = (message, onCancel) }
    }

    nonisolated static let browser = "browser", systemConfiguration = "sysconf"

    var levels: [Level] = []
    private(set) var editing: Editing?
    private(set) var options: Options?
    var dialog: Dialog?
    private(set) var keyboard: PS2Keyboard?
    private(set) var progress: Progress?
    /// Something else listens to the controller: a button being bound, Controller Preview, a file picker.
    var isPadTaken = false
    /// A Copy, Delete or Format asked and done on its own page, as the BIOS does them; it takes the buttons.
    var cardTask: PS2CardTask?
    /// The frame the Browser or System Configuration started its way out to the main menu.
    private(set) var leavingSince: Float?
    /// A memory card flying at the player before its saves open, or back to its place after.
    private(set) var cardFlight: (node: PS2Node, index: Int, opening: Bool, since: Float)?
    /// The scene's clock, in console fields, set before each frame.
    var frame: Float = 0
    var asksBeforeLeaving: @MainActor () -> Bool = { true }
    var onSound: (Sound) -> Void = { _ in }
    /// The lists open, or what fills them, changed.
    var onLevels: () -> Void = {}

    var layout: PS2Layout? { levels.last?.folder.layout }
    var isBusy: Bool {
        editing != nil || options != nil || dialog != nil || keyboard != nil || cardTask != nil || progress != nil
    }

    // MARK: Lists

    /// Reads the open list again, keeping the cursor on its item.
    func reload() {
        guard let level = levels.last else { return }
        // The folder anew from the list below, for a title or options that changed with it; not one
        // that read something as it opened.
        if levels.count > 1 {
            let below = levels[levels.count - 2]
            if level.folder.pane == nil, below.folder.pane == nil, level.folder.onOpen == nil {
                below.children = below.folder.children()
                below.focus = min(below.focus, max(below.children.count - 1, 0))
                if let fresh = below.children.first(where: { $0.key == level.node.key }), fresh.folder != nil { level.node = fresh }
            }
        }
        let key = level.focused?.key, wasEmpty = level.children.isEmpty
        level.children = level.folder.children()
        if let key, let index = level.children.firstIndex(where: { $0.key == key }) {
            level.focus = index
        } else if wasEmpty {
            level.focus = level.children.firstIndex { !$0.isLine } ?? 0
        } else {
            level.focus = min(level.focus, max(level.children.count - 1, 0))
            if level.focused?.isLine == true, let first = level.children.firstIndex(where: { !$0.isLine }) { level.focus = first }
        }
    }

    /// Opens `node`'s list over what is open; nothing in it is an error, unless a settings pane fills it.
    @discardableResult
    func push(_ node: PS2Node, sound: Sound? = .enter) -> Bool {
        guard let folder = node.folder else { return false }
        folder.onOpen?()
        let children = folder.children()
        guard !children.isEmpty || folder.pane != nil else {
            if sound != nil { onSound(.error) }
            return false
        }
        if let sound { onSound(sound) }
        levels.append(Level(node, children))
        onLevels()
        return true
    }

    /// Closes the lists opened above `depth`.
    func close(to depth: Int) {
        guard levels.count > max(depth, 0) else { return }
        while levels.count > max(depth, 0) { levels.removeLast().folder.onClose?() }
        reload()
        onLevels()
    }

    func closeAll() {
        dropPanels()
        close(to: 0)
    }

    /// Closes a question, the options or a value being changed, as Circle would.
    func dropPanels() {
        (leavingSince, cardFlight, options, editing, keyboard, progress) = (nil, nil, nil, nil, nil, nil)
        PS2Clock.editing = nil
        dialog = nil
    }

    // MARK: Asking and telling

    func type(_ title: String, _ text: String = "", isSecret: Bool = false, done: @escaping @MainActor (String) -> Void) {
        onSound(.enter)
        keyboard = PS2Keyboard(title: title, text: text, isSecret: isSecret, done: done)
    }

    /// Asks as the console does before it formats or deletes: the cursor starts on No.
    func ask(_ message: String, onYes: @escaping @MainActor () -> Void) {
        choose(message, [PS2Option(title: ps2Text("Yes"), action: onYes), PS2Option(title: ps2Text("No")) {}], focus: 1)
    }

    func choose(_ message: String, _ buttons: [PS2Option], focus: Int = 0) {
        onSound(.enter)
        dialog = Dialog(message: message, buttons: buttons, focus: focus)
    }

    func startProgress(_ message: String, onCancel: (() -> Void)? = nil) -> Progress {
        let shown = Progress(message, onCancel)
        progress = shown
        return shown
    }

    /// Takes `shown` down, if it is still the one showing.
    func finish(_ shown: Progress) {
        if progress === shown { progress = nil }
    }

    /// Runs `work` off the main thread under a bar.
    func work<T: Sendable>(_ message: String, _ work: @escaping @Sendable () -> T) async -> T {
        let shown = startProgress(message)
        defer { finish(shown) }
        return await Task.detached(priority: .userInitiated, operation: work).value
    }

    func tell(_ message: String, isError: Bool = true) {
        onSound(isError ? .error : .enter)
        dialog = Dialog(message: message, buttons: [PS2Option(title: ps2Text("OK")) {}])
    }

    /// Done on the keyboard, whatever key the cursor is on.
    func finishTyping() {
        guard let keyboard else { return }
        self.keyboard = nil
        onSound(.enter)
        keyboard.finish()
        reload()
    }

    func show(_ title: String, _ list: [PS2Option]) {
        options = Options(title: title, options: list)
    }

    // MARK: The buttons

    func focus(_ index: Int, sideways: Bool = false) {
        guard let level = levels.last, level.children.indices.contains(index), index != level.focus else { return }
        level.focus = index
        onSound(sideways ? .sideways : .step)
    }

    func focusOption(_ index: Int) {
        guard let count = options?.options.count, (0..<count).contains(index) else { return }
        options?.focus = index
    }

    func focusButton(_ index: Int) {
        guard let count = dialog?.buttons.count, (0..<count).contains(index) else { return }
        dialog?.focus = index
    }

    func choose(_ index: Int) { editing?.choice = index }

    /// The directions; `columns` is how many items a row of the open list holds.
    func move(_ dx: Int, _ dy: Int, columns: Int = 1) {
        guard leavingSince == nil, cardFlight == nil, progress == nil else { return }
        if let cardTask { return cardTask.move(self, dx) }
        if let keyboard {
            if keyboard.move(dx, dy) { onSound(dx != 0 ? .sideways : .step) }
            return
        }
        if var shown = dialog {
            if dy != 0, shown.maxScroll > 0 {
                shown.scroll = min(max(shown.scroll + dy, 0), shown.maxScroll)
            } else {
                shown.focus = min(max(shown.focus + (dx != 0 ? dx : dy), 0), max(shown.buttons.count - 1, 0))
            }
            if shown.scroll != dialog?.scroll || shown.focus != dialog?.focus { onSound(.sideways) }
            dialog = shown
            return
        }
        if let shown = options {
            let next = min(max(shown.focus + dy, 0), max(shown.options.count - 1, 0))
            if next != shown.focus {
                options?.focus = next
                onSound(.step)
            }
            return
        }
        if editing != nil { return edit(dx, dy) }
        guard let level = levels.last, !level.children.isEmpty else { return }
        if let cells = level.discPage, cells.indices.contains(level.focus) {
            let from = cells[level.focus]
            let to = dx != 0 ? cells.firstIndex { $0 == (from.row, from.column + dx) }
                : cells.indices.filter { cells[$0].row == from.row + dy }.min { abs(cells[$0].column - from.column) < abs(cells[$1].column - from.column) }
            if let to { focus(to, sideways: dx != 0) }
            return
        }
        if columns > 1 {
            return focus(level.focus + (dx != 0 ? dx : dy * columns), sideways: dx != 0)
        }
        guard dy != 0 else { return }
        var index = level.focus + dy
        while level.children.indices.contains(index), level.children[index].isLine { index += dy }
        if level.children.indices.contains(index) {
            focus(index)
        } else if level.folder.layout == .text {
            level.scroll = min(max(level.scroll + Float(dy) * 40, 0), level.maxScroll)
        }
    }

    private func edit(_ dx: Int, _ dy: Int) {
        guard var edited = editing, let editor = current(edited).editor else { return }
        let along = dx != 0 ? dx : -dy
        switch editor {
        case .range(let bounds, let step, _, let set, _):
            let next = min(max(edited.value + Double(along) * step, bounds.lowerBound), bounds.upperBound)
            guard next != edited.value else { return }
            edited.value = next
            set(next)
        case .step(let step):
            guard along != 0 else { return }
            step(along)
            reload()
        case .clock:
            let fields = PS2Clock.fields
            if dx != 0 {
                let next = min(max(edited.choice + dx, 0), fields.count - 1)
                guard next != edited.choice else { return }
                edited.choice = next
            } else if let date = PS2Clock.editing {
                // Up counts on, as the console's does.
                PS2Clock.editing = PS2Clock.step(date, fields[edited.choice], by: -dy)
            }
        case .toggle, .choice:
            var count = 2
            if case .choice(let labels, _, _) = editor { count = labels.count }
            let next = min(max(edited.choice + (dx != 0 ? dx : dy), 0), max(count - 1, 0))
            guard next != edited.choice else { return }
            edited.choice = next
        case .text: return
        }
        editing = edited
        onSound(dx != 0 ? .sideways : .step)
    }

    /// The setting being changed as the open list has it now.
    private func current(_ edited: Editing) -> PS2Node {
        levels.last?.children.first { $0.key == edited.node.key && $0.editor != nil } ?? edited.node
    }

    func confirm() {
        guard leavingSince == nil, cardFlight == nil, progress == nil else { return }
        if let cardTask { return cardTask.confirm(self) }
        if let keyboard {
            if keyboard.isOnDone { return finishTyping() }
            onSound(.enter)
            keyboard.press()
            return
        }
        if let shown = dialog {
            dialog = nil
            onSound(.enter)
            if shown.buttons.indices.contains(shown.focus) { shown.buttons[shown.focus].action() }
            return reload()
        }
        if let shown = options {
            options = nil
            onSound(.enter)
            if shown.options.indices.contains(shown.focus) { shown.options[shown.focus].action() }
            return reload()
        }
        if let edited = editing {
            switch current(edited).editor {
            case .toggle(_, let set): set(edited.choice == 0)
            case .choice(_, _, let set): set(edited.choice)
            case .range(_, _, _, let set, _): set(edited.value)
            case .clock(_, let set): PS2Clock.editing.map(set)
            default: break
            }
            editing = nil
            PS2Clock.editing = nil
            onSound(.enter)
            return reload()
        }
        if let node = levels.last?.focused { open(node) }
    }

    /// What Cross does on `node`.
    func open(_ node: PS2Node) {
        guard node.isEnabled else { return onSound(.error) }
        switch node.kind {
        case .action(let action):
            onSound(.enter)
            action()
            reload()
        case .folder:
            if case .card? = node.art, let level = levels.last, level.folder.layout == .grid {
                // The card flies at the player first, and its saves open after.
                onSound(.openCard)
                cardFlight = (node, level.focus, true, frame)
            } else {
                push(node)
            }
        case .game(_, let launch, _):
            onSound(.enter)
            launch()
        case .line: break
        case .setting(let editor):
            if case .text(let get, let set, let isSecret) = editor {
                return type(node.title, isSecret ? "" : get(), isSecret: isSecret) { [weak self] in
                    set($0)
                    self?.reload()
                }
            }
            onSound(.enter)
            var edited = Editing(node: node)
            switch editor {
            case .toggle(let get, _): edited.choice = get() ? 0 : 1
            case .choice(let labels, let get, _): edited.choice = min(max(get(), 0), max(labels.count - 1, 0))
            case .range(_, _, let get, _, _): edited.value = get()
            case .clock(let start, _): PS2Clock.editing = start()
            case .step, .text: break
            }
            editing = edited
        }
    }

    /// Circle: the top thing open closes; false when the main menu is showing.
    func back() -> Bool {
        if leavingSince != nil || cardFlight != nil { return true }
        if let shown = progress {
            guard let cancel = shown.onCancel else { return true }
            progress = nil
            onSound(.back)
            cancel()
            return true
        }
        if let cardTask {
            cardTask.back(self)
            return true
        }
        if let keyboard {
            // Circle takes a letter back, and leaves once there is none.
            if !keyboard.erase() { self.keyboard = nil }
        } else if dialog != nil {
            dialog = nil
        } else if options != nil {
            options = nil
        } else if editing != nil {
            editing = nil
            PS2Clock.editing = nil
        } else if let root = levels.first, levels.count == 1, [Self.browser, Self.systemConfiguration].contains(root.node.key) {
            if root.node.key == Self.browser, asksBeforeLeaving() {
                ask("\(ps2Text("Leave the Browser?"))\n\(ps2Text("You can turn this prompt off in Browser Settings."))") { [weak self] in self?.startLeaving() }
                return true
            }
            startLeaving()
        } else if levels.count > 0 {
            let closed = levels.removeLast()
            closed.folder.onClose?()
            if case .card? = closed.node.art, let level = levels.last, level.folder.layout == .grid {
                cardFlight = (closed.node, level.focus, false, frame)
            }
            reload()
            onLevels()
        } else {
            return false
        }
        onSound(.back)
        return true
    }

    private func startLeaving() { leavingSince = frame }

    /// The way out is over: the main menu is back.
    func finishLeaving() {
        guard leavingSince != nil else { return }
        leavingSince = nil
        close(to: 0)
    }

    func finishCardFlight() {
        guard let flight = cardFlight else { return }
        cardFlight = nil
        if flight.opening { push(flight.node, sound: nil) }
    }

    /// Triangle: what the focused item and the open list offer.
    func openOptions() {
        guard !isBusy, leavingSince == nil, cardFlight == nil, let level = levels.last else { return }
        let node = level.focused
        if case .game(_, _, let options)? = node?.kind {
            onSound(.enter)
            return options()
        }
        let own = node?.options ?? [], list = own + level.folder.tools()
        guard !list.isEmpty else { return onSound(.error) }
        onSound(.enter)
        if list.count == 1, list[0].direct {
            list[0].action()
            return reload()
        }
        show(level.folder.toolsTitle ?? (own.isEmpty ? level.node.title : node?.title ?? ""), list)
    }
}

/// The app's own words in its chosen language.
@MainActor
func ps2Text(_ key: String) -> String { SettingsStore.shared.localized(key) }

@MainActor
func ps2Text(_ key: String, _ arguments: CVarArg...) -> String {
    String(format: SettingsStore.shared.localized(key), arguments: arguments)
}
#endif
