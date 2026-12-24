// ChdConverter.swift — the queue that compresses games to CHD, one at a time
// SPDX-License-Identifier: GPL-3.0+

import BackgroundTasks
import Foundation
import UIKit

/// Shared between the main actor and the thread that converts: cancel, pause and the last progress.
private final class ChdJobControl: @unchecked Sendable {
    private let lock = NSLock()
    private var cancelled = false
    private var paused = false
    private var lastReport = Date.distantPast

    var isCancelled: Bool { lock.withLock { cancelled } }
    var isPaused: Bool { lock.withLock { paused } }
    func cancel() { lock.withLock { cancelled = true } }
    func setPaused(_ value: Bool) { lock.withLock { paused = value } }

    /// True at most five times a second, so the main actor is not flooded.
    func shouldReport() -> Bool {
        lock.withLock {
            let now = Date()
            guard now.timeIntervalSince(lastReport) >= 0.2 else { return false }
            lastReport = now
            return true
        }
    }
}

@MainActor
@Observable
final class ChdConverter {
    static let shared = ChdConverter()
    static let didChangeLibraryNotification = Notification.Name("ARMSX2iOSChdConverterDidChangeLibrary")

    private static let compressionKey = "ARMSX2iOSChdCompression"
    private static let pendingKey = "ARMSX2iOSChdPendingChoices"
    private static let partKey = "ARMSX2iOSChdPartInProgress"
    nonisolated private static let sourceExtensions: Set<String> = ["iso", "cso", "zso", "gz"]
    // The estimate is a guess from samples: room for it to be 15% low, plus 256 MB for the system.
    private static let spareBytes: Int64 = 256 * 1024 * 1024

    enum Status: Equatable {
        case queued
        case working(checking: Bool, fraction: Double)
        case paused(String)
        case finished(chdPath: String, chdBytes: Int64)
        case deletedOriginal(savedBytes: Int64)
        case keptOriginal
        case failed(String)
    }

    struct Job: Identifiable, Equatable {
        let id: String
        let title: String
        let oldKey: String
        let isExternal: Bool
        let sourceBytes: Int64
        var status: Status
    }

    /// A checked CHD still waiting for Delete Original or Keep Both, kept across launches.
    private struct PendingChoice: Codable {
        let source: String
        let chd: String
        let chdBytes: Int64
        let title: String
        let key: String
        let isExternal: Bool
        let sourceBytes: Int64
    }

    var compression: ARMSX2ChdCompression {
        didSet {
            UserDefaults.standard.set(compression.rawValue, forKey: Self.compressionKey)
            estimateTask?.cancel()
            estimateTask = nil
            estimates = [:]
        }
    }
    private(set) var jobs: [Job] = []
    private(set) var estimates: [String: Int64] = [:]
    /// The last thing that went wrong outside a conversion, such as deleting an original.
    var notice: String?

    @ObservationIgnored private var control: ChdJobControl?
    @ObservationIgnored private var runner: Task<Void, Never>?
    @ObservationIgnored private var pauseTimer: Timer?
    @ObservationIgnored private var estimateTask: Task<Void, Never>?
    @ObservationIgnored private var backgroundTask: UIBackgroundTaskIdentifier = .invalid
    @ObservationIgnored private var keptAwake = false
    @ObservationIgnored private var continuedTask: AnyObject?
    @ObservationIgnored private var progressStart: (date: Date, done: Double)?

    private init() {
        let stored = UserDefaults.standard.integer(forKey: Self.compressionKey)
        compression = ARMSX2ChdCompression(rawValue: stored) ?? .fastLoading
        removeLeftoverPart()
        restorePendingChoices()
    }

    // MARK: Which games

    nonisolated static func sourcePath(of game: ISOEntry) -> String? {
        guard let path = game.fileURL?.path ?? game.bootPath,
              sourceExtensions.contains(URL(fileURLWithPath: path).pathExtension.lowercased()) else {
            return nil
        }
        return path
    }

    /// A single game file added from Files grants access to that file only, not to its folder.
    static func isSingleExternalFile(_ game: ISOEntry) -> Bool {
        guard game.isExternal, let path = sourcePath(of: game) else { return false }
        let standardized = URL(fileURLWithPath: path).standardizedFileURL.path
        return !ExternalGameLibrary.shared.directories.contains { location in
            location.isDirectory && standardized.hasPrefix(
                URL(fileURLWithPath: location.path).standardizedFileURL.path + "/"
            )
        }
    }

    /// Not when a CHD of it is already beside it: after Keep Both both stay in the library.
    static func canConvert(_ game: ISOEntry) -> Bool {
        guard let path = sourcePath(of: game), !isSingleExternalFile(game) else { return false }
        return !FileManager.default.fileExists(atPath: ARMSX2Bridge.chdPathForGame(atPath: path))
    }

    var isWorking: Bool {
        jobs.contains {
            switch $0.status {
            case .queued, .working, .paused: true
            default: false
            }
        }
    }

    func job(for game: ISOEntry) -> Job? {
        guard let path = Self.sourcePath(of: game) else { return nil }
        return jobs.first { $0.id == path }
    }

    // MARK: Estimates

    func loadEstimates(for games: [ISOEntry]) {
        let wanted = games.compactMap(Self.sourcePath(of:)).filter { estimates[$0] == nil }
        guard !wanted.isEmpty, estimateTask == nil else { return }
        let compression = compression
        estimateTask = Task { [weak self] in
            for path in wanted {
                if Task.isCancelled { break }
                let bytes = await Task.detached(priority: .utility) {
                    ARMSX2Bridge.estimateChdBytesForGame(atPath: path, compression: compression)
                }.value
                guard let self, !Task.isCancelled else { break }
                self.estimates[path] = Int64(bytes)
            }
            if !Task.isCancelled { self?.estimateTask = nil }
        }
    }

    // MARK: Queue

    func start(_ games: [ISOEntry]) {
        for game in games where Self.canConvert(game) {
            guard let path = Self.sourcePath(of: game) else { continue }
            let newJob = Job(
                id: path,
                title: game.displayName,
                oldKey: game.bootName,
                isExternal: game.isExternal,
                sourceBytes: Int64(game.size),
                status: .queued
            )
            if let index = jobs.firstIndex(where: { $0.id == path }) {
                switch jobs[index].status {
                case .failed, .keptOriginal:
                    jobs[index] = newJob
                default:
                    continue
                }
            } else {
                jobs.append(newJob)
            }
        }
        runIfNeeded()
    }

    func cancel(_ id: String) {
        guard let index = jobs.firstIndex(where: { $0.id == id }) else { return }
        switch jobs[index].status {
        case .queued:
            jobs.remove(at: index)
        case .working, .paused:
            control?.cancel()
        default:
            break
        }
    }

    func deleteOriginal(_ id: String) {
        guard let index = jobs.firstIndex(where: { $0.id == id }),
              case let .finished(chdPath, chdBytes) = jobs[index].status else { return }
        if GameSession.shared.runningGameName != nil {
            notice = localized("Stop the game first, then delete the original.")
            return
        }
        // A playlist lists its discs by their file names.
        let key = jobs[index].oldKey
        guard !GameLibraryModel.shared.games.contains(where: { $0.bootName != key && $0.discs.contains(key) }) else { return keepOriginal(id) }
        // The CHD could have been deleted from the library since it was checked.
        guard Self.fileSize(chdPath) == chdBytes else {
            notice = localized("The CHD is gone or has changed, so the original was kept.")
            jobs[index].status = .keptOriginal
            savePendingChoices()
            return
        }
        notice = nil
        do {
            try ARMSX2Bridge.deleteGameFile(atPath: id)
            // Favourite, custom name and place follow the game once the CHD is the only copy.
            let newKey = Self.libraryKey(jobs[index], chdPath: chdPath)
            ARMSX2Bridge.moveGameKey(from: jobs[index].oldKey, to: newKey)
            GameDisplayNameStore.shared.moveDisplayName(from: jobs[index].oldKey, to: newKey)
            GameLibraryModel.shared.arrangement.rename(
                ISOEntry.libraryKey(jobs[index].oldKey, isExternal: jobs[index].isExternal),
                to: ISOEntry.libraryKey(newKey, isExternal: jobs[index].isExternal)
            )
            jobs[index].status = .deletedOriginal(savedBytes: max(0, jobs[index].sourceBytes - chdBytes))
            estimates[id] = nil
            savePendingChoices()
            NotificationCenter.default.post(name: Self.didChangeLibraryNotification, object: nil)
        } catch {
            notice = localized("Could not delete the original.") + " " + error.localizedDescription
        }
    }

    func keepOriginal(_ id: String) {
        guard let index = jobs.firstIndex(where: { $0.id == id }),
              case let .finished(chdPath, _) = jobs[index].status else { return }
        // Both stay in the library; the CHD gets the same favourite and name.
        let newKey = Self.libraryKey(jobs[index], chdPath: chdPath)
        ARMSX2Bridge.copyFavorite(from: jobs[index].oldKey, to: newKey)
        GameDisplayNameStore.shared.copyDisplayName(from: jobs[index].oldKey, to: newKey)
        jobs[index].status = .keptOriginal
        savePendingChoices()
        NotificationCenter.default.post(name: Self.didChangeLibraryNotification, object: nil)
    }

    /// Internal games are keyed by their name inside iso, external ones by full path.
    private static func libraryKey(_ job: Job, chdPath: String) -> String {
        job.isExternal ? chdPath : ((job.oldKey as NSString).deletingLastPathComponent as NSString)
            .appendingPathComponent((chdPath as NSString).lastPathComponent)
    }

    private static func fileSize(_ path: String) -> Int64? {
        (try? FileManager.default.attributesOfItem(atPath: path)[.size] as? NSNumber)?.int64Value
    }

    /// Seconds left for the job that is working, from its pace since it started or resumed.
    func secondsLeft(_ job: Job) -> TimeInterval? {
        guard case let .working(checking, fraction) = job.status, let start = progressStart else { return nil }
        let done = Self.overall(checking: checking, fraction: fraction)
        let elapsed = Date().timeIntervalSince(start.date)
        guard done - start.done > 0.02, elapsed > 3 else { return nil }
        return elapsed / (done - start.done) * (1 - done)
    }

    /// Compressing is roughly four fifths of the time, checking the rest.
    private static func overall(checking: Bool, fraction: Double) -> Double {
        checking ? 0.8 + fraction * 0.2 : fraction * 0.8
    }

    private func runIfNeeded() {
        guard runner == nil, jobs.contains(where: { $0.status == .queued }) else { return }
        beginKeepingAlive()
        runner = Task { [weak self] in
            while let self, let index = self.jobs.firstIndex(where: { $0.status == .queued }) {
                // Out of space: the rest wait until there is room and Try Again restarts the queue.
                guard await self.run(self.jobs[index]) else { break }
            }
            self?.runner = nil
            self?.endKeepingAlive()
        }
    }

    /// False when the queue should stop.
    private func run(_ job: Job) async -> Bool {
        let folder = URL(fileURLWithPath: job.id).deletingLastPathComponent()
        var estimate = estimates[job.id] ?? 0
        if estimate == 0 {
            let compression = compression
            estimate = Int64(await Task.detached(priority: .userInitiated) {
                ARMSX2Bridge.estimateChdBytesForGame(atPath: job.id, compression: compression)
            }.value)
        }
        // Cancelled while the estimate ran.
        guard jobs.contains(where: { $0.id == job.id && $0.status == .queued }) else { return true }
        guard estimate > 0 else {
            update(job.id, .failed(localized("This game file cannot be converted to CHD.")))
            return true
        }
        let needed = estimate + estimate * 15 / 100 + Self.spareBytes
        if let free = Self.freeBytes(at: folder), free < needed {
            let missing = ByteCountFormatter.string(fromByteCount: needed - free, countStyle: .file)
            update(job.id, .failed(String(format: localized("Needs %@ more free space."), missing)))
            return false
        }

        let control = ChdJobControl()
        self.control = control
        progressStart = nil
        // A crash or a kill leaves the .part behind; the next launch removes it.
        UserDefaults.standard.set(ARMSX2Bridge.chdPathForGame(atPath: job.id) + ".part", forKey: Self.partKey)
        update(job.id, .working(checking: false, fraction: 0))
        updatePause()
        let compression = compression
        let threads = Self.threadCount()
        let id = job.id
        // Minutes of blocking work: a thread of its own, not one of the shared task threads.
        let result: Result<String, NSError> = await withCheckedContinuation { continuation in
            DispatchQueue.global(qos: .userInitiated).async {
                do {
                    let path = try ARMSX2Bridge.convertGame(
                        atPath: id,
                        compression: compression,
                        threads: threads
                    ) { phase, fraction in
                        while control.isPaused && !control.isCancelled {
                            Thread.sleep(forTimeInterval: 0.5)
                        }
                        if control.shouldReport() {
                            Task { @MainActor in
                                ChdConverter.shared.reportProgress(id, checking: phase == .checking, fraction: fraction)
                            }
                        }
                        return !control.isCancelled
                    }
                    continuation.resume(returning: .success(path))
                } catch {
                    continuation.resume(returning: .failure(error as NSError))
                }
            }
        }
        self.control = nil
        UserDefaults.standard.removeObject(forKey: Self.partKey)

        switch result {
        case .success(let chdPath):
            update(job.id, .finished(chdPath: chdPath, chdBytes: Self.fileSize(chdPath) ?? estimate))
            savePendingChoices()
            FileImportHandler.applyGamesInBackup()
            NotificationCenter.default.post(name: Self.didChangeLibraryNotification, object: nil)
        case .failure(let error) where error.domain == ARMSX2ChdErrorDomain && error.code == ARMSX2ChdError.cancelled.rawValue:
            jobs.removeAll { $0.id == job.id }
        case .failure(let error):
            update(job.id, .failed(localized(error.localizedDescription)))
            return error.code != ARMSX2ChdError.noSpace.rawValue
        }
        return true
    }

    private func update(_ id: String, _ status: Status) {
        guard let index = jobs.firstIndex(where: { $0.id == id }) else { return }
        jobs[index].status = status
        reportContinuedProgress()
    }

    private func reportProgress(_ id: String, checking: Bool, fraction: Double) {
        guard let job = jobs.first(where: { $0.id == id }) else { return }
        switch job.status {
        case .working, .paused:
            if control?.isPaused != true {
                if progressStart == nil {
                    progressStart = (Date(), Self.overall(checking: checking, fraction: fraction))
                }
                update(id, .working(checking: checking, fraction: fraction))
            }
        default:
            break
        }
    }

    // MARK: Pausing

    /// A running game and a phone too hot to go on both pause the work; leaving the app does too, on its own.
    private func updatePause() {
        let reason: String?
        if GameSession.shared.runningGameName != nil {
            reason = localized("Paused while a game is running.")
        } else if ProcessInfo.processInfo.thermalState == .critical {
            reason = localized("Paused while the device cools down.")
        } else {
            reason = nil
        }
        control?.setPaused(reason != nil)
        // Leaving a game turns the screen lock back on.
        if reason == nil, control != nil {
            UIApplication.shared.isIdleTimerDisabled = true
        }
        guard let index = jobs.firstIndex(where: {
            if case .working = $0.status { return true }
            if case .paused = $0.status { return true }
            return false
        }) else { return }
        if let reason {
            jobs[index].status = .paused(reason)
        } else if case .paused = jobs[index].status {
            jobs[index].status = .working(checking: false, fraction: 0)
            progressStart = nil
        }
    }

    private static func threadCount() -> Int {
        let cores = ProcessInfo.processInfo.activeProcessorCount
        switch ProcessInfo.processInfo.thermalState {
        case .serious, .critical:
            return max(1, cores / 2)
        default:
            // One core stays free for the menus.
            return max(1, cores - 1)
        }
    }

    nonisolated static func freeBytes(at folder: URL) -> Int64? {
        let values = try? folder.resourceValues(forKeys: [
            .volumeAvailableCapacityForImportantUsageKey, .volumeAvailableCapacityKey,
        ])
        if let important = values?.volumeAvailableCapacityForImportantUsage, important > 0 {
            return important
        }
        return values?.volumeAvailableCapacity.map(Int64.init)
    }

    // MARK: Staying alive

    private func beginKeepingAlive() {
        keptAwake = !UIApplication.shared.isIdleTimerDisabled
        UIApplication.shared.isIdleTimerDisabled = true
        pauseTimer = Timer.scheduledTimer(withTimeInterval: 1, repeats: true) { _ in
            Task { @MainActor in ChdConverter.shared.updatePause() }
        }
        // Older iOS gives the app half a minute after it leaves; then the work freezes until it comes back.
        backgroundTask = UIApplication.shared.beginBackgroundTask(withName: "Compress Games") { [weak self] in
            self?.endBackgroundTask()
        }
        if #available(iOS 26.0, *) {
            submitContinuedTask()
        }
    }

    private func endKeepingAlive() {
        if keptAwake {
            UIApplication.shared.isIdleTimerDisabled = false
        }
        pauseTimer?.invalidate()
        pauseTimer = nil
        endBackgroundTask()
        if #available(iOS 26.0, *) {
            (continuedTask as? BGContinuedProcessingTask)?.setTaskCompleted(success: true)
        }
        continuedTask = nil
    }

    private func endBackgroundTask() {
        guard backgroundTask != .invalid else { return }
        UIApplication.shared.endBackgroundTask(backgroundTask)
        backgroundTask = .invalid
    }

    /// iOS 26 keeps a task the user started running in the background, with the system's own progress.
    @available(iOS 26.0, *)
    private func submitContinuedTask() {
        guard let bundleID = Bundle.main.bundleIdentifier else { return }
        let identifier = "\(bundleID).chd.\(UUID().uuidString)"
        let registered = BGTaskScheduler.shared.register(forTaskWithIdentifier: identifier, using: .main) { task in
            guard let task = task as? BGContinuedProcessingTask else { return }
            MainActor.assumeIsolated {
                let converter = ChdConverter.shared
                guard converter.isWorking else {
                    task.setTaskCompleted(success: true)
                    return
                }
                converter.continuedTask = task
                task.progress.totalUnitCount = 1000
                task.expirationHandler = {
                    // The user stopped it from the system progress, or the system needs the device.
                    Task { @MainActor in ChdConverter.shared.cancelAll() }
                }
                converter.reportContinuedProgress()
            }
        }
        guard registered else { return }
        let request = BGContinuedProcessingTaskRequest(
            identifier: identifier,
            title: localized("Compressing Games"),
            subtitle: jobs.first(where: { $0.status == .queued })?.title ?? ""
        )
        request.strategy = .fail
        do {
            try BGTaskScheduler.shared.submit(request)
        } catch {
            NSLog("[ARMSX2 CHD] continued processing not available: %@", error.localizedDescription)
        }
    }

    private func reportContinuedProgress() {
        guard #available(iOS 26.0, *), let task = continuedTask as? BGContinuedProcessingTask else { return }
        guard let job = jobs.first(where: {
            if case .working = $0.status { return true }
            if case .paused = $0.status { return true }
            return false
        }) else { return }
        var fraction = 0.0
        if case let .working(checking, value) = job.status {
            fraction = Self.overall(checking: checking, fraction: value)
        }
        task.progress.completedUnitCount = Int64(fraction * 1000)
        task.updateTitle(localized("Compressing Games"), subtitle: job.title)
    }

    private func cancelAll() {
        jobs.removeAll { $0.status == .queued }
        control?.cancel()
    }

    // MARK: Across launches

    private func removeLeftoverPart() {
        guard let part = UserDefaults.standard.string(forKey: Self.partKey) else { return }
        try? ARMSX2Bridge.deleteGameFile(atPath: part)
        UserDefaults.standard.removeObject(forKey: Self.partKey)
    }

    private func savePendingChoices() {
        let pending = jobs.compactMap { job -> PendingChoice? in
            guard case let .finished(chdPath, chdBytes) = job.status else { return nil }
            return PendingChoice(source: job.id, chd: chdPath, chdBytes: chdBytes, title: job.title,
                                 key: job.oldKey, isExternal: job.isExternal, sourceBytes: job.sourceBytes)
        }
        UserDefaults.standard.set(try? JSONEncoder().encode(pending), forKey: Self.pendingKey)
    }

    /// The question waits for an answer after the app restarts, as long as both files are unchanged.
    private func restorePendingChoices() {
        guard let data = UserDefaults.standard.data(forKey: Self.pendingKey),
              let pending = try? JSONDecoder().decode([PendingChoice].self, from: data) else { return }
        for choice in pending
        where Self.fileSize(choice.source) == choice.sourceBytes && Self.fileSize(choice.chd) == choice.chdBytes {
            jobs.append(Job(id: choice.source, title: choice.title, oldKey: choice.key, isExternal: choice.isExternal,
                            sourceBytes: choice.sourceBytes, status: .finished(chdPath: choice.chd, chdBytes: choice.chdBytes)))
        }
        savePendingChoices()
    }

    private func localized(_ key: String) -> String {
        SettingsStore.shared.localized(key)
    }
}
