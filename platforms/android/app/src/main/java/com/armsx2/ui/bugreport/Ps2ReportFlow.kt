package com.armsx2.ui.bugreport

import android.text.format.Formatter
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.platform.LocalContext
import com.armsx2.bugreport.BugReport
import com.armsx2.bugreport.HistoryStatus
import com.armsx2.bugreport.ReportCode
import com.armsx2.bugreport.ReportKind
import com.armsx2.bugreport.ReportLimits
import com.armsx2.bugreport.ReportSession
import com.armsx2.bugreport.ReportStage
import com.armsx2.i18n.I18n
import com.armsx2.ui.home.LibraryKeyboard
import com.armsx2.ui.ps2.Ps2Controller
import com.armsx2.ui.ps2.Ps2Layout
import com.armsx2.ui.ps2.Ps2LineStyle
import com.armsx2.ui.ps2.Ps2Node
import com.armsx2.ui.ps2.Ps2Option
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.util.Date

private const val FLOW_KEY = "report.flow"
private const val MINE_KEY = "report.mine"

/**
 * "Report a problem" in PS2 Mode's own screens, driving the same [BugReportFlow] the regular UI's
 * cards drive: what went wrong, the description on the keyboard, what will be sent (with the GS dump
 * and save state switches), and the sending with its code. Circle steps back a screen, as the
 * cards' Back does. Also the prompts around it: the crash prompt, a game that could not start, the
 * GS dump choice, the "preparing" wait, and My reports.
 */
@Composable
internal fun Ps2ReportFlow(controller: Ps2Controller, inGame: Boolean) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    // Levels this flow closes itself, without their Back meaning "a screen back".
    val quiet = remember { booleanArrayOf(false) }
    fun closeQuietly(key: String) {
        val at = controller.levels.indexOfFirst { it.node.key == key }
        if (at < 0) return
        quiet[0] = true
        try { controller.closeTo(at) } finally { quiet[0] = false }
    }

    // An entry point reading the app's state: "Preparing", if it takes a moment.
    val opening = BugReportFlow.opening
    LaunchedEffect(opening) {
        if (!opening) return@LaunchedEffect
        delay(250)
        if (!BugReportFlow.opening) return@LaunchedEffect
        val p = controller.startProgress(I18n.get("bugreport.opening.title") + "\n" + I18n.get("bugreport.opening")) { BugReportFlow.cancelOpening() }
        try { snapshotFlow { BugReportFlow.opening }.first { !it } } finally { controller.finish(p) }
    }

    // A game that could not start: why, and a way to report it.
    val chooseGame = com.armsx2.ui.ps2.ps2LaunchGameAction()
    val boot = BugReport.bootFailure
    LaunchedEffect(boot) {
        val failure = boot ?: return@LaunchedEffect
        val close = { BugReport.bootFailure = null }
        controller.dialog = Ps2Controller.Dialog(
            I18n.get("bugreport.boot.title") + "\n" + failure.message,
            buildList {
                for (action in failure.actions) {
                    add(Ps2Option(I18n.get(action.label)) {
                        close()
                        action.perform(chooseGame.onConfirm)
                    })
                }
                val report = if (failure.actions.isEmpty()) "bugreport.menu.title" else "boot.report"
                if (failure.canReport) add(Ps2Option(I18n.get(report)) {
                    if (BugReportFlow.openForBootFailure(context, failure)) close()
                })
                add(Ps2Option(I18n.get("bugreport.action.close")) { close() })
            },
            focus = if (failure.actions.isEmpty() && failure.canReport) 1 else 0, onDismiss = close,
        )
    }

    // After a crash, outside a game: what closed, and whether to send it.
    val crash = if (inGame) null else BugReport.pendingCrash
    LaunchedEffect(crash) {
        val pending = crash ?: return@LaunchedEffect
        val notNow = {
            BugReport.pendingCrash = null
            com.armsx2.ui.ps2.Ps2Notices.show(I18n.get("bugreport.crash.savedNote"), long = true)
        }
        val message = String.format(
            I18n.get(if (pending.closedBySystem) "bugreport.crash.messageSystem" else "bugreport.crash.message"),
            pending.title.ifBlank { I18n.get("bugreport.crash.unknownGame") },
            pending.driverLabel.ifBlank { I18n.get("bugreport.driver.system") },
        )
        controller.dialog = Ps2Controller.Dialog(
            I18n.get("bugreport.crash.title") + "\n" + message,
            listOf(
                Ps2Option(I18n.get("bugreport.action.sendReport")) { if (BugReportFlow.openForCrash(pending)) BugReport.pendingCrash = null },
                Ps2Option(I18n.get("bugreport.action.notNow")) { notNow() },
            ),
            focus = 0, onDismiss = notNow,
        )
    }

    // The pause menu's GS dump: keep it, or keep it and send it in a report.
    val gs = BugReportFlow.gsDumpChoice
    LaunchedEffect(gs) {
        val choice = gs ?: return@LaunchedEffect
        val dismiss = { BugReportFlow.gsDumpChoice = null }
        controller.dialog = Ps2Controller.Dialog(
            I18n.get("bugreport.gsdump.title") + "\n" + I18n.get("bugreport.gsdump.save.detail") + "\n" + I18n.get("bugreport.gsdump.send.detail"),
            listOf(
                Ps2Option(I18n.get("bugreport.gsdump.save")) { dismiss(); choice.saveOnly() },
                Ps2Option(I18n.get("bugreport.gsdump.send")) { dismiss(); BugReportFlow.openInGame(context, ReportKind.GRAPHICS, keepDumpInSnaps = true) },
                Ps2Option(I18n.get("action.cancel")) { dismiss() },
            ),
            focus = 2, onDismiss = dismiss,
        )
    }

    // My reports, from the working screen.
    val showMine = BugReportFlow.showMyReports
    LaunchedEffect(showMine) {
        if (showMine && controller.levels.none { it.node.key == MINE_KEY }) controller.open(myReports(controller, context, scope) { BugReportFlow.showMyReports = false })
        if (!showMine) closeQuietly(MINE_KEY)
    }

    // The flow itself: a page per screen, opened again as the screen changes.
    val session = BugReportFlow.session
    val stage = BugReportFlow.stage
    LaunchedEffect(session, stage) {
        closeQuietly(FLOW_KEY)
        if (session != null) {
            controller.open(flowPage(controller, context, scope, session, stage) { quiet[0] })
            focusFirstChoice(controller)
        }
    }
    // Circle on a page steps back; with the flow still going, its page comes back for that screen.
    val open = controller.levels.any { it.node.key == FLOW_KEY }
    LaunchedEffect(session, open) {
        if (session != null && !open && BugReportFlow.session === session) {
            controller.open(flowPage(controller, context, scope, session, BugReportFlow.stage) { quiet[0] })
            focusFirstChoice(controller)
        }
    }
    // What will be sent is worked out when the consent screen first shows.
    LaunchedEffect(session, stage) {
        if (session == null || stage != FlowStage.CONSENT) return@LaunchedEffect
        if (session.collector == null && !session.prepareFailed) {
            session.preparing = true
            try { withContext(Dispatchers.IO) { BugReport.prepare(session) } } finally { session.preparing = false }
        }
    }
}

/**
 * A page opens on its first choice (the description to type, the toggles), not on the words above
 * it, so the pad is on something to press; the words stay in sight above it. The page's rows arrive
 * a frame after it opens.
 */
private suspend fun focusFirstChoice(controller: Ps2Controller) {
    var wait = 0
    while (wait++ < 30) {
        val level = controller.levels.lastOrNull()?.takeIf { it.node.key == FLOW_KEY } ?: return
        val rows = level.children
        if (rows.isNotEmpty()) {
            level.focus = rows.indexOfFirst { it !is com.armsx2.ui.ps2.Ps2Node.Line }.coerceAtLeast(0)
            return
        }
        androidx.compose.runtime.withFrameNanos { }
    }
}

/** The flow's page for [stage]; [quiet] says the page is being closed by the flow, not by Back. */
private fun flowPage(
    controller: Ps2Controller,
    context: android.content.Context,
    scope: kotlinx.coroutines.CoroutineScope,
    session: ReportSession,
    stage: FlowStage,
    quiet: () -> Boolean,
): Ps2Node.Folder {
    val title = I18n.get(
        when (stage) {
            FlowStage.KIND -> "bugreport.kind.title"
            FlowStage.DESCRIBE -> "bugreport.describe.title"
            FlowStage.CONSENT -> "bugreport.consent.title"
            FlowStage.WORKING -> "bugreport.menu.title"
        },
    )
    val back = {
        if (!quiet()) when (stage) {
            FlowStage.KIND -> BugReportFlow.close()
            FlowStage.DESCRIBE -> BugReportFlow.goTo(FlowStage.KIND)
            FlowStage.CONSENT -> BugReportFlow.goTo(FlowStage.DESCRIBE)
            FlowStage.WORKING -> {
                val running = BugReportFlow.workingId?.let { BugReport.progress[it]?.stage }.let { it == null || it == ReportStage.CAPTURING || it == ReportStage.PREPARING }
                if (!running) BugReportFlow.close()
            }
        }
    }
    return Ps2Node.Folder(FLOW_KEY, title, layout = Ps2Layout.TEXT, live = true, onClose = back) {
        when (stage) {
            FlowStage.KIND -> kindPage(controller, scope, session)
            FlowStage.DESCRIBE -> describePage(session)
            FlowStage.CONSENT -> consentPage(context, session)
            FlowStage.WORKING -> workingPage(controller, context, scope)
        }
    }
}

private fun kindPage(controller: Ps2Controller, scope: kotlinx.coroutines.CoroutineScope, session: ReportSession): List<Ps2Node> {
    val kinds = listOf(
        Triple(ReportKind.CRASH, "bugreport.kind.crash", "bugreport.kind.crash.detail"),
        Triple(ReportKind.GRAPHICS, "bugreport.kind.graphics", "bugreport.kind.graphics.detail"),
        Triple(ReportKind.SLOW, "bugreport.kind.slow", "bugreport.kind.slow.detail"),
        Triple(ReportKind.OTHER, "bugreport.kind.other", "bugreport.kind.other.detail"),
    )
    // A crash with no crash of its own on file offers the one saved earlier, as the card does.
    val next = {
        if (session.kind == ReportKind.CRASH && session.origin.crashDir == null) {
            scope.launch {
                val saved = withContext(Dispatchers.IO) { BugReport.latestUnsentCrash() }
                if (saved == null) BugReportFlow.goTo(FlowStage.DESCRIBE)
                else controller.dialog = Ps2Controller.Dialog(
                    I18n.get("bugreport.crash.offer.title") + "\n" + String.format(I18n.get("bugreport.crash.offer"), reportDateFormat.format(Date(saved.armedAt))),
                    listOf(
                        Ps2Option(I18n.get("bugreport.crash.offer.use")) { BugReportFlow.switchToSavedCrash(saved) },
                        Ps2Option(I18n.get("bugreport.crash.offer.new")) { BugReportFlow.goTo(FlowStage.DESCRIBE) },
                    ),
                    focus = 0,
                    onDismiss = { BugReportFlow.goTo(FlowStage.DESCRIBE) },
                )
            }
        } else {
            BugReportFlow.goTo(FlowStage.DESCRIBE)
        }
        Unit
    }
    return kinds.map { (kind, label, detail) ->
        Ps2Node.Action("report.kind.${kind.wire}", I18n.get(label), sub = I18n.get(detail)) {
            session.chooseKind(kind)
            next()
        }
    }
}

private fun describePage(session: ReportSession): List<Ps2Node> {
    val field = I18n.get("bugreport.describe.field")
    return buildList {
        add(Ps2Node.Line("report.describe.text", session.description.ifEmpty { I18n.get("bugreport.describe.hint") }, if (session.description.isEmpty()) Ps2LineStyle.DIM else Ps2LineStyle.BODY))
        add(Ps2Node.Line("report.describe.count", String.format(I18n.get("bugreport.describe.count"), session.description.length, ReportLimits.MAX_DESCRIPTION), Ps2LineStyle.DIM))
        add(Ps2Node.Action("report.describe.type", field) {
            LibraryKeyboard.open(session.description, { session.description = it.take(ReportLimits.MAX_DESCRIPTION) }, field, punctuation = true)
        })
        add(Ps2Node.Action("report.describe.next", I18n.get("bugreport.action.next")) { BugReportFlow.goTo(FlowStage.CONSENT) })
        add(Ps2Node.Action("report.describe.back", I18n.get("bugreport.action.back")) { BugReportFlow.goTo(FlowStage.KIND) })
    }
}

private fun consentPage(context: android.content.Context, session: ReportSession): List<Ps2Node> = buildList {
    val on = I18n.get("common.on")
    val off = I18n.get("common.off")
    add(Ps2Node.Line("report.consent.intro", I18n.get("bugreport.consent.intro"), Ps2LineStyle.BODY))
    if (session.preparing) add(Ps2Node.Line("report.consent.gathering", I18n.get("bugreport.consent.gathering"), Ps2LineStyle.DIM))
    for (item in session.consentItems()) {
        val size = Formatter.formatShortFileSize(context, item.bytes)
        add(Ps2Node.Line("report.item.${item.name}", ps2ItemLabel(item.name) + "   " + if (item.estimate) String.format(I18n.get("bugreport.consent.estimate"), size) else size, Ps2LineStyle.DIM))
    }
    if (session.prepareFailed) {
        add(Ps2Node.Line("report.consent.failed", I18n.get(if (session.collector == null) "bugreport.consent.prepareFailed" else "bugreport.consent.prepareFailedSome"), Ps2LineStyle.BODY))
    }
    if (session.failedItems.isNotEmpty()) {
        add(Ps2Node.Line("report.consent.failedHeader", I18n.get("bugreport.consent.failedHeader"), Ps2LineStyle.DIM))
        for ((name, why) in session.failedItems) add(Ps2Node.Line("report.failed.$name", "${ps2ItemLabel(name)}: ${I18n.get(why.kind.key)}", Ps2LineStyle.DIM))
    }
    if (session.origin.canCapture) {
        add(Ps2Node.Action("report.toggle.gsdump", I18n.get("bugreport.toggle.gsdump"), sub = if (session.includeGsDump) on else off) {
            session.includeGsDump = !session.includeGsDump
            session.switchesTouched = true
        })
        add(Ps2Node.Line("report.toggle.gsdump.detail", I18n.get("bugreport.toggle.gsdump.detail"), Ps2LineStyle.DIM))
        add(Ps2Node.Action("report.toggle.savestate", I18n.get("bugreport.toggle.savestate"), sub = if (session.includeSavestate) on else off) {
            session.includeSavestate = !session.includeSavestate
            session.switchesTouched = true
        })
        add(Ps2Node.Line("report.toggle.savestate.detail", I18n.get("bugreport.toggle.savestate.detail"), Ps2LineStyle.DIM))
    }
    val total = session.totalBytes()
    add(Ps2Node.Line("report.consent.total", String.format(I18n.get("bugreport.consent.total"), Formatter.formatShortFileSize(context, total)), Ps2LineStyle.HEADING))
    if (!session.origin.canCapture && session.origin.crashDir == null && (session.kind == ReportKind.GRAPHICS || session.kind == ReportKind.SLOW)) {
        add(Ps2Node.Line("report.consent.startGame", I18n.get("bugreport.consent.startGame"), Ps2LineStyle.DIM))
    }
    if (BugReport.isMetered(context) && total > ReportLimits.METERED_NOTE_BYTES) {
        add(Ps2Node.Line("report.consent.metered", String.format(I18n.get("bugreport.consent.metered"), Formatter.formatShortFileSize(context, total)), Ps2LineStyle.BODY))
    }
    add(Ps2Node.Line("report.consent.retention", I18n.get("bugreport.consent.retention"), Ps2LineStyle.DIM))
    if (!session.preparing && session.collector != null) {
        add(Ps2Node.Action("report.send", I18n.get("bugreport.action.send")) {
            val id = session.collector?.dir?.name ?: return@Action
            BugReportFlow.beginWorking(id)
            BugReport.scope.launch { BugReport.submit(session, if (session.origin.canCapture) RuntimeGameControl else null) }
        })
    }
    add(Ps2Node.Action("report.cancel", I18n.get("action.cancel")) { BugReportFlow.close() })
}

private fun workingPage(controller: Ps2Controller, context: android.content.Context, scope: kotlinx.coroutines.CoroutineScope): List<Ps2Node> = buildList {
    val localId = BugReportFlow.workingId ?: return@buildList
    val progress = BugReport.progress[localId]
    val stage = progress?.stage ?: ReportStage.PREPARING
    val running = stage == ReportStage.CAPTURING || stage == ReportStage.PREPARING
    val done = stage == ReportStage.DONE
    val code = progress?.code.orEmpty()
    val shownCode = code.takeIf { it.isNotEmpty() }?.let { c -> ReportCode.normalize(c)?.let(ReportCode::format) ?: c }
    add(
        Ps2Node.Line(
            "report.working.title",
            I18n.get(
                when (stage) {
                    ReportStage.CAPTURING -> "bugreport.progress.capturing.title"
                    ReportStage.PREPARING -> "bugreport.progress.packing"
                    ReportStage.UPLOADING -> "bugreport.progress.uploading.title"
                    ReportStage.WAITING -> "bugreport.progress.waiting.title"
                    ReportStage.WAITING_WIFI -> "bugreport.progress.wifi.title"
                    ReportStage.STOPPED -> "bugreport.progress.stopped.title"
                    ReportStage.DONE -> "bugreport.done.title"
                    ReportStage.FAILED -> "bugreport.progress.failed.title"
                },
            ),
            Ps2LineStyle.HEADING,
        ),
    )
    when (stage) {
        ReportStage.CAPTURING -> add(Ps2Node.Line("report.w.capturing", I18n.get("bugreport.progress.capturing")))
        ReportStage.PREPARING -> add(Ps2Node.Line("report.w.preparing", I18n.get("bugreport.progress.preparing")))
        ReportStage.UPLOADING -> {
            val total = progress?.total ?: 0L
            if (total > 0) {
                add(Ps2Node.Line("report.w.sent", String.format(I18n.get("bugreport.progress.uploading"), Formatter.formatShortFileSize(context, progress?.done ?: 0L), Formatter.formatShortFileSize(context, total))))
            }
            add(Ps2Node.Line("report.w.keepGoing", I18n.get("bugreport.progress.keepGoing"), Ps2LineStyle.DIM))
        }
        ReportStage.WAITING -> {
            add(Ps2Node.Line("report.w.waiting", I18n.get("bugreport.progress.waiting")))
            progress?.reason?.let { add(Ps2Node.Line("report.w.reason", I18n.get(it.key), Ps2LineStyle.DIM)) }
        }
        ReportStage.WAITING_WIFI -> add(Ps2Node.Line("report.w.wifi", I18n.get("bugreport.progress.wifi")))
        ReportStage.STOPPED -> add(Ps2Node.Line("report.w.stopped", I18n.get("bugreport.progress.stopped")))
        ReportStage.DONE -> progress?.missing?.takeIf { it.isNotEmpty() }?.let { missing ->
            add(Ps2Node.Line("report.w.missing", String.format(I18n.get("bugreport.done.missing"), missing.joinToString(", ") { ps2ItemLabel(it) }), Ps2LineStyle.DIM))
        }
        ReportStage.FAILED -> {
            add(Ps2Node.Line("report.w.failed", I18n.get("bugreport.progress.failed")))
            progress?.reason?.let { add(Ps2Node.Line("report.w.reason", I18n.get(it.key), Ps2LineStyle.DIM)) }
        }
    }
    if (shownCode != null) {
        add(Ps2Node.Line("report.w.codeLabel", I18n.get(if (done) "bugreport.done.code" else "bugreport.progress.codeStill"), Ps2LineStyle.DIM))
        add(Ps2Node.Line("report.w.code", shownCode, Ps2LineStyle.HEADING))
        if (done) add(Ps2Node.Line("report.w.paste", I18n.get("bugreport.done.paste"), Ps2LineStyle.DIM))
        add(Ps2Node.Action("report.w.copy", I18n.get("bugreport.action.copy")) { copyCode(context, shownCode) })
    }
    if (running) {
        add(Ps2Node.Action("report.w.cancel", I18n.get("action.cancel")) {
            BugReport.cancelSubmit(localId)
            BugReportFlow.close()
        })
        add(Ps2Node.Action("report.w.without", I18n.get("bugreport.action.sendWithout")) { BugReport.skipHeavy(localId) })
        return@buildList
    }
    if (stage == ReportStage.UPLOADING) add(Ps2Node.Action("report.w.stop", I18n.get("bugreport.action.stop")) { BugReport.stop(localId) })
    if (stage == ReportStage.WAITING_WIFI || stage == ReportStage.WAITING || stage == ReportStage.FAILED || stage == ReportStage.STOPPED) {
        add(Ps2Node.Action("report.w.retry", I18n.get(if (stage == ReportStage.WAITING_WIFI) "bugreport.action.sendNow" else "bugreport.action.retry")) {
            scope.launch {
                if (!withContext(Dispatchers.IO) { BugReport.canRetry(localId) }) {
                    controller.tell(I18n.get("bugreport.progress.noRetry"))
                    return@launch
                }
                retryInBackground(scope, context, localId)
            }
        })
    }
    add(Ps2Node.Action("report.w.mine", I18n.get("bugreport.myReports.title")) { BugReportFlow.showMyReports = true })
    add(Ps2Node.Action("report.w.close", I18n.get("bugreport.action.close")) { BugReportFlow.close() })
}

/** My reports as rows: each report's code and status, a page for one with what can be done with it. */
private fun myReports(controller: Ps2Controller, context: android.content.Context, scope: kotlinx.coroutines.CoroutineScope, onClose: () -> Unit): Ps2Node.Folder =
    Ps2Node.Folder(MINE_KEY, I18n.get("bugreport.myReports.title"), layout = Ps2Layout.ROWS, live = true, onClose = onClose) {
        val entries = BugReport.history.list()
        if (entries.isEmpty()) return@Folder listOf(Ps2Node.Line("report.mine.empty", I18n.get("bugreport.myReports.empty"), Ps2LineStyle.DIM))
        entries.map { entry ->
            val live = BugReport.progress[entry.localId]
            val code = entry.code.ifEmpty { live?.code.orEmpty() }
            val shownCode = code.takeIf { it.isNotEmpty() }?.let { c -> ReportCode.normalize(c)?.let(ReportCode::format) ?: c }
            val status = if (live?.stage == ReportStage.UPLOADING && entry.status != HistoryStatus.SENT) HistoryStatus.UPLOADING else entry.status
            val statusText = when (status) {
                HistoryStatus.NOT_SENT -> I18n.get("bugreport.status.notSent")
                HistoryStatus.UPLOADING -> I18n.get("bugreport.status.uploading")
                HistoryStatus.WAITING_RETRY -> I18n.get("bugreport.status.waiting")
                HistoryStatus.WAITING_WIFI -> I18n.get("bugreport.status.wifi")
                HistoryStatus.STOPPED -> I18n.get("bugreport.status.stopped")
                HistoryStatus.SENT -> I18n.get("bugreport.status.sent")
                HistoryStatus.FAILED -> I18n.get("bugreport.status.failed")
            }
            val kind = I18n.get(
                when (ReportKind.fromWire(entry.kind)) {
                    ReportKind.CRASH -> "bugreport.kind.crash"
                    ReportKind.GRAPHICS -> "bugreport.kind.graphics"
                    ReportKind.SLOW -> "bugreport.kind.slow"
                    ReportKind.OTHER -> "bugreport.kind.other"
                },
            )
            val id = entry.localId
            Ps2Node.Folder("report.mine:$id", shownCode ?: kind, sub = statusText, layout = Ps2Layout.TEXT) {
                buildList {
                    add(Ps2Node.Line("r.what", listOf(kind, entry.title.ifBlank { I18n.get("bugreport.myReports.noGame") }).joinToString("  "), Ps2LineStyle.HEADING))
                    add(Ps2Node.Line("r.when", listOf(reportDateFormat.format(Date(entry.createdAt)), Formatter.formatShortFileSize(context, entry.bytes), statusText).joinToString("   "), Ps2LineStyle.DIM))
                    if (entry.earlierCodes.isNotBlank()) {
                        val earlier = entry.earlierCodes.split(',').filter { it.isNotBlank() }.joinToString(", ") { c -> ReportCode.normalize(c)?.let(ReportCode::format) ?: c }
                        add(Ps2Node.Line("r.earlier", String.format(I18n.get("bugreport.myReports.earlier"), earlier), Ps2LineStyle.DIM))
                    }
                    entry.note.takeIf { it.startsWith("bugreport.") }?.let { add(Ps2Node.Line("r.note", I18n.get(it), Ps2LineStyle.DIM)) }
                    if (shownCode != null) add(Ps2Node.Action("r.copy", I18n.get("bugreport.action.copy")) { copyCode(context, shownCode) })
                    if (status == HistoryStatus.UPLOADING || status == HistoryStatus.WAITING_RETRY || status == HistoryStatus.WAITING_WIFI) {
                        add(Ps2Node.Action("r.stop", I18n.get("bugreport.action.stop")) { scope.launch(Dispatchers.IO) { BugReport.stop(id) } })
                    }
                    when (status) {
                        HistoryStatus.WAITING_WIFI -> add(Ps2Node.Action("r.sendNow", I18n.get("bugreport.action.sendNow")) { retryInBackground(scope, context, id) })
                        HistoryStatus.WAITING_RETRY, HistoryStatus.FAILED, HistoryStatus.STOPPED -> add(Ps2Node.Action("r.retry", I18n.get("bugreport.action.retry")) { retryInBackground(scope, context, id) })
                        HistoryStatus.NOT_SENT -> add(Ps2Node.Action("r.send", I18n.get("bugreport.action.sendReport")) {
                            scope.launch {
                                val pending = withContext(Dispatchers.IO) { BugReport.crashFor(id) } ?: return@launch
                                BugReportFlow.showMyReports = false
                                BugReportFlow.close()
                                BugReportFlow.openForCrash(pending)
                            }
                        })
                        else -> {}
                    }
                    if (status == HistoryStatus.NOT_SENT || status == HistoryStatus.FAILED || status == HistoryStatus.STOPPED) {
                        add(Ps2Node.Action("r.delete", I18n.get("bugreport.action.delete")) {
                            controller.ask(I18n.get("bugreport.delete.title") + "\n" + I18n.get("bugreport.delete.message"), yes = I18n.get("bugreport.action.delete")) {
                                scope.launch(Dispatchers.IO) { BugReport.delete(id) }
                                controller.back()
                            }
                        })
                    }
                }
            }
        }
    }

/** A bundle file's name in the app's words, as the consent card words it. */
private fun ps2ItemLabel(name: String): String = I18n.get(
    when (name) {
        com.armsx2.bugreport.ReportFiles.REPORT -> "bugreport.item.report"
        com.armsx2.bugreport.ReportFiles.SYSTEM -> "bugreport.item.system"
        com.armsx2.bugreport.ReportFiles.EMULOG -> "bugreport.item.emulog"
        com.armsx2.bugreport.ReportFiles.EMULOG_PREVIOUS -> "bugreport.item.emulogPrevious"
        com.armsx2.bugreport.ReportFiles.LOGCAT -> "bugreport.item.logcat"
        com.armsx2.bugreport.ReportFiles.SETTINGS -> "bugreport.item.settings"
        com.armsx2.bugreport.ReportFiles.JAVA_CRASHES -> "bugreport.item.javacrashes"
        com.armsx2.bugreport.ReportFiles.EXIT_INFO -> "bugreport.item.exitinfo"
        com.armsx2.bugreport.ReportFiles.TOMBSTONE -> "bugreport.item.tombstone"
        com.armsx2.bugreport.ReportFiles.ANR -> "bugreport.item.anr"
        com.armsx2.bugreport.ReportFiles.GS_DUMP -> "bugreport.item.gsdump"
        com.armsx2.bugreport.ReportFiles.SAVESTATE -> "bugreport.item.savestate"
        else -> "bugreport.item.other"
    },
)
