package com.armsx2.ui.onboarding

import android.app.Application
import android.content.Context
import android.content.Intent
import android.net.Uri
import androidx.documentfile.provider.DocumentFile
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.armsx2.AppDataCopy
import com.armsx2.BiosInfo
import com.armsx2.CustomDriver
import com.armsx2.GpuInfo
import com.armsx2.SecondScreen
import com.armsx2.arcade.Arcade
import com.armsx2.config.ConfigStore
import com.armsx2.i18n.I18n
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.bios.BiosDocument
import com.armsx2.ui.bios.BiosImporter
import com.armsx2.ui.bios.folderMessage
import java.io.File
import java.io.IOException
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kr.co.iefriends.pcsx2.NativeApp

/** One importable BIOS the user can pick from the setup list. */
data class BiosCandidate(val name: String, val path: String, val info: BiosInfo)

/**
 * The pages of the setup, in order. [Driver] is only there when one of our GPU drivers is built for this device, and goes
 * when its release list has none for it yet. [SecondScreen] is there while there is a second display that the panel can go on.
 */
enum class SetupStep(val titleKey: String) {
    Welcome("setup.page.welcome.title"),
    Storage("setup.step.appData.title"),
    Bios("setup.page.bios.title"),
    Games("setup.page.roms.title"),
    Performance("setup.page.performance.title"),
    Driver("setup.page.driver.title"),
    SecondScreen("setup.page.secondScreen.title"),
    Ready("setup.button.applyFinish"),
}

/** Where the GPU driver page is: looking up the pack, offering it, installing it, or done. */
enum class DriverStage { Loading, Ready, Unreachable, Installing, Installed, Failed }

data class OnboardingUiState(
    val page: Int = 0,
    val steps: List<SetupStep> = SetupStep.entries - SetupStep.Driver - SetupStep.SecondScreen,
    val systemLocation: StorageLocation = StorageLocation.Internal,
    val selectedDir: String? = null,
    val askToCopy: Boolean = false,
    val biosName: String? = null,
    val biosInfo: BiosInfo? = null,
    val biosCount: Int = 0,
    // Every console BIOS a folder import turned up, so the user can pick right here (not
    // just accept the auto-picked first one).
    val biosOptions: List<BiosCandidate> = emptyList(),
    val selectedBiosPath: String? = null,
    /** The BIOS folder has an arcade board's BIOS. It is never the chosen one, but arcade games need no other. */
    val arcadeBios: Boolean = false,
    val gameFolders: List<String> = emptyList(),
    /** Automatic performance tuning (EmuCore/AutoTune). Off unless the player turned it on before. */
    val autoTune: Boolean = false,
    /** Name of the driver source offered on the driver page ("ARMSX2 · MaliSX2"); empty when the page is not shown. */
    val driverSource: String = "",
    /** The offered driver is malisx2, which has a kernel requirement worth telling the player about. */
    val driverIsMali: Boolean = false,
    val driverStage: DriverStage = DriverStage.Loading,
    /** The pack the driver page installs, once the release list has been read. */
    val driverPack: CustomDriver.RemoteDriver? = null,
    /** Name of the driver the page installed, for the confirmation. */
    val driverInstalledName: String? = null,
    /** What the switch on the second screen's page says. It holds once the player moves on from there. */
    val secondScreen: Boolean = true,
    val busy: Boolean = false,
    val error: String? = null,
) {
    val step: SetupStep get() = steps[page.coerceIn(0, steps.lastIndex)]

    /** Whether the page shown has what it asks for. The last page needs what every page before it did. */
    val canContinue: Boolean
        get() = when (step) {
            SetupStep.Welcome, SetupStep.Storage, SetupStep.Performance, SetupStep.Driver, SetupStep.SecondScreen -> true
            SetupStep.Bios -> hasBios
            SetupStep.Games -> gameFolders.isNotEmpty()
            SetupStep.Ready -> hasBios && gameFolders.isNotEmpty()
        }

    private val hasBios: Boolean get() = biosInfo != null || arcadeBios

    /** This state once the files of a folder were imported. The first console BIOS is chosen, so setup can go on. */
    fun withBiosFolder(found: BiosImporter.Folder): OnboardingUiState {
        val options = found.imported.mapNotNull { bios ->
            bios.info?.takeIf { bios.selectable }?.let { BiosCandidate(bios.file.name, bios.file.absolutePath, it) }
        }.sortedBy { it.name.lowercase() }
        val arcade = found.imported.any { it.info != null && !it.selectable }
        val next = copy(busy = false, arcadeBios = arcadeBios || arcade, error = folderMessage(found))
        val chosen = options.firstOrNull() ?: return next.copy(
            error = when {
                arcade -> next.error ?: I18n.get("setup.bios.onlyArcade")
                next.hasBios || found.imported.isEmpty() -> next.error
                // Companions alone do not let a player without a BIOS go on.
                else -> listOfNotNull(next.error, I18n.get("setup.bios.error.noneFound")).joinToString("\n\n")
            },
        )
        return next.copy(
            biosName = chosen.name,
            biosInfo = chosen.info,
            biosCount = options.size,
            biosOptions = options,
            selectedBiosPath = chosen.path,
        )
    }

    /**
     * This state once the release list of the offered driver was read, with the [packs] in it that are for this GPU, or null
     * when it could not be read. Without any there is nothing to offer, and no driver page: a player who is on it goes on to
     * the next one, and any other stays where they are.
     */
    fun withDriverPacks(packs: List<CustomDriver.RemoteDriver>?): OnboardingUiState {
        if (packs == null) return copy(driverStage = DriverStage.Unreachable)
        if (packs.isEmpty()) {
            val others = steps - SetupStep.Driver
            val next = if (step == SetupStep.Driver) steps[page + 1] else step
            return copy(steps = others, page = others.indexOf(next), driverSource = "")
        }
        return copy(driverPack = packs.first(), driverStage = DriverStage.Ready)
    }

    /** The second screen's page comes and goes with the display, but never while the player is looking at it. */
    fun withSecondDisplay(there: Boolean): OnboardingUiState {
        val now = step
        val steps = SetupStep.entries.filter { if (it == SetupStep.SecondScreen) there || it == now else it in this.steps }
        return copy(steps = steps, page = steps.indexOf(now))
    }

    /** One page on, or back with -1, over the pages there are with or without a second display. */
    fun moved(by: Int, secondDisplay: Boolean): OnboardingUiState {
        val here = withSecondDisplay(secondDisplay)
        return here.copy(page = (here.page + by).coerceIn(0, here.steps.lastIndex), error = null).withSecondDisplay(secondDisplay)
    }

    /** What moving on from this page sets for the second-screen panel, or null when it sets nothing. */
    val secondScreenToSet: Boolean? get() = secondScreen.takeIf { step == SetupStep.SecondScreen }

    companion object {
        /** What the switch says at first: what the player has [set], and without that on in the first setup and off in a later one. */
        fun offeredSecondScreen(set: Boolean?, setUpBefore: Boolean): Boolean = set ?: !setUpBefore
    }
}

enum class StorageLocation { Internal, SdCard, Custom }

class OnboardingViewModel(application: Application) : AndroidViewModel(application) {
    /** The release-list lookup for the driver page, so a second load() does not start another. */
    private var driverOfferJob: Job? = null

    var state = androidx.compose.runtime.mutableStateOf(OnboardingUiState())
        private set

    // Keep the uncommitted folder choice across activity recreation.
    private var loaded = false

    fun load() {
        if (loaded) return
        loaded = true
        val existingBios = MainActivityRuntime.bios.value?.let(::File)?.takeIf(File::isFile)
        val info = existingBios?.let(::probeFile)
        val dir = MainActivityRuntime.systemDir.value
        val renderer = GpuInfo.rendererName()
        // The page is for a player still on the system driver, on a GPU one of our drivers is built
        // for. Decided once here: installing the driver must not take the page away under the player.
        val driverSource = CustomDriver.setupOfferLabel(renderer)
            ?.takeIf { runCatching { ConfigStore.loadGlobal().output.customDriverId.isBlank() }.getOrDefault(true) }
        val steps = (if (driverSource != null) SetupStep.entries.toList() else SetupStep.entries - SetupStep.Driver)
            .filterNot { com.armsx2.BuildConfig.LINUX && (it == SetupStep.Storage || it == SetupStep.Driver) }
        state.value = state.value.copy(
            steps = steps,
            driverSource = driverSource.orEmpty(),
            driverIsMali = driverSource != null && CustomDriver.offersMaliSX2(renderer),
            selectedDir = dir,
            systemLocation = when {
                dir == null -> StorageLocation.Internal
                dir == MainActivityRuntime.sdCardDataDir(getApplication()) -> StorageLocation.SdCard
                else -> StorageLocation.Custom
            },
            biosName = existingBios?.name,
            biosInfo = info,
            selectedBiosPath = existingBios?.absolutePath,
            arcadeBios = Arcade.hasArcadeBios(getApplication()),
            gameFolders = MainActivityRuntime.romsDirs.value,
            autoTune = runCatching { ConfigStore.loadGlobal().emuCore.autoTune }.getOrDefault(false),
            secondScreen = OnboardingUiState.offeredSecondScreen(
                SecondScreen.choice,
                // The app forgets for a session that it was set up when it cannot reach the games any more. This does not.
                runCatching { MainActivityRuntime.prefs.getBoolean("setupComplete", false) }.getOrDefault(false),
            ),
            page = if (MainActivityRuntime.setupComplete.value) 1 else 0,
        ).withSecondDisplay(SecondScreen.hasDisplay(getApplication()))
        if (driverSource != null && driverOfferJob == null) lookUpDriverOffer(renderer)
    }

    fun next() {
        if (!state.value.canContinue) return
        state.value.secondScreenToSet?.let { SecondScreen.set(getApplication(), it) }
        state.value = state.value.moved(1, SecondScreen.hasDisplay(getApplication()))
    }

    fun previous() {
        state.value = state.value.moved(-1, SecondScreen.hasDisplay(getApplication()))
    }

    /** Looks again whether there is a second display. */
    fun followDisplays() {
        state.value = state.value.withSecondDisplay(SecondScreen.hasDisplay(getApplication()))
    }

    fun setSecondScreen(on: Boolean) {
        state.value = state.value.copy(secondScreen = on)
    }

    fun goTo(page: Int) {
        state.value = state.value.copy(page = page.coerceIn(0, state.value.steps.lastIndex), error = null)
    }

    /** Reads the release list of the driver the page offers, off the main thread. */
    private fun lookUpDriverOffer(renderer: String?) {
        state.value = state.value.copy(driverStage = DriverStage.Loading)
        driverOfferJob = viewModelScope.launch {
            val packs = withContext(Dispatchers.IO) { CustomDriver.fetchSetupPacks(renderer) }
            state.value = state.value.withDriverPacks(packs)
            driverOfferJob = null
        }
    }

    /** "Try again" after the release list could not be read. */
    fun retryDriverOffer() {
        if (driverOfferJob == null && state.value.driverStage == DriverStage.Unreachable) {
            lookUpDriverOffer(GpuInfo.rendererName())
        }
    }

    /** Downloads the offered driver and makes it the global driver. It takes effect when a game
     *  next starts, the same as picking it in the GPU driver settings. Navigation is locked while
     *  it runs, as for a BIOS import. */
    fun installDriver() {
        val pack = state.value.driverPack ?: return
        val stage = state.value.driverStage
        if (stage != DriverStage.Ready && stage != DriverStage.Failed) return
        state.value = state.value.copy(driverStage = DriverStage.Installing, busy = true)
        val context = getApplication<Application>()
        viewModelScope.launch {
            val installed = CustomDriver.installAsGlobal(context, pack)
            state.value = state.value.copy(
                driverStage = if (installed != null) DriverStage.Installed else DriverStage.Failed,
                driverInstalledName = installed?.name,
                busy = false,
            )
        }
    }

    fun selectStorage(location: StorageLocation) {
        val path = when (location) {
            StorageLocation.Internal -> null
            StorageLocation.SdCard -> MainActivityRuntime.sdCardDataDir(getApplication()) ?: run {
                state.value = state.value.copy(error = I18n.get("setup.systemDir.error.noSdCard"))
                return
            }
            StorageLocation.Custom -> return // selectCustomStorage handles the picker result.
        }
        state.value = state.value.copy(systemLocation = location, selectedDir = path, error = null)
    }

    /** Point the data root at a user-picked folder (github flavor: all-files access).
     *  [path] is a resolved POSIX path under shared storage; the native core writes
     *  memcards / saves / configs there. Requires MANAGE_EXTERNAL_STORAGE, which the
     *  onboarding UI secures before calling this. */
    fun selectCustomStorage(path: String) {
        if (path.isBlank()) {
            state.value = state.value.copy(error = "Couldn't resolve that folder.")
            return
        }
        // Check now, while the player can pick again. Unchecked, an unwritable folder was only
        // found out at the next launch.
        if (!MainActivityRuntime.validateSystemDirWritable(path)) {
            state.value = state.value.copy(error = I18n.get("setup.systemDir.error.tryAnother"))
            return
        }
        state.value = state.value.copy(systemLocation = StorageLocation.Custom, selectedDir = path, error = null)
    }

    // Point at a folder and import every valid BIOS inside it, off the main thread: copying
    // dozens of BIOS files would otherwise freeze setup for ~10s / risk an ANR.
    // Every console BIOS is kept as a selectable option; we auto-pick the first so
    // setup can proceed, but the user can choose a different one right on this page
    // (or later in BIOS settings). An arcade board's BIOS is imported too, for arcade games.
    fun importBiosFolder(treeUri: Uri) {
        state.value = state.value.copy(busy = true, error = null)
        val context = getApplication<Application>()
        runCatching { context.contentResolver.takePersistableUriPermission(treeUri, Intent.FLAG_GRANT_READ_URI_PERMISSION) }
        viewModelScope.launch {
            val found = withContext(Dispatchers.IO) {
                BiosImporter.importFolder(
                    MainActivityRuntime.internalBiosDir(context),
                    BiosDocument.inFolder(context, DocumentFile.fromTreeUri(context, treeUri)),
                    gameRuns = NativeApp.hasActiveVM(),
                )
            }
            state.value = state.value.withBiosFolder(found)
            state.value.selectedBiosPath?.let { selectBios(File(it)) }
        }
    }

    /** Switch the active BIOS to one the user tapped in the setup list. */
    fun selectBiosCandidate(candidate: BiosCandidate) {
        selectBios(File(candidate.path))
        state.value = state.value.copy(
            biosName = candidate.name,
            biosInfo = candidate.info,
            selectedBiosPath = candidate.path,
        )
    }

    private fun selectBios(target: File) {
        MainActivityRuntime.bios.value = target.absolutePath
        MainActivityRuntime.biosDir.value = null
        MainActivityRuntime.prefs.edit().putString("bios", target.absolutePath).remove("biosDir").apply()
    }

    fun addGameFolder(uri: Uri) {
        val context = getApplication<Application>()
        if (!com.armsx2.data.library.LaunchFiles.keepFolder(context, uri)) {
            state.value = state.value.copy(error = I18n.get("boot.folderFailed"))
            return
        }
        val updated = (state.value.gameFolders + uri.toString()).distinct()
        MainActivityRuntime.setRomsDirs(updated)
        state.value = state.value.copy(gameFolders = updated, error = null)
    }

    fun removeGameFolder(uri: String) {
        val updated = state.value.gameFolders - uri
        MainActivityRuntime.setRomsDirs(updated)
        state.value = state.value.copy(gameFolders = updated)
    }

    /** Whether the library scans [uri]'s subfolders too. The library scans again for it the next time
     *  it is on screen. */
    fun setFolderSubfolders(uri: String, include: Boolean) {
        MainActivityRuntime.setRomsDirSubfolders(uri, include)
        com.armsx2.data.library.LibraryRefresh.request()
    }

    fun setAutoTune(enabled: Boolean) {
        state.value = state.value.copy(autoTune = enabled)
    }

    fun finish() {
        if (!state.value.canContinue || state.value.busy || state.value.askToCopy) return
        if (state.value.selectedDir == MainActivityRuntime.systemDir.value) {
            completeSetup()
            return
        }
        changeFolder(FolderAction.Check)
    }

    fun cancelCopy() {
        state.value = state.value.copy(askToCopy = false)
    }

    fun confirmFolder(copy: Boolean) {
        if (state.value.askToCopy) changeFolder(if (copy) FolderAction.Copy else FolderAction.Switch)
    }

    private enum class FolderAction { Check, Copy, Switch }

    // Picking a folder only updates the wizard. Even a process death during the copy
    // leaves the old data root in preferences until the new one is ready.
    private fun changeFolder(action: FolderAction) {
        if (state.value.busy) return
        state.value = state.value.copy(askToCopy = false, error = null)
        if (!MainActivityRuntime.beginDataRootChange()) {
            state.value = state.value.copy(error = I18n.get("setup.copy.stop"))
            return
        }
        val selected = state.value.selectedDir
        state.value = state.value.copy(busy = true)
        viewModelScope.launch {
            try {
                val ask = withContext(Dispatchers.IO) {
                    val context = getApplication<Application>()
                    val from = File(MainActivityRuntime.assetCopyRoot(context))
                    val to = selected?.let(::File) ?: context.getExternalFilesDir(null) ?: context.dataDir
                    if (!MainActivityRuntime.validateSystemDirWritable(to.path)) throw IOException()
                    if (action == FolderAction.Copy) AppDataCopy.copy(from, to) { ensureActive() }
                    action == FolderAction.Check && from.canonicalFile != to.canonicalFile && AppDataCopy.hasData(from)
                }
                if (ask) {
                    state.value = state.value.copy(askToCopy = true)
                    return@launch
                }
                // A changed root can restart the process immediately. Persist it first.
                val previous = MainActivityRuntime.systemDir.value
                if (!MainActivityRuntime.prefs.edit().putString("systemDir", selected).commit()) {
                    MainActivityRuntime.prefs.edit().putString("systemDir", previous).apply()
                    throw IOException()
                }
                MainActivityRuntime.systemDir.value = selected
            } catch (e: CancellationException) {
                throw e
            } catch (e: AppDataCopy.NotEnoughSpace) {
                state.value = state.value.copy(error = I18n.get("setup.copy.noSpace"))
                return@launch
            } catch (e: AppDataCopy.Conflict) {
                state.value = state.value.copy(error = I18n.get("setup.copy.conflict").format(e.relativePath))
                return@launch
            } catch (e: Exception) {
                state.value = state.value.copy(error = I18n.get("setup.copy.failed"))
                return@launch
            } finally {
                MainActivityRuntime.endDataRootChange()
                state.value = state.value.copy(busy = false)
            }
            completeSetup()
        }
    }

    private fun completeSetup() {
        loaded = false
        // The answer is saved even when it was left as it was, so the saved settings show the player was asked.
        runCatching {
            ConfigStore.saveSetupChoices(autoTune = state.value.autoTune)
        }
        // The driver page was this version's driver offer, so the library does not make it again.
        if (com.armsx2.DriverUpdateOffer.setupSettles(GpuInfo.rendererName())) com.armsx2.DriverUpdateOffer.settle()
        val previousRoot = MainActivityRuntime.currentInitDataRoot()
        MainActivityRuntime.finishSetup()
        // No folder chosen means app-private storage, which is what the pin holds in that case;
        // comparing against null restarted the app every time setup was reopened.
        val selectedRoot = MainActivityRuntime.systemDirPosix()
            ?: getApplication<Application>().getExternalFilesDir(null)?.absolutePath
        if (MainActivityRuntime.nativeReady.value && previousRoot != null && previousRoot != selectedRoot) {
            MainActivityRuntime.restartApp(getApplication())
        }
    }

    fun dismissError() {
        state.value = state.value.copy(error = null)
    }

    private fun probeFile(file: File): BiosInfo? = runCatching {
        val descriptor = android.os.ParcelFileDescriptor.open(file, android.os.ParcelFileDescriptor.MODE_READ_ONLY)
        NativeApp.getBiosInfoFromFd(descriptor.detachFd())
    }.getOrNull()
}

