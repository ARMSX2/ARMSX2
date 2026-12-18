package com.armsx2.ui.ps2

import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import com.armsx2.GameInfo
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str

/**
 * A choice offered on an item (what Triangle brings up), or a dialog's button. [direct]: when it is
 * the only one, Triangle does it at once and its hint says what it is (a save's Information).
 */
class Ps2Option(val title: String, val direct: Boolean = false, val action: () -> Unit)

/** How a setting is changed: switched, picked from a list, or moved along a range. */
sealed class Ps2Editor {
    class Toggle(val get: () -> Boolean, val set: (Boolean) -> Unit) : Ps2Editor()

    class Choice(val labels: List<String>, val get: () -> Int, val set: (Int) -> Unit) : Ps2Editor()

    class Range(
        val min: Float,
        val max: Float,
        val step: Float,
        val get: () -> Float,
        val set: (Float) -> Unit,
        val format: (Float) -> String,
    ) : Ps2Editor()

    /** Typed on PS2 Mode's keyboard: [get] is what is there now, [set] takes what was typed. */
    class Text(val get: () -> String, val set: (String) -> Unit, val password: Boolean = false) : Ps2Editor()

    /** Stepped in place (the quick menu's cycling rows): Left and Right step it at once, Cross closes it. */
    class Step(val step: (Int) -> Unit) : Ps2Editor()

    /**
     * Clock Adjustment: a date and time set field by field from [start], as the console's is (Left
     * and Right between the fields, Up and Down to change one); Cross gives it to [set], Circle
     * leaves it as it was. The value being set is [Ps2Clock.editing].
     */
    class Clock(val start: () -> Long, val set: (Long) -> Unit) : Ps2Editor()
}

/** How a line of a page is drawn: a heading, body text, a quieter note, or a picture. */
enum class Ps2LineStyle { HEADING, BODY, DIM, IMAGE }

/** Something PS2 Mode lists: in System Configuration's lists, the Browser's rows, or an options list. */
sealed class Ps2Node(val key: String, val title: String) {
    /** Second line under the title (for a setting, its value). */
    open val subtitle: String? get() = null

    class Action(
        key: String,
        title: String,
        private val sub: String? = null,
        val options: List<Ps2Option> = emptyList(),
        /** What it shows in the Browser (a save's icon), if anything. */
        val art: Ps2Art? = null,
        /** What it does, at more length (Square shows it in a list of rows). */
        val description: String? = null,
        /** Its second line read as it is drawn, for one that the action itself changes. */
        private val subNow: (() -> String?)? = null,
        val onConfirm: () -> Unit,
    ) : Ps2Node(key, title) {
        override val subtitle: String? get() = subNow?.invoke() ?: sub
    }

    /**
     * Opens a list of its own. A [live] list is read again as it is drawn, so it follows what it
     * shows (a settings tab's rows appearing and going as they are set); [host] is composed out of
     * sight while the list is open, for the settings tab whose rows the list shows ([Ps2Collector]).
     */
    class Folder(
        key: String,
        title: String,
        private val sub: String? = null,
        val live: Boolean = false,
        val host: (@Composable () -> Unit)? = null,
        val options: List<Ps2Option> = emptyList(),
        val layout: Ps2Layout = Ps2Layout.LIST,
        /** What it shows in the Browser (a memory card), or what its detail is of (a game). */
        val art: Ps2Art? = null,
        /** Run when its list is closed (a game's settings put the global scope back). */
        val onClose: (() -> Unit)? = null,
        /** What the open list as a whole offers (New, Import): Triangle shows them with the focused item's. */
        val tools: List<Ps2Option> = emptyList(),
        /** A line under a grid's items, read while it is open (what files a player plays). */
        val footnote: String? = null,
        /** Run as its list is opened (a disc reading its folders again). */
        val onOpen: (() -> Unit)? = null,
        val children: () -> List<Ps2Node>,
    ) : Ps2Node(key, title) {
        override val subtitle: String? get() = sub
    }

    /** A line of a page (News, About, a description): read, not chosen. [image] shows a picture. */
    class Line(
        key: String,
        text: String,
        val style: Ps2LineStyle = Ps2LineStyle.BODY,
        val image: Ps2Art.Image? = null,
    ) : Ps2Node(key, text)

    /** Opens one of the app's own screens in a panel, for what is more than a list. */
    class Panel(
        key: String,
        title: String,
        private val sub: String? = null,
        val content: @Composable (close: () -> Unit) -> Unit,
    ) : Ps2Node(key, title) {
        override val subtitle: String? get() = sub
    }

    class Setting(
        key: String,
        title: String,
        val editor: Ps2Editor,
        val value: () -> String,
        val description: String? = null,
        /** Who set it for this game: 0 nobody, 1 the game database, 2 the player (the settings screen's marks). */
        val mark: Int = 0,
        val options: List<Ps2Option> = emptyList(),
    ) : Ps2Node(key, title) {
        override val subtitle: String? get() = value()
    }

    /** A game in the Browser: Cross plays it, Triangle (or a long press) brings up its options. */
    class Game(
        val game: GameInfo,
        title: String,
        private val sub: String?,
        val onLaunch: () -> Unit,
        val onOptions: () -> Unit,
    ) : Ps2Node(game.uri.toString(), title) {
        override val subtitle: String? get() = sub
    }
}

/**
 * Where PS2 Mode is past its main menu: the lists open one inside another (the Browser, System
 * Configuration and what they open), and the editor, options, panel or dialog on top. Everything
 * here is snapshot state, so the screen redraws on any change and the pad, touch and code can all
 * drive it.
 */
class Ps2Controller {
    /**
     * An open list. It keeps the folder it was opened from only until the menus are built again:
     * reading [children] first finds the folder anew by its key, so a list follows what it shows
     * without being closed and opened again.
     */
    class Level(node: Ps2Node, children: List<Ps2Node>, focus: Int, live: (() -> List<Ps2Node>)? = null) {
        var node: Ps2Node = node
            private set
        private var fixed = children
        private var live = live
        internal var owner: Ps2Controller? = null
        val children: List<Ps2Node>
            get() {
                owner?.refresh(this)
                return own
            }
        internal val own: List<Ps2Node> get() = live?.invoke() ?: fixed
        var focus by mutableIntStateOf(focus)

        internal fun adopt(fresh: Ps2Node) {
            if (fresh === node) return
            // A list with a hidden host is filled by that host, which stays the one composed for
            // this list: a fresh copy of the folder may be reading another collector, never filled.
            if ((node as? Ps2Node.Folder)?.host != null) return
            node = fresh
            if (fresh is Ps2Node.Folder) {
                if (fresh.live) live = fresh.children else { live = null; fixed = fresh.children() }
            }
        }
    }

    class Editing(val node: Ps2Node.Setting, choice: Int, value: Float) {
        var choice by mutableIntStateOf(choice)
        var value by mutableFloatStateOf(value)
    }

    class Options(val title: String, val options: List<Ps2Option>) {
        var focus by mutableIntStateOf(0)
    }

    /** A question in the console's dialog: [message] over [buttons] side by side (Yes, No). */
    class Dialog(val message: String, val buttons: List<Ps2Option>, focus: Int = 0, val onDismiss: (() -> Unit)? = null) {
        var focus by mutableIntStateOf(focus)
        // A message longer than the screen holds (release notes) scrolls with Up and Down. The
        // furthest it goes is known only where it is laid out, so the dialog layer sets it.
        var scroll by mutableIntStateOf(0)
        @Volatile var maxScroll = 0
    }

    /**
     * Work under way, as the console shows a copy: [message] over a bar. [fraction] below zero is
     * work whose length is unknown; [onCancel] lets Circle stop it.
     */
    class Progress(val message: String, val onCancel: (() -> Unit)? = null) {
        var fraction by mutableFloatStateOf(-1f)
        var detail by mutableStateOf<String?>(null)
    }

    /** Set by the screen each frame: the main menu's entries as they are now. */
    internal var roots: List<Ps2Node> = emptyList()

    val levels = mutableStateListOf<Level>()
    var editing by mutableStateOf<Editing?>(null)
    var options by mutableStateOf<Options?>(null)
    var panel by mutableStateOf<Ps2Node.Panel?>(null)
    var dialog by mutableStateOf<Dialog?>(null)
    var progress by mutableStateOf<Progress?>(null)

    /** A Copy, Delete or Format asked and done in place on its page, as the BIOS does them; it takes the pad. */
    internal var cardTask by mutableStateOf<Ps2CardTask?>(null)

    /**
     * A key wanted as it is, before any menu sees it (a button being bound): true when it was taken.
     * Set and cleared by what asks for it.
     */
    @Volatile var keyCapture: ((android.view.KeyEvent) -> Boolean)? = null

    /** Set by an open panel with a layer of its own: Circle goes to it first; true when it took it. */
    var panelBack: (() -> Boolean)? = null

    /** Point [level] and the lists above it at the folders as the menus have them now. */
    internal fun refresh(level: Level) {
        val depth = levels.indexOf(level)
        if (depth < 0) return
        var list: List<Ps2Node> = roots
        for (i in 0..depth) {
            val l = levels[i]
            // Only a list is taken for a list: an item that opened this one from outside the menus'
            // tree (a screen's opener) may share its key, and is not what the level shows.
            val fresh = list.firstOrNull { it.key == l.node.key }?.takeIf { it is Ps2Node.Folder || it.javaClass == l.node.javaClass } ?: return
            l.adopt(fresh)
            if (i < depth) list = l.own
        }
    }

    /** The item the cursor is on in the open list, or null on the main menu. */
    fun focusedNode(): Ps2Node? {
        val level = levels.lastOrNull() ?: return null
        val children = level.children
        return children.getOrNull(level.focus.coerceAtMost(children.lastIndex))
    }

    val busy: Boolean get() = editing != null || options != null || panel != null || dialog != null || keyboardUp || progress != null || cardTask != null

    /** The app's keyboard is up: it takes the pad, and PS2 Mode draws it in the console's style. */
    val keyboardUp: Boolean get() = com.armsx2.ui.home.LibraryKeyboard.visible.value

    /**
     * Type text on the app's keyboard, drawn in the console's style: [title] over it, [initial] in
     * it; [onDone] gets what was entered when Done is pressed, and nothing happens on Back.
     */
    fun type(title: String, initial: String = "", password: Boolean = false, onDone: (String) -> Unit) {
        Ps2Sounds.play(Ps2Sounds.Sfx.DECIDE)
        com.armsx2.ui.home.LibraryKeyboard.open(
            initial, onChange = {}, placeholder = title, punctuation = true, password = password, onDone = onDone,
        )
    }

    /** Show [message] over a bar until [finish]; the returned progress takes the fraction done. */
    fun startProgress(message: String, onCancel: (() -> Unit)? = null): Progress =
        Progress(message, onCancel).also { progress = it }

    /** Take [p] down, if it is still the one showing. */
    fun finish(p: Progress) {
        if (progress === p) progress = null
    }

    /** Ask [message] with [yes] and [no], as the console asks before it formats or deletes. */
    fun ask(
        message: String,
        yes: String = I18n.get("action.yes"),
        no: String = I18n.get("action.no"),
        focusNo: Boolean = true,
        onNo: (() -> Unit)? = null,
        onYes: () -> Unit,
    ) {
        Ps2Sounds.play(Ps2Sounds.Sfx.OPTION)
        dialog = Dialog(message, listOf(Ps2Option(yes, action = onYes), Ps2Option(no) { onNo?.invoke() }), if (focusNo) 1 else 0, onDismiss = onNo)
    }

    /** Close the lists opened above [depth] (a picker's, once it has its answer). */
    fun closeTo(depth: Int) {
        // Never below none (a change finishing after its lists were closed asks for depth -1).
        while (levels.size > depth.coerceAtLeast(0)) {
            val closed = levels.removeAt(levels.lastIndex)
            (closed.node as? Ps2Node.Folder)?.onClose?.invoke()
        }
    }

    /** Tell [message] with a single OK. */
    fun tell(message: String, error: Boolean = true) {
        Ps2Sounds.play(if (error) Ps2Sounds.Sfx.ERROR else Ps2Sounds.Sfx.DECIDE)
        dialog = Dialog(message, listOf(Ps2Option(I18n.get("action.ok")) {}))
    }

    fun setFocus(index: Int) {
        val level = levels.lastOrNull() ?: return
        val i = index.coerceIn(0, (level.children.size - 1).coerceAtLeast(0))
        if (i != level.focus) {
            level.focus = i
            Ps2Sounds.play(Ps2Sounds.Sfx.CURSOR)
        }
    }

    /**
     * The pad's directions. [columns] is how many items a row of the open list holds (the Browser
     * lays its items out in rows; System Configuration's lists are one column).
     */
    fun move(dx: Int, dy: Int, columns: Int = 1) {
        if (progress != null) return
        cardTask?.let { it.move(this, dx); return }
        // The console steps sideways with one sound and up and down with another; its Yes/No
        // dialogs always step sideways.
        Ps2Sounds.sideways = dx != 0 || dialog != null
        dialog?.let { d ->
            if (dy != 0 && d.maxScroll > 0) {
                val next = (d.scroll + dy).coerceIn(0, d.maxScroll)
                if (next != d.scroll) {
                    d.scroll = next
                    Ps2Sounds.play(Ps2Sounds.Sfx.CURSOR)
                }
                return
            }
            val step = if (dx != 0) dx else dy
            val next = (d.focus + step).coerceIn(0, (d.buttons.size - 1).coerceAtLeast(0))
            if (next != d.focus) {
                d.focus = next
                Ps2Sounds.play(Ps2Sounds.Sfx.CURSOR)
            }
            return
        }
        options?.let { o ->
            if (dy != 0) {
                val next = (o.focus + dy).coerceIn(0, (o.options.size - 1).coerceAtLeast(0))
                if (next != o.focus) {
                    o.focus = next
                    Ps2Sounds.play(Ps2Sounds.Sfx.CURSOR)
                }
            }
            return
        }
        editing?.let { e ->
            when (val ed = live(e).editor) {
                is Ps2Editor.Range -> {
                    val delta = if (dx != 0) dx else -dy
                    if (delta != 0) {
                        val next = (e.value + delta * ed.step).coerceIn(ed.min, ed.max)
                        if (next != e.value) {
                            e.value = next
                            ed.set(next)
                            Ps2Sounds.play(Ps2Sounds.Sfx.CURSOR)
                        }
                    }
                }
                is Ps2Editor.Text -> {}
                is Ps2Editor.Step -> {
                    val delta = if (dx != 0) dx else -dy
                    if (delta != 0) {
                        ed.step(delta)
                        Ps2Sounds.play(Ps2Sounds.Sfx.CURSOR)
                    }
                }
                is Ps2Editor.Clock -> {
                    val fields = Ps2Clock.fields()
                    if (dx != 0) {
                        val next = (e.choice + dx).coerceIn(0, fields.lastIndex)
                        if (next != e.choice) {
                            e.choice = next
                            Ps2Sounds.play(Ps2Sounds.Sfx.CURSOR)
                        }
                    } else if (dy != 0 && Ps2Clock.editing.longValue != 0L) {
                        // Up counts on, as the console's does.
                        Ps2Clock.editing.longValue = Ps2Clock.step(Ps2Clock.editing.longValue, fields[e.choice.coerceIn(0, fields.lastIndex)], -dy)
                        Ps2Now.millis.longValue = Ps2Clock.editing.longValue
                        Ps2Sounds.play(Ps2Sounds.Sfx.CURSOR)
                    }
                }
                is Ps2Editor.Choice, is Ps2Editor.Toggle -> {
                    val count = if (ed is Ps2Editor.Choice) ed.labels.size else 2
                    // The console changes a value with Left and Right ("< value >"); Up and Down too.
                    val step = if (dx != 0) dx else dy
                    if (step != 0) {
                        val next = (e.choice + step).coerceIn(0, (count - 1).coerceAtLeast(0))
                        if (next != e.choice) {
                            e.choice = next
                            Ps2Sounds.play(Ps2Sounds.Sfx.CURSOR)
                        }
                    }
                }
            }
            return
        }
        if (panel != null) return
        val level = levels.lastOrNull() ?: return
        if (columns > 1) {
            val count = level.children.size
            if (count == 0) return
            // From where the cursor is drawn: the list may have shrunk under it (a save deleted, a game hidden).
            val at = level.focus.coerceIn(0, count - 1)
            val next = when {
                dx != 0 -> at + dx
                else -> at + dy * columns
            }
            if (next in 0 until count) setFocus(next)
            return
        }
        if (dy != 0) {
            // A note between items is read, not chosen: the cursor steps over it (a page's lines are
            // what it steps through, so there they count).
            val children = level.children
            // From where the cursor is drawn: a setting can hide rows under it.
            var i = level.focus.coerceIn(0, (children.size - 1).coerceAtLeast(0)) + dy
            while (i in children.indices && children[i] is Ps2Node.Line) i += dy
            if (i in children.indices) setFocus(i)
            // A page past its first or last item to act on (or with none): the rest of its text
            // scrolls into sight, the cursor staying where it is.
            else if (layout == Ps2Layout.TEXT) Ps2Ui.pageStep(level.node.key, dy)
        }
    }

    /**
     * The setting being changed as the open list has it now. A live list builds its rows anew on
     * every read (a settings tab's rows each time it recomposes), so the row Cross opened can hold
     * what was current then: the change goes through the row as it is, found by its key.
     */
    private fun live(e: Editing): Ps2Node.Setting =
        levels.lastOrNull()?.children?.firstOrNull { it.key == e.node.key } as? Ps2Node.Setting ?: e.node

    /** Where the cursor starts in [children]: on the first item that is not a note (a page's first link). */
    private fun firstChoice(children: List<Ps2Node>): Int =
        children.indexOfFirst { it !is Ps2Node.Line }.coerceAtLeast(0)

    fun confirm() {
        if (progress != null) return
        cardTask?.let { it.confirm(this); return }
        dialog?.let { d ->
            val pick = d.buttons.getOrNull(d.focus)
            dialog = null
            Ps2Sounds.play(Ps2Sounds.Sfx.DECIDE)
            pick?.action?.invoke()
            return
        }
        options?.let { o ->
            val pick = o.options.getOrNull(o.focus)
            options = null
            Ps2Sounds.play(Ps2Sounds.Sfx.DECIDE)
            pick?.action?.invoke()
            return
        }
        editing?.let { e ->
            when (val ed = live(e).editor) {
                is Ps2Editor.Toggle -> ed.set(e.choice == 0)
                is Ps2Editor.Choice -> ed.set(e.choice)
                is Ps2Editor.Range -> ed.set(e.value)
                is Ps2Editor.Clock -> Ps2Clock.editing.longValue.takeIf { it != 0L }?.let { ed.set(it) }
                is Ps2Editor.Text, is Ps2Editor.Step -> {}
            }
            editing = null
            Ps2Clock.editing.longValue = 0L
            Ps2Sounds.play(Ps2Sounds.Sfx.DECIDE)
            return
        }
        if (panel != null) return
        open(focusedNode() ?: return)
    }

    /** Act on [node]: what Cross does on it; [silent] when its sound has been played already. */
    fun open(node: Ps2Node, silent: Boolean = false) {
        when (node) {
            is Ps2Node.Action -> {
                Ps2Sounds.play(Ps2Sounds.Sfx.DECIDE)
                node.onConfirm()
            }
            is Ps2Node.Folder -> {
                node.onOpen?.invoke()
                // A page opens at its top.
                if (node.layout == Ps2Layout.TEXT) Ps2Ui.pageScroll.remove(node.key)
                // Into a memory card from the Browser's cards, as the BIOS goes: the card flies at you
                // first, and its saves open after ([Ps2Ui.cardOpening]).
                if (!silent && node.art is Ps2Art.Card && (levels.lastOrNull()?.node as? Ps2Node.Folder)?.layout == Ps2Layout.GRID) {
                    Ps2Sounds.play(Ps2Sounds.Sfx.OPEN_CARD)
                    Ps2Ui.cardOpeningNode = node
                    Ps2Ui.cardOpeningIndex = levels.last().focus
                    Ps2Ui.cardOpening = System.nanoTime()
                    return
                }
                if (node.live) {
                    // Filled as its tab is composed, a frame from now; a list that has its rows already
                    // starts past a note at its top, as any other list does.
                    if (!silent) Ps2Sounds.play(if (node.art is Ps2Art.Card) Ps2Sounds.Sfx.OPEN_CARD else Ps2Sounds.Sfx.DECIDE)
                    val first = firstChoice(runCatching { node.children() }.getOrDefault(emptyList()))
                    levels.add(Level(node, emptyList(), first, node.children).also { it.owner = this })
                    return
                }
                val children = node.children()
                if (children.isEmpty()) {
                    Ps2Sounds.play(Ps2Sounds.Sfx.ERROR)
                    return
                }
                // Opening a memory card in the Browser sweeps as the console's does.
                if (!silent) Ps2Sounds.play(if (node.art is Ps2Art.Card) Ps2Sounds.Sfx.OPEN_CARD else Ps2Sounds.Sfx.DECIDE)
                levels.add(Level(node, children, firstChoice(children)).also { it.owner = this })
            }
            is Ps2Node.Panel -> {
                Ps2Sounds.play(Ps2Sounds.Sfx.DECIDE)
                panel = node
            }
            is Ps2Node.Setting -> {
                val ed = node.editor
                if (ed is Ps2Editor.Text) {
                    type(node.title, ed.get(), ed.password) { ed.set(it) }
                    return
                }
                Ps2Sounds.play(Ps2Sounds.Sfx.DECIDE)
                editing = when (ed) {
                    is Ps2Editor.Toggle -> Editing(node, if (ed.get()) 0 else 1, 0f)
                    is Ps2Editor.Choice -> Editing(node, ed.get().coerceIn(0, (ed.labels.size - 1).coerceAtLeast(0)), 0f)
                    is Ps2Editor.Range -> Editing(node, 0, ed.get())
                    is Ps2Editor.Step -> Editing(node, 0, 0f)
                    is Ps2Editor.Clock -> {
                        Ps2Clock.editing.longValue = ed.start()
                        Ps2Now.millis.longValue = Ps2Clock.editing.longValue
                        Editing(node, 0, 0f)
                    }
                    is Ps2Editor.Text -> return
                }
            }
            is Ps2Node.Line -> {}
            is Ps2Node.Game -> {
                Ps2Sounds.play(Ps2Sounds.Sfx.DECIDE)
                node.onLaunch()
            }
        }
    }

    /** Circle: the top thing open closes; false when nothing was open (the main menu is showing). */
    fun back(): Boolean {
        // A Copy, Delete or Format answers Circle itself (it makes its own sound, or none while it runs).
        cardTask?.let { it.back(this); return true }
        when {
            progress != null -> {
                val p = progress ?: return true
                val cancel = p.onCancel ?: return true
                progress = null
                cancel()
            }
            dialog != null -> {
                val d = dialog
                dialog = null
                d?.onDismiss?.invoke()
            }
            options != null -> options = null
            // A range applies as it moves, so backing out keeps where it was left; a list applies
            // only on Cross, so backing out is a cancel.
            editing != null -> {
                editing = null
                Ps2Clock.editing.longValue = 0L
            }
            panel != null -> if (panelBack?.invoke() != true) panel = null
            // Out of the Browser to the main menu the way the BIOS goes: its light slides off as the
            // room goes dark, and the menu comes back after ([finishLeaving]).
            levels.size == 1 && levels[0].node.key == "browser" && !Ps2InGame.open.value -> {
                if (leavingSince == 0L) {
                    // Asked first unless Browser Settings has the question off; No (or Circle) stays.
                    if (Ps2BrowserLeave.ask.value) {
                        ask("${I18n.get("ps2.browser.leaveAsk")}\n${I18n.get("ps2.browser.leaveHint")}") { leaveBrowser() }
                        return true
                    }
                    leaveBrowser()
                }
            }
            // Out of System Configuration (and Version Information, which stands in its room) the
            // same way: the room plays its way in backwards, and the main menu comes back when it is
            // done ([finishLeaving]).
            levels.size == 1 && levels[0].node.key in ROOM_ROOTS && !Ps2InGame.open.value -> {
                if (leavingSince == 0L) leavingSince = System.nanoTime()
            }
            levels.isNotEmpty() -> {
                val closed = levels.removeAt(levels.lastIndex)
                (closed.node as? Ps2Node.Folder)?.onClose?.invoke()
                // Out of a memory card to the cards it was opened from: the card flies back into its place.
                if ((closed.node as? Ps2Node.Folder)?.art is Ps2Art.Card && (levels.lastOrNull()?.node as? Ps2Node.Folder)?.layout == Ps2Layout.GRID) {
                    Ps2Ui.cardClosingIndex = levels.last().focus
                    Ps2Ui.cardClosing = System.nanoTime()
                }
            }
            else -> return false
        }
        Ps2Sounds.play(Ps2Sounds.Sfx.CANCEL)
        return true
    }

    /** When the Browser started its way out to the main menu (System.nanoTime), or 0. */
    var leavingSince by mutableStateOf(0L)

    /** The Browser starts its way out. The music fades with it and starts again with the main menu, as the console's does. */
    private fun leaveBrowser() {
        if (leavingSince != 0L) return
        leavingSince = System.nanoTime()
        Ps2Music.stop()
    }

    companion object {
        /**
         * The main menu's screens that stand in System Configuration's room and leave it as it does.
         * (Version Information stands beside the main menu's orbs, as the BIOS's, and closes at once.)
         */
        val ROOM_ROOTS = setOf("sysconf")
    }

    /** The Browser's (or System Configuration's) way out is over: it closes, and the main menu comes back. */
    fun finishLeaving() {
        if (leavingSince == 0L) return
        leavingSince = 0L
        if (levels.size == 1 && (levels[0].node.key == "browser" || levels[0].node.key in ROOM_ROOTS)) {
            val closed = levels.removeAt(0)
            (closed.node as? Ps2Node.Folder)?.onClose?.invoke()
        }
    }

    /** Triangle: the focused item's options. */
    fun openOptions() {
        if (busy) return
        val node = focusedNode()
        val list = when (node) {
            is Ps2Node.Game -> {
                Ps2Sounds.play(Ps2Sounds.Sfx.OPTION)
                node.onOptions()
                return
            }
            is Ps2Node.Action -> node.options
            is Ps2Node.Setting -> node.options
            is Ps2Node.Folder -> node.options
            else -> emptyList()
        } + listTools()
        if (list.isEmpty()) {
            Ps2Sounds.play(Ps2Sounds.Sfx.ERROR)
            return
        }
        Ps2Sounds.play(Ps2Sounds.Sfx.OPTION)
        list.singleOrNull()?.takeIf { it.direct }?.let { it.action(); return }
        val title = node?.title?.takeIf { it.isNotEmpty() && list.size > listTools().size } ?: levels.lastOrNull()?.node?.title.orEmpty()
        options = Options(title, list)
    }

    /** What the open list as a whole offers. */
    fun listTools(): List<Ps2Option> = (levels.lastOrNull()?.node as? Ps2Node.Folder)?.tools.orEmpty()

    fun closeAll() {
        leavingSince = 0L
        Ps2Ui.cardOpening = 0L
        Ps2Ui.cardClosing = 0L
        progress = null
        if (keyboardUp) com.armsx2.ui.home.LibraryKeyboard.close()
        dialog?.let { d ->
            dialog = null
            d.onDismiss?.invoke()
        }
        options = null
        editing = null
        Ps2Clock.editing.longValue = 0L
        panel = null
        while (levels.isNotEmpty()) {
            val closed = levels.removeAt(levels.lastIndex)
            (closed.node as? Ps2Node.Folder)?.onClose?.invoke()
        }
    }

    /** The layout of the open list, or null on the main menu. */
    val layout: Ps2Layout? get() = (levels.lastOrNull()?.node as? Ps2Node.Folder)?.layout
}

/** On and Off as PS2 Mode words them. */
@Composable
fun ps2OnOff(): Pair<String, String> = str("common.on") to str("common.off")
